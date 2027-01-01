#include "config.hpp"
#include "context.hpp"
#include <mbedtls/sha256.h>

namespace native::detail {
Text contentDigest(const Text& value){
    unsigned char bytes[32];
    require(mbedtls_sha256(reinterpret_cast<const unsigned char*>(value.data()),value.size(),bytes,0)==0);
    Text hash;
    for(auto byte:bytes){
        hash+="0123456789abcdef"[byte>>4];
        hash+="0123456789abcdef"[byte&15];
    }
    return hash;
}
namespace {
Text kind(Db& d,const Text& id){
    return chatGPT(d,id)?"chatgpt":webProfile(d,id)?"web":localProfile(d,id)?"local":"api";
}
Json envelope(Json accounts){
    require(accounts.is_object() && accounts.size()<=256,"最多同步 256 个账号");
    return {{"format","my-grok-config"},{"version",1},{"accounts",std::move(accounts)}};
}
void store(Db& d,const Json& file){
    require(file.is_object() && file.size()==3 && file.at("format")=="my-grok-config" && file.at("version")==1,
            "请选择 My Grok 配置文件");
    const auto& entries=file.at("accounts");
    require(entries.is_object() && entries.size()<=256 && file.dump().size()<=MaxFile);
    for(const auto& [id,item]:entries.items()){
        require(id.size()==32 && id.find_first_not_of("0123456789abcdef")==Text::npos);
        require(item.is_object() && item.size()==8 && item.at("follow").is_boolean());
        Profile p(item);
        auto type=field(item,"type",8);
        require(type=="api" || type=="chatgpt" || type=="local" || type=="web");
        require(type!="web" || (p.proxy.empty() && p.model=="grok-web"));
        require(type!="local" || p.proxy.empty());
        if(auto issue=configurationConflict(d,id,p,type)) throw Error{issue};
        if(Query(d,"SELECT 1 FROM profiles WHERE id=?",{id}).next()){
            Query(d,"UPDATE profiles SET name=?,model=?,proxy=? WHERE id=?",{p.name,p.model,p.proxy,id}).next();
        }else{
            Query(d,"INSERT INTO profiles(id,name,model,proxy) VALUES(?,?,?,?)",{id,p.name,p.model,p.proxy}).next();
            if(type=="local") Query(d,"INSERT INTO local_profiles(owner) VALUES(?)",{id}).next();
            if(type=="web") Query(d,"INSERT INTO web_profiles(owner) VALUES(?)",{id}).next();
            if(type=="chatgpt") Query(d,"INSERT INTO chatgpt_profiles(owner) VALUES(?)",{id}).next();
        }
        savePreferences(d,id,item.at("preferences"));
        auto context=ChatContext::from(item.at("context"),true);
        auto prior=ChatContext::read(d,id,{});
        if(context.prompt==prior.prompt) context.review=prior.review;
        context.save(d,id,{});
        Query(d,item.at("follow").get<bool>()?"DELETE FROM manual_scroll WHERE owner=?":
              "INSERT OR IGNORE INTO manual_scroll(owner) VALUES(?)",{id}).next();
        Query(d,"DELETE FROM favorites WHERE owner=?",{id}).next();
        const auto& models=item.at("favorites");
        require(models.is_array() && models.size()<=256);
        for(auto& model:models)
            Query(d,"INSERT INTO favorites(owner,model) VALUES(?,?)",{id,modelId({{"model",model}})}).next();
    }
}
void tables(Db& d){
    d.exec("CREATE TABLE IF NOT EXISTS sync_base(target TEXT PRIMARY KEY,hashes TEXT NOT NULL);"
           "CREATE TABLE IF NOT EXISTS config_previous(slot INTEGER PRIMARY KEY CHECK(slot=1),data TEXT NOT NULL);");
}
void change(Db& d,const Json& before,const Json& target){
    if(before==target) return;
    tables(d);
    if(!before.at("accounts").empty())
        Query(d,"INSERT OR REPLACE INTO config_previous(slot,data) VALUES(1,?)",{before.dump()}).next();
    store(d,target);
}
Json response(Db& d,const Json& j,const Text& summary){
    auto result=snapshot(d,j.value("owner",""),j.value("chat",""),0);
    result["summary"]=summary;
    return result;
}
}
const char* configurationConflict(Db& d,const Text& id,const Profile& p,const Text& type){
    if(Query(d,"SELECT 1 FROM profiles WHERE name=? AND id<>?",{p.name,id}).next())
        return "不同账号名称相同，请先在其中一台设备重命名";
    Query old(d,"SELECT proxy,secret IS NOT NULL OR EXISTS(SELECT 1 FROM chatgpt_profiles WHERE owner=? AND session IS NOT NULL) FROM profiles WHERE id=?",{id,id});
    if(old.next()){
        if(kind(d,id)!=type) return "配置账号类型冲突";
        if(p.proxy!=old.get(0) && old.get(1)!="0") return "已登录账号的代理有变化，请核对后在本机修改代理或退出该账号";
    }
    return nullptr;
}
void validateConfiguration(const Json& file){
    Db scratch(":memory:");
    store(scratch,file);
    require(configuration(scratch)==file,"配置包含无效字段或非标准格式");
}
Json configuration(Db& d,const Text& owner){
    Json entries=Json::object();
    Query rows(d,"SELECT id,name,model,proxy FROM profiles WHERE ?='' OR id=? ORDER BY id",{owner,owner});
    while(rows.next()){
        auto id=rows.get(0);
        auto context=ChatContext::read(d,id,{});
        entries[id]={{"type",kind(d,id)},{"name",rows.get(1)},{"model",rows.get(2)},{"proxy",rows.get(3)},
            {"preferences",preferences(d,id)},{"context",{{"rounds",context.rounds},{"prompt",context.prompt}}},
            {"favorites",favoriteModels(d,id)},{"follow",!Query(d,"SELECT 1 FROM manual_scroll WHERE owner=?",{id}).next()}};
        require(entries.size()<=256,"最多同步 256 个账号");
    }
    return envelope(std::move(entries));
}
void applyConfiguration(Db& d,const Json& file){
    validateConfiguration(file);
    require(!file.at("accounts").empty(),"配置中没有账号");
    auto before=configuration(d),merged=before;
    merged["accounts"].update(file.at("accounts"));
    require(merged.at("accounts").size()<=256,"合并后账号超过 256 个，请减少选择");
    change(d,before,merged);
}
static Json synchronize(Db& d,const Json& j,const std::atomic_bool& cancel){
    auto action=field(j,"action",12);
    tables(d);
    if(action=="undo"){
        d.exec("BEGIN IMMEDIATE");
        Query prior(d,"SELECT data FROM config_previous WHERE slot=1");
        require(prior.next(),"没有可恢复的配置快照");
        applyConfiguration(d,parse(prior.get(0)));
        auto out=response(d,j,"已恢复之前的配置，保留新增账号和对话");
        d.exec("COMMIT");
        return out;
    }
    require(action=="check" || action=="sync" || action=="push" || action=="pull" || action=="both");
    auto password=field(j,"password",256);
    require(password.size()>=12 && password.find_first_of("\r\n")==Text::npos,"同步密码需 12 至 256 个 UTF-8 字节");
    auto target=contentDigest(field(j,"url",2048)+"\n"+field(j,"user",256,true));
    auto get=davRequest(j,cancel);
    bool exists=get.status==200;
    auto remote=exists?decryptBackup(parse(get.body),password):envelope(Json::object());
    validateConfiguration(remote);
    if(action=="check") return response(d,j,exists?"连接和解密成功":"服务器返回 404，请确认父目录存在。首次同步将尝试新建文件");
    require(exists || action!="pull","远端未找到配置文件");
    // Acquire the writer lock only after download. A rejected conditional PUT
    // rolls back every local mutation, including the saved recovery snapshot.
    d.exec("BEGIN IMMEDIATE");
    Json hashes=Json::object();
    {
        Query base(d,"SELECT hashes FROM sync_base WHERE target=?",{target});
        if(base.next()) hashes=parse(base.get(0));
    }
    require(exists || hashes.empty() || action=="push","远端配置已移除，请确认后选择上传");
    auto before=configuration(d);
    const auto& local=before.at("accounts");
    const auto& other=remote.at("accounts");
    auto merged=local;
    for(const auto& [id,row]:other.items()){
        if(!local.contains(id)){merged[id]=row;continue;}
        if(row==local.at(id) || action=="push") continue;
        if(action=="pull"){merged[id]=row;continue;}
        const auto base=hashes.value(id,"");
        if(base==contentDigest(row.dump())) continue;
        if(base==contentDigest(local.at(id).dump())){merged[id]=row;continue;}
        require(action=="both","两端修改了同一账号。请选择上传（本机优先）、下载（远端优先）或保留两份");
        auto copy=row;
        auto name=field(row,"name",96);
        while(name.size()>72){
            name.pop_back();
            while(!name.empty() && (static_cast<unsigned char>(name.back())&0xc0)==0x80) name.pop_back();
            if(!name.empty() && static_cast<unsigned char>(name.back())>=0xc0) name.pop_back();
        }
        auto newId=Query(d,"SELECT lower(hex(randomblob(16)))").one();
        copy["name"]=name+" (远端 "+newId.substr(0,6)+")";
        merged[newId]=std::move(copy);
    }
    auto file=envelope(std::move(merged));
    validateConfiguration(file);
    if(action!="push") change(d,before,file);
    auto out=response(d,j,action=="pull"?"已下载配置，保留本机独有账号":action=="push"?"已上传配置，保留远端独有账号":"配置同步完成，未传输对话和密钥");
    require(!cancel,"已取消同步");
    bool upload=action!="pull" && file!=remote;
    const auto& common=action=="pull"?other:file.at("accounts");
    require(!common.empty(),"没有可同步的配置");
    Json next=Json::object();
    for(const auto& [id,row]:common.items()){
        if(action!="push" || local.contains(id)) next[id]=contentDigest(row.dump());
    }
    Query(d,"INSERT OR REPLACE INTO sync_base(target,hashes) VALUES(?,?)",{target,next.dump()}).next();
    if(upload){
        require(!exists || !get.etag.empty(),"服务器没有强 ETag，已阻止覆盖");
        davRequest(j,cancel,encryptBackup(file,password).dump(),exists?get.etag:Text{});
    }
    d.exec("COMMIT");
    return out;
}

Json syncConfiguration(Db& d,Json j,const std::atomic_bool& cancel,const Vault& vault){
    if(j.value("action","")=="forget"){
        d.exec("DELETE FROM dav_settings");
        return response(d,j,"本机保存的 WebDAV 登录和加密密码已清除");
    }
    if(j.value("action","")=="undo") return synchronize(d,j,cancel);
    auto url=field(j,"url",2048),user=field(j,"user",256,true);
    auto binding="dav/"+contentDigest(url+"\n"+user);
    if(j.value("reuse",false)){
        Query saved(d,"SELECT secret FROM dav_settings WHERE slot=1 AND url=? AND user=?",{url,user});
        require(saved.next(),"地址或用户名已更改，请重新输入密码");
        auto data=parse(vault(false,binding,saved.get(0)));
        j["auth"]=field(data,"auth",1024,true);
        j["password"]=field(data,"password",256);
    }
    auto result=j.value("action","")=="history"?syncDavHistory(d,j,cancel):synchronize(d,j,cancel);
    if(j.contains("remember")){
        try{
            if(j.at("remember").get<bool>()){
                Json data={{"auth",j.at("auth")},{"password",j.at("password")}};
                Query save(d,"INSERT OR REPLACE INTO dav_settings(slot,url,user,secret) VALUES(1,?,?,?)",{url,user});
                save.blob(3,vault(true,binding,data.dump()));
                save.next();
                result["dav"]={{"url",url},{"user",user}};
            }else{
                d.exec("DELETE FROM dav_settings");
                result["dav"]=Json::object();
            }
        }catch(...){
            result["summary"]=result.at("summary").get<Text>()+"。本机登录设置保存失败，请检查系统密钥服务";
        }
    }
    return result;
}
}
