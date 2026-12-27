#include "versions.hpp"
#include "folders.hpp"
#include <map>
#include <miniz.h>
#include <cstring>

namespace native::detail {
namespace {
struct Archive {
    mz_zip_archive zip{};
    std::map<Text,int> uploads;
    size_t remaining=MaxAttachments;
    void recover(Json& file,const Text& name){
        auto found=uploads.find(name);
        if(found==uploads.end() || found->second<0) return;
        mz_zip_archive_file_stat info{};
        if(!mz_zip_reader_file_stat(&zip,found->second,&info) || !info.m_uncomp_size ||
           info.m_uncomp_size>remaining || info.m_is_encrypted || info.m_is_directory) return;
        remaining-=size_t(info.m_uncomp_size);
        Text bytes(size_t(info.m_uncomp_size),'\0');
        if(mz_zip_reader_extract_to_mem(&zip,found->second,bytes.data(),bytes.size(),0))
            file["data"]=encodeFile(bytes);
    }
    explicit Archive(const Text& bytes) {
        require(mz_zip_reader_init_mem(&zip,bytes.data(),bytes.size(),0)!=0,"无法读取 ZIP 备份");
    }
    ~Archive(){mz_zip_reader_end(&zip);}
    Text snapshot() {
        const int count=int(mz_zip_reader_get_num_files(&zip));
        require(count<=10000,"备份文件过多");
        int index=-1;
        size_t length=0;
        for(int i=0;i<count;++i){
            mz_zip_archive_file_stat info{};
            require(mz_zip_reader_file_stat(&zip,i,&info));
            Text name=info.m_filename;
            if(name=="rikka_hub-wal" || name=="rikka_hub.db-wal")
                require(info.m_uncomp_size==0,"备份含独立 WAL，请在旧版重新导出完整快照");
            if(name.rfind("upload/",0)==0 && name.size()<=187 &&
               mz_zip_reader_get_filename(&zip,i,nullptr,0)==name.size()+1){
                auto entry=uploads.emplace(name.substr(7),i);
                if(!entry.second) entry.first->second=-1;
            }
            if(name!="rikka_hub.db") continue;
            require(index<0 && info.m_uncomp_size>=100 && info.m_uncomp_size<=32*1024*1024,
                    "需要唯一且不超过 32 MiB 的旧版数据库");
            index=i;
            length=size_t(info.m_uncomp_size);
        }
        require(index>=0,"未找到 rikka_hub.db，请在旧版备份时勾选数据库");
        Text data(length,'\0');
        require(mz_zip_reader_extract_to_mem(&zip,index,data.data(),length,0),"旧版数据库解压失败");
        require(std::memcmp(data.data(),"SQLite format 3\0",16)==0);
        // sqlite3_deserialize only accepts a standalone snapshot in rollback mode.
        data[18]=data[19]=1;
        return data;
    }
};

// Map only app-local upload URIs to exact top-level archive members. Never
// resolve a device path, follow an external URL, or use the label as a path.
Text uploadName(const Json& part){
    if(!part.contains("url") || !part["url"].is_string()) return {};
    const auto& url=part["url"].get_ref<const Text&>();
    auto at=url.rfind("/files/upload/");
    if(url.rfind("file:///",0)!=0 || at==Text::npos || url.size()>1024 ||
       url.find("/../")!=Text::npos || url.find("/./")!=Text::npos) return {};
    auto name=url.substr(at+14);
    if(name.find_first_not_of(Text(alphabet)+"-_.")!=Text::npos || !supportedName(name)) return {};
    return name;
}
Json message(const Json& msg,Archive& zip,bool originals){
    Json item=Json::object();
    Text text;
    for(const auto& part:msg.at("parts")){
        auto type=part.value("type","");
        if(type=="text"){
            if(!text.empty()) text+='\n';
            text+=part.at("text").get_ref<const Text&>();
        }else if(type=="document" || type=="image" || type=="audio" || type=="video"){
            auto name=uploadName(part);
            auto label=part.value("fileName","");
            if(!supportedName(label) || (!name.empty() && label.substr(label.rfind('.'))!=name.substr(name.rfind('.'))))
                label=name;
            if(label.empty()) continue;
            require(!item.contains("files") || item["files"].size()<32,"单条旧消息附件超过 32 个");
            Json file={{"name",label}};
            if(originals && !name.empty()) zip.recover(file,name);
            item["files"].push_back(std::move(file));
        }
    }
    if(trim(text).empty()){
        if(!item.contains("files")) return nullptr;
        text="［仅附件］";
    }
    item["text"]=std::move(text);
    return item;
}
struct Node {
    Json items=Json::array();
    bool marked=false;
    int selected=-1;
    void store(Json& turn,const char* side){
        if(marked) turn["marks"]=turn.value("marks","")+side;
        auto& current=items.at(selected);
        turn[side]=std::move(current["text"]);
        current.erase("text");
        if(items.size()>1 || current.contains("files")){
            auto& v=turn["versions"][side];
            v["selected"]=selected;
            v["items"]=std::move(items);
        }
    }
};
}

Json legacyBackup(const Text& bytes,ImportStats& stats){
    Archive archive(bytes);
    Text data=archive.snapshot();
    int budget=20000;
    Db db(":memory:");
    auto raw=db.db.get();
    require(sqlite3_deserialize(raw,"main",reinterpret_cast<unsigned char*>(data.data()),
                                data.size(),data.size(),SQLITE_DESERIALIZE_READONLY)==SQLITE_OK);
    sqlite3_db_config(raw,SQLITE_DBCONFIG_DEFENSIVE,1,nullptr);
    sqlite3_limit(raw,SQLITE_LIMIT_ATTACHED,0);
    sqlite3_progress_handler(raw,1000,[](void* value){return --*static_cast<int*>(value)<=0?1:0;},&budget);
    db.exec("PRAGMA trusted_schema=OFF; PRAGMA query_only=ON; PRAGMA temp_store=MEMORY");
    require(Query(db,"SELECT count(*) FROM sqlite_schema WHERE type='table' AND name IN "
                     "('ConversationEntity','message_node') AND upper(sql) NOT LIKE '%VIRTUAL TABLE%'").one()=="2",
            "不支持此版本的旧数据库");
    Json chats=Json::array();
    bool hasPin=Query(db,"SELECT 1 FROM pragma_table_info('ConversationEntity') WHERE name='is_pinned'").next();
    bool hasFolders=Query(db,"SELECT 1 FROM sqlite_schema WHERE type='table' AND name='conversation_folder' "
                             "AND upper(sql) NOT LIKE '%VIRTUAL TABLE%'").next() &&
        Query(db,"SELECT count(*) FROM pragma_table_info('ConversationEntity') WHERE name IN ('folder_id','assistant_id')").one()=="2" &&
        Query(db,"SELECT count(*) FROM pragma_table_info('conversation_folder') WHERE name IN ('id','assistant_id','name')").one()=="3";
    // Several legacy assistants may have independent folders with the same name.
    std::map<std::pair<Text,Text>,Text> labels;
    std::set<Text> used;
    Json folders=Json::array();
    if(hasFolders){
        Query names(db,"SELECT assistant_id,id,name FROM conversation_folder ORDER BY rowid");
        while(names.next()){
            auto assistant=names.get(0),id=names.get(1),name=trim(names.get(2));
            if(assistant.empty() || id.empty() || assistant.size()>128 || id.size()>128 ||
               name.empty() || name.size()>96 || labels.size()>=MaxFolders ||
               std::any_of(name.begin(),name.end(),[](unsigned char c){return c<32 || c==127;})){
                ++stats.skippedFolders;
                continue;
            }
            auto key=std::make_pair(assistant,id);
            if(labels.count(key)) continue;
            Text label=name;
            for(int suffix=2;;++suffix){
                auto folded=label;
                for(auto& c:folded) if(c>='A' && c<='Z') c+=32;
                if(label!="全部" && label!="未分类" && used.insert(folded).second) break;
                auto tail=" ("+std::to_string(suffix)+")";
                size_t n=std::min(name.size(),96-tail.size());
                while(n<name.size() && (static_cast<unsigned char>(name[n])&0xc0)==0x80) --n;
                label=name.substr(0,n)+tail;
            }
            labels.emplace(key,label);
            folders.push_back(label);
        }
    }
    // Old My Grok stores a node reference, not a frozen copy of its text.
    bool hasMarks=Query(db,"SELECT 1 FROM sqlite_schema WHERE type='table' AND name='favorites' "
                            "AND upper(sql) NOT LIKE '%VIRTUAL TABLE%'").next() &&
        Query(db,"SELECT 1 FROM pragma_table_info('message_node') WHERE name='id'").next() &&
        Query(db,"SELECT count(*) FROM pragma_table_info('favorites') WHERE name IN ('ref_key','type')").one()=="2";
    const Text sql=Text("SELECT c.id,c.title,n.messages,n.select_index,")+(hasPin?"c.is_pinned":"0")+
                  (hasFolders?",c.assistant_id,c.folder_id":"")+
                  (hasMarks?",EXISTS(SELECT 1 FROM favorites f WHERE f.type='node' AND f.ref_key='node:'||c.id||':'||n.id)":"")+
                  " FROM ConversationEntity AS c "
                  "JOIN message_node AS n ON c.id=n.conversation_id ORDER BY c.update_at,c.id,n.node_index";
    Query rows(db,sql.c_str());
    Text current;
    Node question;
    size_t total=0;
    bool started=false;
    while(rows.next()){
        auto id=rows.get(0);
        require(!id.empty());
        if(id!=current){
            stats.skipped+=question.items.size();
            current=id;question=Node{};started=false;
        }
        auto list=parse(rows.get(2));
        require(list.is_array());
        auto selected=sqlite3_column_int(rows.stmt.get(),3);
        require(selected>=0 && size_t(selected)<list.size());
        const auto role=list.at(selected).value("role","");
        if(role!="user" && role!="assistant") continue;
        require(list.size()<=256,"单条旧消息超过 256 个版本");
        Node node;
        node.marked=hasMarks && rows.get(hasFolders?7:5)=="1";
        for(size_t i=0;i<list.size();++i){
            if(list[i].value("role","")!=role){++stats.skipped;continue;}
            auto item=message(list[i],archive,stats.originals);
            if(item.is_null()){++stats.skipped;continue;}
            total+=item.dump().size();
            require(total<=MaxFile,"旧版内容超过 16 MiB，请取消恢复附件或拆分备份");
            if(int(i)==selected) node.selected=int(node.items.size());
            node.items.push_back(std::move(item));
        }
        if(node.selected<0 && !node.items.empty()) node.selected=0;
        if(role=="user"){
            stats.skipped+=question.items.size();
            question=std::move(node);
            continue;
        }
        if(node.items.empty()) continue;
        if(question.items.empty()){stats.skipped+=node.items.size();continue;}
        if(!started){
            auto title=trim(rows.get(1));
            if(title.empty()) title="旧版对话";
            if(title.size()>256) {
                size_t n=256;
                while((static_cast<unsigned char>(title[n])&0xc0)==0x80) --n;
                title.resize(n);
            }
            chats.push_back({{"title",title},{"model","grok-4.7"},{"turns",Json::array()}});
            if(hasFolders){
                auto label=labels.find({rows.get(5),rows.get(6)});
                if(label!=labels.end()) chats.back()["folder"]=label->second;
            }
            if(rows.get(4)=="1") chats.back()["pinned"]=true;
            started=true;
        }
        Json turn=Json::object();
        question.store(turn,"q");
        node.store(turn,"a");
        chats.back()["turns"].push_back(std::move(turn));
        question=Node{};
    }
    stats.skipped+=question.items.size();
    require(!chats.empty(),"未发现可迁移的完整问答");
    Json account={{"name","旧版 My Grok"},{"model","grok-4.7"},{"proxy",""},{"chats",std::move(chats)}};
    if(!folders.empty()) account["folders"]=std::move(folders);
    return {{"format","my-grok-native"},{"version",1},{"accounts",Json::array({std::move(account)})}};
}
}
