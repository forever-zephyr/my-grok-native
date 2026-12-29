#include "directory.hpp"
#include "config.hpp"
#include "chatgpt.hpp"
#include "inputs.hpp"
#include "accounts.hpp"
#include "versions.hpp"
#include "context.hpp"
#include "folders.hpp"

namespace native {
namespace detail {
// Export every account that carries sign-in material (Grok API keys and
// ChatGPT sessions). Web and local accounts have no portable credential and are
// skipped; accounts without a saved key or completed grant are also skipped so
// a partial setup never aborts the whole bundle.
Json exportCredentialBundle(Db& d,const Vault& vault){
    Json items=Json::array();
    Query profiles(d,"SELECT id,name,secret IS NOT NULL,EXISTS(SELECT 1 FROM chatgpt_profiles WHERE owner=profiles.id),"
                     "EXISTS(SELECT 1 FROM web_profiles WHERE owner=profiles.id),"
                     "EXISTS(SELECT 1 FROM local_profiles WHERE owner=profiles.id) FROM profiles ORDER BY rowid");
    while(profiles.next()){
        auto id=profiles.get(0);
        if(profiles.get(4)=="1" || profiles.get(5)=="1") continue;
        if(profiles.get(3)=="1"){
            try{ items.push_back(bundleGPTItem(d,id,vault)); }catch(...){}
        }else if(profiles.get(2)=="1"){
            try{ items.push_back(bundleApiItem(d,id,vault)); }catch(...){}
        }
    }
    require(!items.empty(),"没有可导出的登录凭据");
    return {{"format","my-grok-native-credentials"},{"version",1},{"accounts",std::move(items)}};
}
Json importCredentialBundle(Db& d,const Json& file,const Vault& vault){
    require(file.is_object() && file.size()==3 &&
            file.value("format","")=="my-grok-native-credentials" && file.value("version",0)==1,
            "无法识别登录凭据包");
    const auto& items=file.at("accounts");
    require(items.is_array() && !items.empty() && items.size()<=256,"登录凭据包中没有账号");
    int created=0,updated=0;
    Text first;
    for(const auto& item:items){
        require(item.is_object() && item.contains("type"),"登录凭据项无效");
        auto type=item.at("type").get<Text>();
        bool fresh=false;
        Text owner;
        if(type=="chatgpt") owner=importBundleGPTItem(d,item,vault,fresh);
        else if(type=="api") owner=importBundleApiItem(d,item,vault,fresh);
        else throw Error{"无法识别登录凭据类型"};
        fresh?++created:++updated;
        if(first.empty()) first=owner;
    }
    return {{"owner",first},{"created",created},{"updated",updated}};
}
Text addProfile(Db& d, const Profile& p) {
    return Query(d,"INSERT INTO profiles(name,model,proxy) VALUES(?,?,?) RETURNING id",{p.name,p.model,p.proxy}).one();
}
Json backup(Db& d,const Text& owner,const Text& chat,bool originals) {
    size_t bytes=0;
    Json accounts=Json::array();
    size_t cost=0;
    auto bound=[&](const Json& item){
        cost+=item.dump().size()+1;
        require(cost<=MaxFile,"备份超过 16 MiB，请先精简对话");
    };
    Query profiles(d,"SELECT id,name,model,proxy FROM profiles WHERE (?='' OR id=?) ORDER BY rowid",{owner,owner});
    while(profiles.next()) {
        Json p={{"name",profiles.get(1)},{"model",profiles.get(2)},{"proxy",profiles.get(3)},{"chats",Json::array()}};
        if(webProfile(d,profiles.get(0))) p["web"]=true;
        if(chatGPT(d,profiles.get(0))) p["chatgpt"]=true;
        if(localProfile(d,profiles.get(0))) p["local"]=true;
        if(chat.empty()) ChatContext::read(d,profiles.get(0),{}).exportTo(p);
        if(chat.empty() && Query(d,"SELECT 1 FROM manual_scroll WHERE owner=?",{profiles.get(0)}).next()) p["follow"]=false;
        if(chat.empty()){
            auto prefs=preferences(d,profiles.get(0));
            if(prefs!=defaultPreferences()) p["preferences"]=std::move(prefs);
        }
        exportFolders(d,profiles.get(0),chat,p);
        auto favorites=favoriteModels(d,profiles.get(0));
        if(!favorites.empty()) p["favorites"]=std::move(favorites);
        bound(p);
        Query chats(d,"SELECT id,title,model,EXISTS(SELECT 1 FROM pinned_chats WHERE chat=chats.id),"
                      "(SELECT name FROM folders JOIN filed_chats ON folder=folders.id WHERE chat=chats.id) FROM chats WHERE owner=? AND (?='' OR id=?) ORDER BY rowid",{profiles.get(0),chat,chat});
        while(chats.next()){
            Json chat={{"title",chats.get(1)},{"model",chats.get(2)},{"turns",Json::array()}};
            if(p.contains("chatgpt")){
                Query sync(d,"SELECT source,revision FROM chatgpt_history WHERE chat=?",{chats.get(0)});
                if(sync.next()) chat["historySync"]={{"source",sync.get(0)},{"revision",sync.get(1)}};
            }
            if(!chats.get(4).empty()) chat["folder"]=chats.get(4);
            if(chats.get(3)=="1") chat["pinned"]=true;
            ChatContext::read(d,profiles.get(0),chats.get(0)).exportTo(chat);
            bound(chat);
            Query turns(d,"SELECT q,a,(SELECT info FROM turn_info WHERE turn=turns.id),id,EXISTS(SELECT 1 FROM variants WHERE turn=turns.id),"
                          "(SELECT group_concat(side,'' ORDER BY side) FROM message_marks WHERE turn=turns.id) FROM turns WHERE chat=? ORDER BY id",{chats.get(0)});
            while(turns.next()){
                Json t={{"q",turns.get(0)},{"a",turns.get(1)}};
                if(!turns.get(2).empty()) t["info"]=parse(turns.get(2));
                if(turns.get(4)=="1") exportVersions(d,turns.get(3),t,originals,bytes);
                if(!turns.get(5).empty()) t["marks"]=turns.get(5);
                bound(t);
                chat["turns"].push_back(std::move(t));
            }
            p["chats"].push_back(std::move(chat));
        }
        require(chat.empty() || !p["chats"].empty(),"当前账号下没有此对话");
        accounts.push_back(std::move(p));
    }
    require(!accounts.empty(),"没有可导出的账号");
    require(accounts.size()<=256,"最多备份 256 个账号");
    Json result={{"format","my-grok-native"},{"version",1},{"accounts",std::move(accounts)}};
    require(result.dump().size()<=MaxFile,"备份超过 16 MiB");
    return result;
}
const Json& array(const Json& j,const char* name) {
    const Json& a=j.at(name);
    require(a.is_array());
    return a;
}
Text restore(Db& d,const Json& file,ImportStats& stats) {
    require(file.size()==3 && file.at("format")=="my-grok-native" && file.at("version")==1,"无法识别备份版本");
    Text first;
    auto& profiles=array(file,"accounts");
    require(!profiles.empty(),"备份里没有账号");
    require(profiles.size()<=256,"单次最多导入 256 个账号");
    for(auto& p:profiles) {
        require(p.size()==4+size_t(p.contains("chatgpt"))+size_t(p.contains("local"))+size_t(p.contains("web"))+size_t(p.contains("favorites"))+size_t(p.contains("context"))+size_t(p.contains("folders"))+size_t(p.contains("follow"))+size_t(p.contains("preferences")));
        Profile profile(p);
        auto original=profile.name;
        int suffix=1;
        while(Query(d,"SELECT 1 FROM profiles WHERE name=?",{profile.name}).next()) {
            auto tail=" ("+std::to_string(++suffix)+")";
            while(original.size()+tail.size()>96) {
                do {original.pop_back();} while(!original.empty() && (static_cast<unsigned char>(original.back())&0xc0)==0x80);
                if(!original.empty() && static_cast<unsigned char>(original.back())>=0xc0) original.pop_back();
            }
            profile.name=original+tail;
        }
        auto id=addProfile(d,profile);
        if(p.contains("chatgpt")){
            require(p.at("chatgpt")==true && !p.contains("web") && !p.contains("local"),"ChatGPT 配置无效");
            Query(d,"INSERT INTO chatgpt_profiles(owner) VALUES(?)",{id}).next();
        }
        if(p.contains("local")){
            require(p.at("local")==true && !p.contains("web") && profile.proxy.empty(),"本机模型配置无效");
            Query(d,"INSERT INTO local_profiles(owner) VALUES(?)",{id}).next();
        }
        if(p.contains("web")){
            require(p.at("web")==true && profile.proxy.empty() && profile.model=="grok-web","官网记录格式无效");
            Query(d,"INSERT INTO web_profiles(owner) VALUES(?)",{id}).next();
        }
        if(first.empty()) first=id;
        if(p.contains("preferences")) savePreferences(d,id,p.at("preferences"));
        if(!p.value("follow",true)) Query(d,"INSERT INTO manual_scroll(owner) VALUES(?)",{id}).next();
        if(p.contains("context")) ChatContext::from(p.at("context"),true).save(d,id,{});
        if(p.contains("favorites")) {
            auto& list=array(p,"favorites");
            require(list.size()<=256);
            for(auto& m:list)
                Query(d,"INSERT INTO favorites(owner,model) VALUES(?,?)",{id,modelId({{"model",m}})}).next();
        }
        auto folders=importFolders(d,id,p);
        for(auto& c:array(p,"chats")){
            require(c.size()==3+size_t(c.contains("historySync"))+size_t(c.contains("pinned"))+size_t(c.contains("context"))+size_t(c.contains("folder")));
            auto model=field(c,"model",128);
            require(model.find_first_not_of(Text(alphabet)+"-_.:")==Text::npos);
            if(p.contains("web")) require(model=="grok-web","官网对话格式无效");
            auto chat=addChat(d,id,model,field(c,"title",256));
            if(c.contains("historySync")){
                auto& sync=c.at("historySync");
                require(p.contains("chatgpt") && sync.size()==2);
                auto source=field(sync,"source",64),revision=field(sync,"revision",64);
                require(source.size()==64 && revision.size()==64 &&
                        (source+revision).find_first_not_of("0123456789abcdef")==Text::npos);
                Query(d,"INSERT INTO chatgpt_history VALUES(?,?,?)",{chat,source,revision}).next();
            }
            if(c.contains("folder")){
                auto found=folders.find(field(c,"folder",96));
                require(found!=folders.end(),"备份中缺少关联文件夹");
                fileChat(d,chat,found->second);
            }
            if(c.contains("context")) ChatContext::from(c.at("context"),true).save(d,id,chat);
            if(c.value("pinned",false)) Query(d,"INSERT INTO pinned_chats(chat) VALUES(?)",{chat}).next();
            for(auto& t:array(c,"turns")){
                require(t.size()==2+size_t(t.contains("info"))+size_t(t.contains("versions"))+size_t(t.contains("marks")));
                auto turn=addTurn(d,chat,field(t,"q",65536),field(t,"a",1024*1024),checkedInfo(t.value("info",Json::object())));
                restoreVersions(d,turn,t,stats);
                if(t.contains("marks")){
                    auto marks=field(t,"marks",2);
                    require(marks=="a" || marks=="q" || marks=="aq" || marks=="qa","无效的消息收藏");
                    for(char side:marks){
                        Query(d,"INSERT INTO message_marks(turn,side) VALUES(?,?)",{turn,Text(1,side)}).next();
                        ++stats.marks;
                    }
                }
            }
        }
    }
    return first;
}
class Stream {
    Text pending,data;
    Sink emit;
    Json& info;
    size_t bytes=0;
    bool local,stopped=false;
    void append(const Text& piece){
        require(!done && !stopped && answer.size()+piece.size()<=1024*1024,"回复过长或顺序错误");
        answer+=piece;
        if(!piece.empty()) emit(piece);
    }
    void localEvent(const Json& j){
        require(!done && !j.contains("error"),"本机模型生成失败");
        const auto& choices=j.at("choices");
        require(choices.is_array() && choices.size()<=1,"本机模型返回格式无效");
        if(choices.empty()) return; // Optional usage-only chunk.
        const auto& choice=choices.front();
        const auto& delta=choice.at("delta");
        require(delta.is_object() && (!delta.contains("tool_calls") || delta.at("tool_calls").empty() || delta.at("tool_calls").is_null()),"本机模型只支持文本");
        if(delta.contains("content") && !delta.at("content").is_null()) append(field(delta,"content",1024*1024,true));
        if(choice.contains("finish_reason") && !choice.at("finish_reason").is_null()){
            require(!stopped && choice.at("finish_reason")=="stop","本机模型未完成回复，请检查上下文长度");
            stopped=true;
        }
    }
    void event() {
        if(data.empty()) return;
        if(data=="[DONE]"){
            if(local){require(stopped && !done,"本机回复未完成");done=true;}
            data.clear();return;
        }
        Json j=parse(data);
        data.clear();
        if(local) return localEvent(j);
        auto type=j.value("type","");
        if(type=="error" || type=="response.failed" || type=="response.incomplete")
            throw Error{"响应未完成，请检查模型或额度后重试"};
        if(type=="response.output_text.annotation.added") recordResponse(j,info);
        if(type=="response.completed") {
            if(j.contains("response") && j["response"].is_object())
                require(j["response"].value("status","completed")=="completed","响应未完成");
            recordResponse(j,info);
            done=true;return;
        }
        if(type=="response.output_text.delta"){
            append(field(j,"delta",1024*1024,true));
        }
    }
public:
    Text answer;
    bool done=false;
    Stream(const Sink& out,Json& metadata,bool loopback):emit(out),info(metadata),local(loopback){}
    void feed(const Text& part){
        bytes+=part.size();
        require(bytes<=MaxFile,"响应过大");
        pending+=part;
        size_t start=0,end;
        while((end=pending.find('\n',start))!=Text::npos){
            Text line=pending.substr(start,end-start);
            start=end+1;
            if(!line.empty() && line.back()=='\r') line.pop_back();
            if(line.empty()) event();
            else if(line.rfind("data:",0)==0) {
                if(!data.empty()) data+='\n';
                data+=line.substr(line[5]==' '?6:5);
            }
        }
        pending.erase(0,start);
        require(pending.size()+data.size()<=4*1024*1024,"响应事件过大");
    }
};
Text titleFor(const Text& q) {
    Text title=trim(q);
    auto n=std::min<size_t>(title.find_first_of("\r\n"),84);
    if(title.size()>n){
        while(n && (static_cast<unsigned char>(title[n])&0xc0)==0x80) --n;
        title.resize(n);
    }
    return title;
}
}

using namespace detail;
Json run(const Text& dbPath,const Text& command,const Vault& vault,const Sink& emit,
         const std::atomic_bool& cancel,const Transport& send,const std::vector<Text>& files,const Sink& browser) {
    try {
        Db d(dbPath);
        bool cleanupFailed=false;
        // A file is always a single JSON value. It cannot supply command fields.
        Json j;
        ImportStats stats;
        stats.originals=command.rfind("MEDIA!\n",0)==0;
        if(stats.originals || command.rfind("IMPORT\n",0)==0 || command.rfind("LOCKED\n",0)==0) {
            Text password;
            size_t offset=7;
            if(stats.originals || command[0]=='L'){
                auto end=command.find('\n',offset);
                require(end!=Text::npos && end-offset<=256);
                password=command.substr(offset,end-offset);
                offset=end+1;
            }
            require(command.size()-offset<=MaxFile);
            const auto bytes=command.substr(offset);
            bool legacy=bytes.rfind("PK",0)==0;
            auto file=legacy?legacyBackup(bytes,stats):parse(bytes);
            bool encrypted=file.value("format","")=="my-grok-encrypted";
            if(encrypted) file=decryptBackup(file,password);
            else {
                require(password.empty(),"普通备份无需密码，请清空密码再导入");
                if(!legacy) stats.originals=false;
            }
            const auto format=file.value("format","");
            if(format=="my-grok-native-session" || format=="my-grok-native-api-key" ||
               format=="my-grok-native-credentials") {
                require(encrypted && !password.empty(),"登录凭据文件必须使用密码加密");
                j={{"op","importCredential"},{"credential",std::move(file)}};
            }else j={{"op","import"},{"backup",std::move(file)}};
        } else j=parse(command);
        Text op=field(j,"op",16), owner=j.value("owner",""), chat=j.value("chat","");
        int page=j.value("page",0);
        require(page>=0 && page<=100000 && owner.size()<=32 && chat.size()<=32);
        if(op=="importCredential") {
            require(owner.empty() && chat.empty(),"登录凭据导入目标无效");
            d.exec("BEGIN IMMEDIATE");
            const auto& credential=j.at("credential");
            const auto format=credential.value("format","");
            Text imported;
            Text summary;
            if(format=="my-grok-native-session") {
                imported=importChatGPTCredential(d,credential,vault);
                summary="ChatGPT 登录凭据已导入。请刷新并选择此账号可用的模型。";
            }else if(format=="my-grok-native-api-key") {
                imported=importApiCredential(d,credential,vault);
                summary="Grok API Key 已导入。请检查代理设置后再使用。";
            }else if(format=="my-grok-native-credentials") {
                auto result=importCredentialBundle(d,credential,vault);
                imported=result.at("owner").get<Text>();
                auto created=result.at("created").get<int>(),updated=result.at("updated").get<int>();
                summary="登录凭据包已导入：新增 "+std::to_string(created)+" 个账号，更新 "+
                        std::to_string(updated)+" 个账号。请检查代理设置并按需刷新模型。";
                selectAccount(d,imported);
                auto snapshotResult=snapshot(d,imported,"",0);
                snapshotResult["summary"]=summary;
                d.exec("COMMIT");
                return snapshotResult;
            }else throw Error{"无法识别登录凭据类型"};
            selectAccount(d,imported);
            auto result=snapshot(d,imported,"",0);
            result["summary"]=summary;
            d.exec("COMMIT");
            return result;
        }
        if(op=="globalSearch" || op=="previewAccounts" || op=="previewProxy" || op=="openResult" ||
           op=="labels" || op=="batchProxy" || op=="addAccounts"){
            d.exec((op=="globalSearch" || op=="previewAccounts" || op=="previewProxy")?"BEGIN":"BEGIN IMMEDIATE");
            Json result;
            if(op=="globalSearch") result=searchAll(d,j,page,cancel);
            else if(op=="previewProxy") result=proxyChanges(d,j,vault,false);
            else if(op=="previewAccounts") result=importAccounts(d,j,false);
            else if(op=="openResult"){
                require(!owner.empty() && !chat.empty());
                selectAccount(d,owner);
                result=j.at("side")=="title"?snapshot(d,owner,chat,0):jumpTurn(d,owner,chat,0,j);
            }else{
                Text summary;
                if(op=="labels") updateLabels(d,j);
                else if(op=="batchProxy"){
                    auto report=proxyChanges(d,j,vault,true);
                    summary="代理已更新 "+report.at("changed").dump()+" 个，未变化 "+report.at("unchanged").dump()+" 个";
                }
                else{
                    auto report=importAccounts(d,j,true);
                    summary="新增 "+report.at("added").dump()+" 个账号，跳过重名 "+report.at("skipped").dump()+" 个";
                }
                result=snapshot(d,owner,chat,0,"",j.value("before",""));
                if(!summary.empty()) result["summary"]=summary;
            }
            d.exec("COMMIT");
            return result;
        }
        if(op=="find" || op=="quote" || op=="mark" || op=="index" || op=="jump"){
            d.exec((op=="quote" || op=="mark")?"BEGIN IMMEDIATE":"BEGIN");
            Json result;
            if(op=="find") result=findTurn(d,owner,chat,page,j);
            else if(op=="index") result=messageIndex(d,owner,chat,page,j);
            else if(op=="jump") result=jumpTurn(d,owner,chat,page,j);
            else if(op=="mark") result=markMessage(d,owner,chat,j);
            else result=quoteTurn(d,owner,chat,j);
            d.exec("COMMIT");
            return result;
        }
        if(op=="usage" || op=="clearUsage"){
            d.exec(op=="usage"?"BEGIN":"BEGIN IMMEDIATE");
            if(op=="clearUsage"){
                require(j.at("confirmed")==true,"请确认清空当前账号全部用量统计");
                Query(d,"DELETE FROM daily_usage WHERE owner=?",{owner}).next();
                page=0;
            }
            auto result=usageReport(d,owner,page,j);
            d.exec("COMMIT");
            return result;
        }
        if(op=="preferences"){
            d.exec("BEGIN IMMEDIATE");
            savePreferences(d,owner,j.value("reset",false)?defaultPreferences():j.at("preferences"));
            auto result=preferences(d,owner);
            d.exec("COMMIT");
            return {{"preferences",std::move(result)}};
        }
        if(op=="draft"){
            d.exec("BEGIN IMMEDIATE");
            storeDraft(d,owner,chat,j);
            d.exec("COMMIT");
            return {{"saved",true}};
        }
        if(op=="attachment"){
            d.exec("BEGIN");
            auto bytes=recoveredFile(d,j);
            d.exec("COMMIT");
            Json result;
            result["bytes"]=Json::binary(std::vector<uint8_t>(bytes.begin(),bytes.end()));
            return result;
        }
        if(op=="transcript") {
            d.exec("BEGIN");
            auto text=transcript(d,owner,chat);
            d.exec("COMMIT");
            Json result;
            result["markdown"]=std::move(text);
            return result;
        }
        if(op=="dav") return syncConfiguration(d,std::move(j),cancel,vault);
        if(op=="export") {
            d.exec("BEGIN");
            require(chat.empty() || !owner.empty());
            auto password=j.value("password","");
            bool originals=j.value("originals",false);
            require(!originals || !password.empty(),"包含附件时请设置备份密码");
            bool config=j.value("config",false);
            require(!config || (!originals && chat.empty()));
            auto credential=j.value("credential",Text{});
            bool credentials=j.value("credentials",false);
            require(credential.empty() || credential=="chatgpt" || credential=="grok_api",
                    "登录凭据类型无效");
            require(!credentials || (credential.empty() && !config && owner.empty() && chat.empty() && !originals),
                    "全部凭据导出不能指定单个账号或类型");
            require(credential.empty() || (!config && !owner.empty() && chat.empty() && !password.empty()),
                    "登录凭据导出需要选择 ChatGPT 账号并设置密码");
            require(!credentials || !password.empty(),"登录凭据导出必须设置密码");
            auto file=credentials?exportCredentialBundle(d,vault):
                     credential=="chatgpt"?exportChatGPTCredential(d,owner,vault):
                     credential=="grok_api"?exportApiCredential(d,owner,vault):
                     config?configuration(d,owner):backup(d,owner,chat,originals);
            if(credential.empty() && !credentials) require(!file.at("accounts").empty(),"没有可导出的账号");
            d.exec("COMMIT");
            if(!password.empty()) file=encryptBackup(file,password);
            return {{"backup",std::move(file)}};
        }
        if(op=="view") return snapshot(d,owner,chat,page,j.value("search",""),j.value("before",""));
        if(!owner.empty() && (op=="probe" || op=="send" || op=="models") && webProfile(d,owner))
            throw Error{"官网记录不使用 API，请在官网提问后粘贴回复"};
        Text warning;
        const bool gpt=!owner.empty() && chatGPT(d,owner);
        if(gpt && (op=="save" || op=="probe")) throw Error{"ChatGPT 请使用浏览器登录"};
        if(gpt && (op=="logout" || op=="deleteAccount")) logoutGPT(d,owner,vault,send,cancel,warning);
        if(op=="probe"){
            require(owner.empty() || !localProfile(d,owner),"请从本机模型菜单刷新模型");
            auto req=editedConnection(d,owner,j,proxyAddress(j),vault);
            checkKey(req.key);
            return fetchModels(req,send,cancel);
        }
        if(op=="loginGPT"){
            owner=loginGPT(d,owner,j,vault,send,browser,cancel,warning);
        }else if(op=="send" || op=="models") {
            Request req;
            Text model;
            {
                Query p(d,"SELECT model,proxy,secret FROM profiles WHERE id=?",{owner});
                require(p.next(),"请先添加账号");
                model=p.get(0); req.proxy=p.get(1);
                req.local=localProfile(d,owner);
                if(gpt){
                    require(!req.local && p.get(2).empty() && files.empty() && j.value("tools",Json::array()).empty() &&
                            j.value("files",Json::array()).empty(),"ChatGPT 目前只支持文字");
                }else if(req.local){
                    require(req.proxy.empty() && p.get(2).empty(),"本机模型设置无效");
                    require(files.empty() && j.value("tools",Json::array()).empty() &&
                            j.value("files",Json::array()).empty(),"本机模型目前只支持文字");
                }else{
                    fillSavedCredentials(req,owner,p.get(2),!req.proxy.empty(),vault);
                    checkKey(req.key);
                }
            }
            if(cancel) throw Error{"已停止"};
            if(gpt){
                try {connectGPT(d,owner,req,vault,send,cancel);}
                catch(const Error& e){
                    if(!e.expired) throw;
                    return {{"error",e.message},{"signedOut",true}};
                }
                if(op=="models") return modelsGPT(req,send,cancel);
            }
            if(op=="models") return fetchModels(req,send,cancel);
            auto q=field(j,"text",65536,!files.empty());
            if(trim(q).empty()) q="请分析所附内容。";
            Text anchor=j.value("fork","");
            require(anchor.empty() || (!chat.empty() && anchor.size()<=20 &&
                    anchor.find_first_not_of("0123456789")==Text::npos),"分支位置无效");
            Json input=Json::array();
            if(!chat.empty()) model=Query(d,"SELECT model FROM chats WHERE id=? AND owner=?",{chat,owner}).one();
            require(!gpt || model!="choose-model","请先刷新并选择 ChatGPT 模型");
            auto context=ChatContext::read(d,owner,chat);
            if(!chat.empty()) {
                if(!anchor.empty()) Query(d,"SELECT id FROM turns WHERE chat=? AND id=?",{chat,anchor}).one();
                Query history(d,"SELECT q,a FROM turns WHERE chat=? AND (?='' OR id<?) ORDER BY id DESC LIMIT ?",
                              {chat,anchor,anchor,std::to_string(context.rounds)});
                size_t total=0;
                while(history.next()){
                    auto user=history.get(0), reply=history.get(1);
                    total+=user.size()+reply.size();
                    if(total>256*1024) break;
                    input.push_back({{"role","assistant"},{"content",reply}});
                    input.push_back({{"role","user"},{"content",user}});
                }
                std::reverse(input.begin(),input.end());
            }
            Inputs attachments(req,send);
            Stream stream(emit,attachments.info,req.local);
            try {
                const bool prompt=!context.review && !context.prompt.empty();
                if(req.local){
                    if(prompt) input.insert(input.begin(),Json{{"role","system"},{"content",context.prompt}});
                    input.push_back({{"role","user"},{"content",q}});
                    req.body=Json{{"messages",std::move(input)},{"stream",true},{"model",model}}.dump();
                }else{
                    auto payload=attachments.payload(j,files,std::move(input),model,q,cancel);
                    if(prompt) payload["instructions"]=context.prompt;
                    req.body=payload.dump();
                }
                if(cancel) throw Error{"已停止，输入已保留"};
                send(req,[&](const Text& s){stream.feed(s);},cancel);
                if(cancel) throw Error{"已停止，输入已保留"};
                stream.feed("\n\n");
                if(!stream.done || trim(stream.answer).empty()) throw Error{"响应不完整，未写入历史",true};
            } catch(...) {
                if(!attachments.cleanup()) throw Error{"发送未完成，临时文档删除失败，请在官方文件管理中核对"};
                throw;
            }
            cleanupFailed=!attachments.cleanup();
            if(cancel) throw Error{cleanupFailed?"已停止，临时文档删除失败，请在官方文件管理中核对":"已停止，输入已保留"};
            d.exec("BEGIN IMMEDIATE");
            consumeDraft(d,owner,chat,anchor,j.at("text").get_ref<const Text&>());
            if(chat.empty()){
                chat=addChat(d,owner,model,titleFor(q));
                auto folder=selectedFolder(d,owner);
                if(!folder.empty() && folder!="-") fileChat(d,chat,folder);
                // Freeze only the instructions actually used for the first answer.
                if(context.review) context.prompt.clear();
                context.review=false;
                if(!context.prompt.empty() || context.rounds!=20) context.save(d,owner,chat);
            }
            else {
                // Re-check after the network call. Never resurrect a deleted conversation.
                require(Query(d,"SELECT model FROM chats WHERE id=? AND owner=?",{chat,owner}).one()==model,
                        "对话模型已变更，请重新打开");
                if(!anchor.empty()){
                    Query(d,"SELECT id FROM turns WHERE chat=? AND id=?",{chat,anchor}).one();
                    auto branch=addChat(d,owner,model,"分支 · "+titleFor(q));
                    context.save(d,owner,branch);
                    Query(d,"INSERT INTO filed_chats(chat,folder) SELECT ?,folder FROM filed_chats WHERE chat=?",{branch,chat}).next();
                    Query prefix(d,"SELECT q,a,(SELECT info FROM turn_info WHERE turn=turns.id),id FROM turns "
                                   "WHERE chat=? AND id<? ORDER BY id",{chat,anchor});
                    while(prefix.next()){
                        auto to=addTurn(d,branch,prefix.get(0),prefix.get(1),
                            prefix.get(2).empty()?Json::object():parse(prefix.get(2)));
                        copyVersions(d,prefix.get(3),to);
                    }
                    chat=branch;
                }
            }
            addTurn(d,chat,q,stream.answer,attachments.info);
            if(!req.local) countReply(d,owner,model,attachments.info);
        } else {
            d.exec("BEGIN IMMEDIATE");
            if(op=="linkWeb"){
                require(webProfile(d,owner),"请先选择官网记录");
                Query(d,"SELECT id FROM chats WHERE owner=? AND id=?",{owner,chat}).one();
                auto link=trim(field(j,"link",256,true));
                if(link.empty()) Query(d,"DELETE FROM web_links WHERE chat=?",{chat}).next();
                else{
                    require(conversationUrl(link),"仅支持 https://grok.com/c/ 加对话 UUID，请去掉查询参数和片段");
                    Query(d,"INSERT INTO web_links(chat,link) VALUES(?,?) ON CONFLICT(chat) DO UPDATE SET link=excluded.link",
                          {chat,link}).next();
                }
            }else if(op=="saveLocal"){
                Profile p(Json{{"name",field(j,"name",96)},{"model",modelId(j)},{"proxy",""}});
                if(owner.empty()){
                    require(chat.empty());
                    owner=addProfile(d,p);
                    Query(d,"INSERT INTO local_profiles(owner) VALUES(?)",{owner}).next();
                }else{
                    require(localProfile(d,owner),"请选择本机模型");
                    Query(d,"UPDATE profiles SET name=?,model=? WHERE id=?",{p.name,p.model,owner}).next();
                }
            }else if(op=="saveWeb"){
                Profile p(Json{{"name",field(j,"name",96)},{"model","grok-web"},{"proxy",""}});
                if(owner.empty()){
                    require(chat.empty());
                    owner=addProfile(d,p);
                    Query(d,"INSERT INTO web_profiles(owner) VALUES(?)",{owner}).next();
                }else{
                    require(webProfile(d,owner),"请选择官网记录");
                    Query(d,"UPDATE profiles SET name=? WHERE id=?",{p.name,owner}).next();
                }
            }else if(op=="record"){
                require(webProfile(d,owner),"请选择官网记录");
                auto q=field(j,"text",65536), a=field(j,"answer",1024*1024);
                require(files.empty() && j.value("fork","").empty());
                if(chat.empty()){
                    chat=addChat(d,owner,"grok-web",titleFor(q));
                    auto folder=selectedFolder(d,owner);
                    if(!folder.empty() && folder!="-") fileChat(d,chat,folder);
                }else Query(d,"SELECT id FROM chats WHERE owner=? AND id=?",{owner,chat}).one();
                addTurn(d,chat,q,a);
                consumeDraft(d,owner,j.value("chat",""),"",q,a);
            }else if(op=="save") {
                require(owner.empty() || (!webProfile(d,owner) && !localProfile(d,owner)),"该类型不能绑定 API 密钥");
                Profile p(j);
                auto req=editedConnection(d,owner,j,p.proxy,vault);
                if(owner.empty()) owner=addProfile(d,p);
                else {
                    Query(d,"UPDATE profiles SET name=?,model=?,proxy=? WHERE id=? RETURNING id",
                          {p.name,p.model,p.proxy,owner}).one();
                }
                if(!req.key.empty()) {
                    checkKey(req.key);
                    storeApiKey(d,owner,req.key,p.proxy,req.proxyAuth,vault);
                }
            } else if(op=="activate"){
                require(!owner.empty() && chat.empty(),"请选择账号");
                Query(d,"SELECT id FROM profiles WHERE id=?",{owner}).one();
            } else if(op=="import") {
                require(j.at("backup").dump().size()<=MaxFile);
                if(j.at("backup").value("format","")=="my-grok-config"){
                    applyConfiguration(d,j.at("backup"));
                    auto result=snapshot(d,"","",0);
                    result["summary"]="配置已按账号 ID 合并，保留对话和本机凭据。请核对导入的提示词。";
                    d.exec("COMMIT");
                    return result;
                }
                owner=restore(d,j.at("backup"),stats); chat.clear();
            } else if(op=="organize") {
                organize(d,owner,j);
                page=0;
            } else if(op=="context") {
                if(chat.empty()) Query(d,"SELECT id FROM profiles WHERE id=?",{owner}).one();
                else Query(d,"SELECT id FROM chats WHERE owner=? AND id=?",{owner,chat}).one();
                ChatContext::from(j.at("context"),false).save(d,owner,chat);
                if(j.contains("follow")){
                    require(chat.empty());
                    Query(d,j.at("follow").get<bool>()?"DELETE FROM manual_scroll WHERE owner=?":
                          "INSERT OR IGNORE INTO manual_scroll(owner) VALUES(?)",{owner}).next();
                }
            } else if(op=="version") {
                selectVersion(d,j);
            } else if(op=="pin") {
                Query(d,"SELECT id FROM chats WHERE id=? AND owner=?",{chat,owner}).one();
                if(j.at("enabled").get<bool>()) Query(d,"INSERT OR IGNORE INTO pinned_chats(chat) VALUES(?)",{chat}).next();
                else Query(d,"DELETE FROM pinned_chats WHERE chat=?",{chat}).next();
            } else if(op=="rename") {
                auto title=trim(field(j,"title",256));
                require(title.find_first_of("\r\n\t")==Text::npos,"标题不能换行");
                Query(d,"UPDATE chats SET title=? WHERE owner=? AND id=? RETURNING id",{title,owner,chat}).one();
            } else if(op=="switchModel") {
                require(!webProfile(d,owner),"官网模型请在官网选择");
                auto m=modelId(j);
                if(chat.empty()) Query(d,"UPDATE profiles SET model=? WHERE id=? RETURNING id",{m,owner}).one();
                else Query(d,"UPDATE chats SET model=? WHERE owner=? AND id=? RETURNING id",{m,owner,chat}).one();
            } else if(op=="favorite") {
                auto m=modelId(j);
                Query(d,"SELECT id FROM profiles WHERE id=?",{owner}).one();
                if(j.at("enabled").get<bool>()) {
                    Query(d,"INSERT OR IGNORE INTO favorites(owner,model) VALUES(?,?)",{owner,m}).next();
                    require(favoriteModels(d,owner).size()<=256,"每个账号最多收藏 256 个模型");
                } else Query(d,"DELETE FROM favorites WHERE owner=? AND model=?",{owner,m}).next();
            } else if(op=="logout") {
                Query(d,"UPDATE profiles SET secret=NULL WHERE id=? RETURNING id",{owner}).one();
                chat.clear();
            } else if(op=="deleteTurn") {
                removeTurn(d,owner,chat,j);
            } else if(op=="deleteChat") {
                Query(d,"DELETE FROM chats WHERE id=? AND owner=? RETURNING id",{chat,owner}).one();
                chat.clear();
            } else if(op=="deleteAccount") {
                Query(d,"DELETE FROM profiles WHERE id=? RETURNING id",{owner}).one();
                owner.clear(); chat.clear();
            } else throw Error{"未知操作"};
        }
        // Editing an inactive account must not move the foreground conversation.
        if((op=="loginGPT" || op=="save" || op=="saveLocal" || op=="saveWeb" || op=="logout" || op=="deleteAccount") && j.contains("returnOwner")){
            owner=field(j,"returnOwner",32);
            chat=j.value("chat","");
        }
        if(op=="loginGPT" || op=="save" || op=="saveLocal" || op=="saveWeb" || op=="activate" || op=="import" || op=="logout" || op=="deleteAccount"){
            if(!owner.empty()) selectAccount(d,owner);
        }
        auto result=(op=="version" || op=="context" || op=="organize" || op=="deleteTurn")?snapshot(d,owner,chat,page,j.value("search",""),j.value("before","")):
                                  snapshot(d,owner,chat,0);
        if(op=="deleteTurn" && result.at("turns").empty() && !j.value("before","").empty())
            result=snapshot(d,owner,chat,page,j.value("search",""));
        if(op=="import") result["summary"]=stats.summary();
        if(!warning.empty()) result["warning"]=warning;
        if(cleanupFailed) result["warning"]="对话已保存，临时文档删除失败，请在官方文件管理中核对";
        d.exec("COMMIT");
        return result;
    } catch(const Error& e) {
        Json result={{"error",e.message}};
        if(e.planLimit) result["managePlan"]=true;
        if(e.retryable && !cancel) result["retryable"]=true;
        return result;
    }
      catch(const Json::exception&) {return {{"error","数据格式有误，未保存更改"}};}
      catch(...) {return {{"error","操作失败，请检查本机存储和密钥保护设置"}};}
}
}
