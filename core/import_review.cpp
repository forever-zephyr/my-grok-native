#include "import_review.hpp"
#include "config.hpp"

namespace native::detail {
Json ImportRequest::decode(const Text& command,ImportStats& stats) {
    review=command.rfind("REVIEW\n",0)==0;
    apply=command.rfind("APPLY!\n",0)==0;
    size_t offset=7;
    Text password;
    if(review || apply){
        auto end=command.find('\n',offset);
        require(end!=Text::npos && end-offset<=8192,"导入选项无效，请重新选择文件");
        options=parse(command.substr(offset,end-offset));
        const bool retain=apply && options.contains("returnOwner") && options.contains("returnChat");
        require(options.is_object() && options.size()==(apply?(retain?6u:4u):2u));
        password=field(options,"password",256,true);
        options.erase("password");
        originals=options.at("originals").get<bool>();
        require(password.find_first_of("\r\n")==Text::npos,"密码不能包含换行");
        offset=end+1;
    }else{
        originals=command.rfind("MEDIA!\n",0)==0;
        if(originals || command.rfind("LOCKED\n",0)==0){
            auto end=command.find('\n',offset);
            require(end!=Text::npos && end-offset<=256);
            password=command.substr(offset,end-offset);
            offset=end+1;
        }
    }
    stats.originals=originals;
    require(command.size()>offset && command.size()-offset<=MaxFile,"请选择非空备份，最多 16 MiB");
    const auto bytes=command.substr(offset);
    if(review || apply) fingerprint=contentDigest(bytes);
    bool legacy=bytes.rfind("PK",0)==0;
    auto file=legacy?legacyBackup(bytes,stats):parse(bytes);
    if(file.value("format","")=="my-grok-encrypted") file=decryptBackup(file,password);
    else{
        require(password.empty(),"普通备份无需密码，请清空密码再导入");
        if(!legacy) stats.originals=false;
    }
    return file;
}

namespace {
bool hasPrompt(const Json& entry){
    return entry.contains("context") && !entry.at("context").at("prompt").get_ref<const Text&>().empty();
}
Text backupType(const Json& item){
    return item.contains("chatgpt")?"chatgpt":item.contains("web")?"web":item.contains("local")?"local":"api";
}
}

Json ImportRequest::preview(Db& d,const Json& file,const ImportStats& stats,const std::atomic_bool& cancel) const {
    require(!cancel,"导入已取消");
    const bool config=file.at("format")=="my-grok-config";
    const auto& entries=file.at("accounts");
    require(!entries.empty() && entries.size()<=256,"文件需包含 1 至 256 个账号");
    Json local;
    std::set<Text> names;
    if(config){
        validateConfiguration(file);
        local=configuration(d).at("accounts");
    }else{
        // Validate all nested fields with the real restore path, without writing to the user's DB.
        Db scratch(":memory:");
        sqlite3_limit(scratch.db.get(),SQLITE_LIMIT_LENGTH,MaxAttachments+4096);
        scratch.exec("BEGIN");
        auto counters=stats;
        std::vector<Text> ids;
        restore(scratch,file,counters,ids,cancel);
        scratch.exec("ROLLBACK");
        // Appending does not replace settings. Include the destination profiles that determine naming.
        local=Json::array();
        Query rows(d,"SELECT id,name,model,proxy FROM profiles ORDER BY id");
        while(rows.next()){
            names.insert(rows.get(1));
            local.push_back(Json::array({rows.get(0),rows.get(1),rows.get(2),rows.get(3)}));
        }
    }
    Json items=Json::array();
    for(const auto& [id,entry]:entries.items()){
        require(!cancel,"导入已取消");
        Profile profile(entry);
        Text type=config?field(entry,"type",8):backupType(entry);
        Text action="add",problem,previous;
        size_t chats=0,turns=0;
        bool prompt=hasPrompt(entry);
        if(config){
            if(local.contains(id)){
                const auto& old=local.at(id);
                previous=old.at("name").get<Text>();
                action=old==entry?"same":"merge";
            }
            if(auto reason=configurationConflict(d,id,profile,type)){
                action="blocked";
                problem=reason;
            }
        }else{
            const auto reserved=availableBackupName(profile.name,[&](const Text& name){return names.count(name);});
            names.insert(reserved);
            if(reserved!=profile.name) action="rename";
            for(const auto& chat:entry.at("chats")){
                ++chats;
                turns+=chat.at("turns").size();
                prompt=prompt || hasPrompt(chat);
            }
        }
        items.push_back({{"index",items.size()},{"type",type},{"action",action},{"problem",problem},
                         {"name",profile.name},{"previousName",previous},{"model",profile.model},
                         {"chats",chats},{"turns",turns},{"hasPrompt",prompt},{"proxy",profile.proxy}});
    }
    // A change detector, not an authorization token. Recompute under the writer lock on confirmation.
    const Text receipt=contentDigest(fingerprint+(originals?"1":"0")+contentDigest(local.dump())+contentDigest(items.dump()));
    return {{"importKind",config?"config":"backup"},{"receipt",receipt},{"items",std::move(items)}};
}

void ImportRequest::select(Db& d,Json& file,const ImportStats& stats,const std::atomic_bool& cancel) const {
    const auto& selection=options.at("selection");
    require(selection.is_array() && !selection.empty() && selection.size()<=256,"请至少选择一个可导入的账号");
    const auto report=preview(d,file,stats,cancel);
    require(field(options,"receipt",64)==report.at("receipt"),"文件或本机配置已变化，请重新预览");
    const auto& items=report.at("items");
    std::set<size_t> selected;
    for(const auto& index:selection){
        require(index.is_number_integer() && index.get<uint64_t>()<items.size(),"所选账号无效，请重新预览");
        auto n=index.get<size_t>();
        require(selected.insert(n).second && items.at(n).at("action")!="blocked","包含重复或有冲突的账号，请重新选择");
    }
    auto& entries=file.at("accounts");
    Json kept=entries.is_object()?Json::object():Json::array();
    size_t ordinal=0;
    for(auto it=entries.begin();it!=entries.end();++it){
        if(!selected.count(ordinal++)) continue;
        if(entries.is_object()) kept[it.key()]=std::move(it.value());
        else kept.push_back(std::move(it.value()));
    }
    entries=std::move(kept);
}
}
