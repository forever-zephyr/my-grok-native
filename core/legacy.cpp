#include "internal.hpp"
#include <miniz.h>
#include <cstring>

namespace native::detail {
namespace {
struct Archive {
    mz_zip_archive zip{};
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

Text visibleText(const Json& message){
    Text text;
    for(auto& part:message.at("parts")){
        if(part.value("type","")!="text") continue;
        if(!text.empty()) text+='\n';
        text+=part.at("text").get_ref<const Text&>();
    }
    return trim(text);
}
}

// Convert only complete pairs from the selected branch. No archive path is written
// to disk, and settings.json, credentials, tool output and attachments are ignored.
Json legacyBackup(const Text& bytes){
    Text data=Archive(bytes).snapshot();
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
    const Text sql=Text("SELECT c.id,c.title,n.messages,n.select_index,")+(hasPin?"c.is_pinned":"0")+
                  " FROM ConversationEntity AS c "
                  "JOIN message_node AS n ON c.id=n.conversation_id ORDER BY c.update_at,c.id,n.node_index";
    Query rows(db,sql.c_str());
    Text current,question;
    size_t total=0;
    bool started=false;
    while(rows.next()){
        auto id=rows.get(0);
        require(!id.empty());
        if(id!=current){current=id;question.clear();started=false;}
        auto list=parse(rows.get(2));
        require(list.is_array());
        auto selected=sqlite3_column_int(rows.stmt.get(),3);
        require(selected>=0 && size_t(selected)<list.size());
        auto& msg=list.at(selected);
        auto role=msg.value("role","");
        if(role=="user"){question=visibleText(msg);continue;}
        if(role!="assistant" || question.empty()) continue;
        auto answer=visibleText(msg);
        if(answer.empty()) continue;
        total+=question.size()+answer.size();
        require(total<=MaxFile,"旧版文本超过导入上限");
        if(!started){
            auto title=trim(rows.get(1));
            if(title.empty()) title="旧版对话";
            if(title.size()>256) {
                size_t n=256;
                while((static_cast<unsigned char>(title[n])&0xc0)==0x80) --n;
                title.resize(n);
            }
            chats.push_back({{"title",title},{"model","grok-4.7"},{"turns",Json::array()}});
            if(rows.get(4)=="1") chats.back()["pinned"]=true;
            started=true;
        }
        chats.back()["turns"].push_back({{"q",question},{"a",answer}});
        question.clear();
    }
    require(!chats.empty(),"未发现完整的文本问答");
    Json account={{"name","旧版 My Grok"},{"model","grok-4.7"},{"proxy",""},{"chats",std::move(chats)}};
    return {{"format","my-grok-native"},{"version",1},{"accounts",Json::array({std::move(account)})}};
}
}
