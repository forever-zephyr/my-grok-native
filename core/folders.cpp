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

void organize(Db& d,const Text& owner,const Json& j){
    Query(d,"SELECT id FROM profiles WHERE id=?",{owner}).one();
    auto action=field(j,"action",12);
    auto target=field(j,"folder",32,true);
    if(!target.empty() && target!="-")
        Query(d,"SELECT id FROM folders WHERE owner=? AND id=?",{owner,target}).one();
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
        require(ids.is_array() && !ids.empty() && ids.size()<=50,"一次可移动 1 到 50 条对话");
        std::set<Text> seen;
        for(const auto& id:ids){
            auto chat=id.get<Text>();
            require(chat.size()==32 && seen.insert(chat).second);
            Query(d,"SELECT id FROM chats WHERE owner=? AND id=?",{owner,chat}).one();
            fileChat(d,chat,target);
        }
    }
    select(d,owner,target);
}

void exportFolders(Db& d,const Text& owner,const Text& chat,Json& profile){
    Query q(d,"SELECT name FROM folders WHERE owner=? AND (?='' OR id=(SELECT folder FROM filed_chats WHERE chat=?)) "
              "ORDER BY name COLLATE NOCASE",{owner,chat,chat});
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
