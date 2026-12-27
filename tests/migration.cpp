#include "internal.hpp"
#include <miniz.h>
#include <cstdio>
#include <iostream>
#include <stdexcept>
using namespace native;
using namespace native::detail;
#define CHECK(x) do{if(!(x)) throw std::runtime_error("failed on line "+std::to_string(__LINE__));}while(false)

Text fixture(bool hasPin=true){
    Db db(":memory:");
    db.exec("CREATE TABLE ConversationEntity(id TEXT PRIMARY KEY,title TEXT,update_at INTEGER,is_pinned INTEGER);"
            "CREATE TABLE message_node(conversation_id TEXT,node_index INTEGER,messages TEXT,select_index INTEGER);"
            "INSERT INTO ConversationEntity VALUES('a','旧版测试',1,1);");
    if(!hasPin) db.exec("ALTER TABLE ConversationEntity DROP COLUMN is_pinned");
    auto message=[](Text role,Text text){
        return Json{{"role",role},{"parts",Json::array({{{"type","text"},{"text",text}}})}};
    };
    auto insert=[&](int i,Json list,int selected){
        Query(db,"INSERT INTO message_node VALUES('a',?,?,?)",{std::to_string(i),list.dump(),std::to_string(selected)}).next();
    };
    insert(0,Json::array({message("user","我的提问")}),0);
    insert(1,Json::array({message("assistant","ignored"),message("assistant","选中的回复")}),1);
    sqlite3_int64 n=0;
    auto data=sqlite3_serialize(db.db.get(),"main",&n,0);
    mz_zip_archive zip{};
    CHECK(data && mz_zip_writer_init_heap(&zip,0,0));
    CHECK(mz_zip_writer_add_mem(&zip,"rikka_hub.db",data,size_t(n),6));
    sqlite3_free(data);
    CHECK(mz_zip_writer_add_mem(&zip,"settings.json","ignored",7,0));
    void* mem=nullptr;
    size_t len=0;
    CHECK(mz_zip_writer_finalize_heap_archive(&zip,&mem,&len));
    mz_zip_writer_end(&zip);
    Text out(static_cast<char*>(mem),len);
    mz_free(mem);
    return out;
}
int main(){
    const char* path="migration.db";
    std::remove(path);
    std::atomic_bool cancelled{false};
    auto db=[&](const Text& cmd){
        return run(path,cmd,{}, {},cancelled);
    };
    auto result=db("IMPORT\n"+fixture());
    CHECK(!result.contains("error"));
    CHECK(result.at("accounts").size()==1 && !result["accounts"][0].at("ready").get<bool>());
    CHECK(result["chats"][0]["pinned"]==true);
    auto saved=db(R"({"op":"export"})").dump();
    CHECK(saved.find("ignored")==Text::npos && saved.find("选中的回复")!=Text::npos);
    CHECK(db("IMPORT\nPKbroken").contains("error"));
    CHECK(db(R"({"op":"export"})").dump()==saved);
    auto encrypted=db(R"({"op":"export","password":"temporary-test-fixture"})").at("backup");
    CHECK(encrypted.at("format")=="my-grok-encrypted" && encrypted.dump().find("选中的回复")==Text::npos);
    CHECK(db("LOCKED\nincorrect-password\n"+encrypted.dump()).contains("error"));
    CHECK(db(R"({"op":"export"})").dump()==saved);
    CHECK(db("LOCKED\ntemporary-test-fixture\n"+encrypted.dump()).at("accounts").size()==2);
    Json many=Json::parse(saved).at("backup");
    auto& turns=many["accounts"][0]["chats"][0]["turns"];
    for(int i=1;i<52;++i) turns.push_back({{"q",std::to_string(i)},{"a","answer"}});
    auto loaded=db("IMPORT\n"+many.dump());
    CHECK(!loaded.contains("error") && loaded.at("chats").size()==1);
    Json view={{"op","view"},{"owner",loaded.at("owner")},{"chat",loaded.at("chats")[0]["id"]}};
    auto latest=db(view.dump());
    CHECK(latest.at("older")==true && latest["turns"].size()==50 && latest.at("pinned")==true);
    auto exportChat=view;
    exportChat["op"]="transcript";
    auto text=db(exportChat.dump()).at("markdown").get<Text>();
    CHECK(text.find("我的提问")<text.find("选中的回复") && text.find("选中的回复")<text.find("51"));
    CHECK(text.find("51")!=Text::npos && text.find("ignored")==Text::npos);
    view["before"]=latest["turns"][0]["id"];
    auto earlier=db(view.dump());
    CHECK(earlier.at("older")==false && earlier["turns"].size()==2);
    CHECK(earlier["turns"][1]["q"]=="1" && latest["turns"][0]["q"]=="2");
    auto unpinned=db("IMPORT\n"+fixture(false));
    CHECK(unpinned.at("chats")[0].at("pinned")==false);
    std::remove(path);
    std::cout<<"Legacy ZIP import, selected branch and rollback passed\n";
}
