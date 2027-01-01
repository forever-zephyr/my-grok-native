#include "folders.hpp"

namespace native::detail {
namespace {
Text checkedName(const Text& raw){
    auto name=trim(raw);
    require(!name.empty() && name.size()<=96 && name!="全部" && name!="未分类" &&
            std::none_of(name.begin(),name.end(),[](unsigned char c){return c<32 || c==127;}),
            "请填写有效的文件夹名称（最多 96 字节，不能使用“全部”或“未分类”）");
    return name;
}
Text createFolder(Db& d,const Text& owner,const Text& name){
    require(std::stoul(Query(d,"SELECT count(*) FROM folders WHERE owner=?",{owner}).one())<MaxFolders,
            "每个账号最多 128 个文件夹");
    return Query(d,"INSERT INTO folders(owner,name) VALUES(?,?) RETURNING id",{owner,name}).one();
}
void select(Db& d,const Text& owner,const Text& folder){
    Query(d,"DELETE FROM folder_selection WHERE owner=?",{owner}).next();
    if(!folder.empty())
        Query(d,"INSERT INTO folder_selection(owner,folder) VALUES(?,nullif(?,'-'))",{owner,folder}).next();
}
}

// No selection means all chats. A selected NULL folder means unfiled only.
Text selectedFolder(Db& d,const Text& owner){
    Query q(d,"SELECT ifnull(folder,'-') FROM folder_selection WHERE owner=?",{owner});
    return q.next()?q.get(0):"";
}
Json folderList(Db& d,const Text& owner){
    Json list=Json::array();
    Query q(d,"SELECT id,name,(SELECT count(*) FROM filed_chats WHERE folder=folders.id) "
              "FROM folders WHERE owner=? ORDER BY name COLLATE NOCASE,id",{owner});
    while(q.next()) list.push_back({{"id",q.get(0)},{"name",q.get(1)},{"count",std::stoul(q.get(2))}});
    return list;
}

void fileChat(Db& d,const Text& chat,const Text& folder){
    if(folder.empty() || folder=="-"){
        Query(d,"DELETE FROM filed_chats WHERE chat=?",{chat}).next();
    }else{
        Query(d,"INSERT INTO filed_chats(chat,folder) SELECT c.id,f.id FROM chats c JOIN folders f ON c.owner=f.owner "
                "WHERE c.id=? AND f.id=? ON CONFLICT(chat) DO UPDATE SET folder=excluded.folder RETURNING chat",
              {chat,folder}).one();
    }
}

// Call after opening the transaction used for the batch. Never broaden a missing
// or stale selection to all conversations, including on read-only exports.
void checkChatSelection(Db& d,const Text& owner,const Json& ids){
    require(!owner.empty() && ids.is_array() && !ids.empty() && ids.size()<=50,
            "请在同一账号下选择 1 到 50 条对话");
    std::set<Text> seen;
    for(const auto& item:ids){
        const auto& id=item.get_ref<const Text&>();
        require(id.size()==32 && id.find_first_not_of("0123456789abcdef")==Text::npos &&
                seen.insert(id).second,"所选对话无效或重复，请重新选择");
    }
    auto found=Query(d,"SELECT count(*) FROM json_each(?) s CROSS JOIN chats c ON c.id=s.value WHERE c.owner=?",
                     {ids.dump(),owner}).one();
    require(found==std::to_string(ids.size()),"部分对话不存在或不属于当前账号，请刷新后重新选择");
}

void pinChats(Db& d,const Text& owner,const Json& ids,bool enabled){
    checkChatSelection(d,owner,ids);
    Query(d,enabled?"INSERT OR IGNORE INTO pinned_chats(chat) SELECT value FROM json_each(?)":
                    "DELETE FROM pinned_chats WHERE chat IN (SELECT value FROM json_each(?))",{ids.dump()}).next();
}

void organize(Db& d,const Text& owner,const Json& j){
    Query(d,"SELECT id FROM profiles WHERE id=?",{owner}).one();
    auto action=field(j,"action",12);
    auto target=field(j,"folder",32,true);
    if(!target.empty() && target!="-")
        Query(d,"SELECT id FROM folders WHERE owner=? AND id=?",{owner,target}).one();
    if(action=="pin"){
        pinChats(d,owner,j.at("ids"),j.at("enabled").get<bool>());
        return;
    }
    if(action=="select"){
        select(d,owner,target);
        return;
    }
    if(action=="delete"){
        Query(d,"DELETE FROM folders WHERE owner=? AND id=? RETURNING id",{owner,target}).one();
        return;
    }
    if(action=="rename" || action=="create"){
        auto name=checkedName(field(j,"name",96));
        require(!Query(d,"SELECT 1 FROM folders WHERE owner=? AND name=? AND id<>?",
                      {owner,name,action=="create"?"":target}).next(),"已有同名文件夹");
        if(action=="rename"){
            Query(d,"UPDATE folders SET name=? WHERE owner=? AND id=? RETURNING id",{name,owner,target}).one();
            return;
        }
        target=createFolder(d,owner,name);
    }else require(action=="move" && !target.empty());
    if(action=="move" || j.contains("ids")){
        const auto& ids=j.at("ids");
        checkChatSelection(d,owner,ids);
        for(const auto& id:ids) fileChat(d,id.get_ref<const Text&>(),target);
    }
    select(d,owner,target);
}

void exportFolders(Db& d,const Text& owner,const Json& ids,Json& profile){
    Query q(d,"SELECT name FROM folders WHERE owner=?1 AND (?2='[]' OR id IN "
              "(SELECT f.folder FROM json_each(?2) s JOIN filed_chats f ON f.chat=s.value)) "
              "ORDER BY name COLLATE NOCASE",{owner,ids.dump()});
    while(q.next()) profile["folders"].push_back(q.get(0));
}

FolderMap importFolders(Db& d,const Text& owner,const Json& profile){
    FolderMap result;
    if(!profile.contains("folders")) return result;
    const auto& folders=profile.at("folders");
    require(folders.is_array() && folders.size()<=MaxFolders);
    for(auto& item:folders){
        auto name=checkedName(item.get<Text>());
        result.emplace(name,createFolder(d,owner,name));
    }
    return result;
}
}
