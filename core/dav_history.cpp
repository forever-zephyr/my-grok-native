#include "config.hpp"

namespace native::detail {
namespace {
bool validId(const Text& id){
    return id.size()==32 && id.find_first_not_of("0123456789abcdef")==Text::npos;
}
void validateThread(const Text& key,const Json& thread,bool web){
    require(validId(key) && thread.is_object() && thread.size()==3);
    auto model=modelId(thread);
    require(!web || model=="grok-web","官网对话模型无效");
    field(thread,"title",256);
    auto& turns=thread.at("turns");
    require(turns.is_array() && !turns.empty());
    for(const auto& turn:turns){
        require(turn.is_object() && turn.size()==2);
        field(turn,"q",65536);
        field(turn,"a",1024*1024);
    }
}
void link(Db& d,const Text& chat,const Text& key){
    Query(d,"INSERT INTO dav_threads(chat,remote) VALUES(?,?) ON CONFLICT(chat) DO UPDATE SET remote=excluded.remote",
          {chat,key}).next();
}
void append(Db& d,const Text& chat,const Json& turns,size_t first,const std::atomic_bool& cancel){
    for(size_t n=first;n<turns.size();++n){
        require(!cancel,"已取消历史同步");
        addTurn(d,chat,turns[n].at("q").get<Text>(),turns[n].at("a").get<Text>());
    }
}
}

// Text history is a separately confirmed operation, scoped to a single stable
// account ID. No model requests, credentials, files or hidden prompts enter it.
Json syncDavHistory(Db& d,Json j,const std::atomic_bool& cancel){
    require(j.value("confirmed",false),"请先确认同步当前账号的文字问答");
    auto owner=field(j,"owner",32);
    require(validId(owner),"请先选择账号");
    auto password=field(j,"password",256);
    require(password.size()>=12,"同步密码至少 12 字节");
    auto type=configuration(d,owner).at("accounts").at(owner).at("type").get<Text>();
    j["url"]=field(j,"url",1980)+".history-"+owner+".json";
    auto get=davRequest(j,cancel);
    Json file={{"format","my-grok-history"},{"version",1},{"owner",owner},{"type",type},{"threads",Json::object()}};
    if(get.status==200){
        file=decryptBackup(parse(get.body),password);
        require(file.is_object() && file.size()==5 && file.at("format")=="my-grok-history" &&
                file.at("version")==1 && file.at("owner")==owner && file.at("type")==type,
                "历史文件与当前账号不匹配");
    }
    auto& threads=file.at("threads");
    require(threads.is_object() && threads.size()<=10000);
    for(const auto& [key,row]:threads.items()) validateThread(key,row,type=="web");
    d.exec("BEGIN IMMEDIATE");
    d.exec("CREATE TABLE IF NOT EXISTS dav_threads(chat TEXT PRIMARY KEY REFERENCES chats(id) ON DELETE CASCADE,"
           "remote TEXT UNIQUE NOT NULL);");
    Query(d,"SELECT id FROM profiles WHERE id=?",{owner}).one();
    Query list(d,"SELECT c.id,c.title,c.model,t.remote FROM chats c LEFT JOIN dav_threads t ON t.chat=c.id "
                 "WHERE c.owner=? AND EXISTS(SELECT 1 FROM turns WHERE chat=c.id)",{owner});
    std::set<Text> matched;
    size_t received=0,uploaded=0,forks=0,bytes=0;
    while(list.next()){
        require(!cancel,"已取消历史同步");
        auto chat=list.get(0),key=list.get(3);
        if(key.empty()){
            key=Query(d,"SELECT lower(hex(randomblob(16)))").one();
            link(d,chat,key);
        }
        Json local={{"title",list.get(1)},{"model",list.get(2)},{"turns",Json::array()}};
        auto& turns=local["turns"];
        Query history(d,"SELECT q,a FROM turns WHERE chat=? ORDER BY id",{chat});
        while(history.next()){
            Json pair={{"q",history.get(0)},{"a",history.get(1)}};
            bytes+=pair.dump().size();
            require(bytes<=MaxFile,"文字历史超过 16 MiB，请改用分对话备份");
            turns.push_back(std::move(pair));
        }
        validateThread(key,local,type=="web");
        if(threads.contains(key)){
            auto& remote=threads.at(key).at("turns");
            auto common=std::min(turns.size(),remote.size());
            bool same=std::equal(turns.begin(),turns.begin()+common,remote.begin());
            bool draft=Query(d,"SELECT 1 FROM drafts WHERE chat=?",{chat}).next();
            if(!same || (draft && turns.size()<remote.size())){
                // The original local thread and its draft keep their database
                // identity. Receive the remote branch as a separate conversation.
                key=Query(d,"SELECT lower(hex(randomblob(16)))").one();
                link(d,chat,key);
                ++forks;
            }else if(turns.size()<=remote.size()){
                matched.insert(key);
                if(turns.size()<remote.size()){
                    append(d,chat,remote,turns.size(),cancel);
                    ++received;
                }
                continue;
            }
        }
        threads[key]=std::move(local);
        matched.insert(key);
        ++uploaded;
    }
    require(!threads.empty(),"没有可同步的文字问答");
    require(threads.size()<=10000,"对话数量超过上限");
    for(const auto& [key,row]:threads.items()){
        if(matched.count(key)) continue;
        auto chat=addChat(d,owner,modelId(row),field(row,"title",256));
        link(d,chat,key);
        append(d,chat,row.at("turns"),0,cancel);
        ++received;
    }
    auto result=snapshot(d,owner,j.value("chat",""),0);
    result["summary"]="文字历史已同步。上传 "+std::to_string(uploaded)+" 条对话，接收 "+
        std::to_string(received)+" 条，保留分支 "+std::to_string(forks)+" 条。";
    require(!cancel,"已取消历史同步");
    if(uploaded){
        require(get.status==404 || !get.etag.empty(),"服务器没有强 ETag，已阻止覆盖");
        davRequest(j,cancel,encryptBackup(file,password).dump(),get.status==404?Text{}:get.etag);
    }
    d.exec("COMMIT");
    return result;
}
}
