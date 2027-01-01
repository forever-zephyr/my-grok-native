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
    // Db creates Native's model favorites. The old app used the same name for node references.
    db.exec("DROP TABLE favorites;"
            "CREATE TABLE ConversationEntity(id TEXT PRIMARY KEY,title TEXT,update_at INTEGER,is_pinned INTEGER);"
            "CREATE TABLE message_node(conversation_id TEXT,node_index INTEGER,messages TEXT,select_index INTEGER);"
            "INSERT INTO ConversationEntity VALUES('a','旧版测试',1,1);");
    if(!hasPin) db.exec("ALTER TABLE ConversationEntity DROP COLUMN is_pinned");
    else db.exec("CREATE TABLE conversation_folder(id TEXT PRIMARY KEY,assistant_id TEXT,name TEXT);"
                 "ALTER TABLE ConversationEntity ADD COLUMN assistant_id TEXT DEFAULT 'b';"
                 "ALTER TABLE ConversationEntity ADD COLUMN folder_id TEXT DEFAULT 'work2';"
                 "INSERT INTO conversation_folder VALUES('work','a','工作'),('work2','b','工作');");
    auto message=[](Text role,Text text){
        return Json{{"role",role},{"parts",Json::array({{{"type","text"},{"text",text}}})}};
    };
    auto insert=[&](int i,Json list,int selected){
        Query(db,"INSERT INTO message_node VALUES('a',?,?,?)",{std::to_string(i),list.dump(),std::to_string(selected)}).next();
    };
    auto question=message("user","我的提问");
    auto doc=[](const Text& url,const Text& label){
        return Json{{"type","document"},{"url",url},{"fileName",label}};
    };
    question["parts"].push_back(doc("file:///data/user/0/com.example/files/upload/a-1.txt","附件.txt"));
    question["parts"].push_back(doc("file:///data/user/0/com.example/files/upload/missing.txt","缺失.txt"));
    question["parts"].push_back(doc("https://example.org/files/upload/a-1.txt","外部.txt"));
    question["parts"].push_back(doc("file:///files/upload/../a-1.txt","无效.txt"));
    auto alternate=message("user","");
    alternate["parts"].push_back({{"type","image"},{"url","file:///data/user/0/com.example/files/upload/b.png"}});
    insert(0,Json::array({question,alternate}),0);
    insert(1,Json::array({message("assistant","其他回复"),message("assistant","选中的回复")}),1);
    if(hasPin) db.exec("ALTER TABLE message_node ADD COLUMN id TEXT;"
                       "UPDATE message_node SET id='part'||node_index;"
                       "CREATE TABLE favorites(type TEXT,ref_key TEXT UNIQUE);"
                       "INSERT INTO favorites VALUES('node','node:a:part1'),('node','node:other:part0');");
    sqlite3_int64 n=0;
    auto data=sqlite3_serialize(db.db.get(),"main",&n,0);
    mz_zip_archive zip{};
    CHECK(data && mz_zip_writer_init_heap(&zip,0,0));
    CHECK(mz_zip_writer_add_mem(&zip,"rikka_hub.db",data,size_t(n),6));
    sqlite3_free(data);
    CHECK(mz_zip_writer_add_mem(&zip,"upload/a-1.txt","private\0doc",11,0));
    CHECK(mz_zip_writer_add_mem(&zip,"upload/b.png","image",5,0));
    CHECK(mz_zip_writer_add_mem(&zip,"upload/not-linked.txt","ignored",7,0));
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
    const auto legacy=fixture();
    Json options={{"password",""},{"originals",false}};
    auto review=db("REVIEW\n"+options.dump()+"\n"+legacy);
    CHECK(review.at("importKind")=="backup" && review.at("items").size()==1);
    CHECK(review.at("items")[0].at("chats")==1 && review.at("items")[0].at("turns")==1);
    CHECK(review.dump().find("我的提问")==Text::npos && db(R"({"op":"view"})").at("accounts").empty());
    options["receipt"]=review.at("receipt");
    options["selection"]=Json::array({0});
    auto result=db("APPLY!\n"+options.dump()+"\n"+legacy);
    CHECK(!result.contains("error"));
    CHECK(result.at("accounts").size()==1 && !result["accounts"][0].at("ready").get<bool>());
    CHECK(result["chats"][0]["pinned"]==true);
    CHECK(result.at("folders").size()==2);
    CHECK(result.at("folders")[1].at("name")=="工作 (2)");
    CHECK(result.at("chats")[0].at("folder")==result.at("folders")[1].at("id"));
    auto saved=db(R"({"op":"export"})").dump();
    CHECK(saved.find("ignored")==Text::npos && saved.find("选中的回复")!=Text::npos);
    CHECK(saved.find("其他回复")!=Text::npos && saved.find("file:///")==Text::npos);
    CHECK(saved.find("private")==Text::npos && saved.find("附件.txt")!=Text::npos);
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
    CHECK(unpinned.at("folders").empty());
    CHECK(unpinned.at("chats")[0].at("pinned")==false);
    auto media=db("MEDIA!\n\n"+fixture());
    CHECK(media.contains("summary") && media["summary"].get<Text>().find("已恢复 2")!=Text::npos);
    auto select=[&](const Json& imported){
        return Json{{"op","view"},{"owner",imported.at("owner")},{"chat",imported.at("chats")[0]["id"]}};
    };
    auto req=select(media);
    auto turnsView=db(req.dump()).at("turns");
    CHECK(turnsView[0].at("marks")=="a");
    const auto& v=turnsView[0]["versions"];
    CHECK(v["q"]["count"]==2 && v["a"]["selected"]==1 && v["q"]["files"][0]["available"]==true);
    for(int n=1;n<4;++n) CHECK(v["q"]["files"][n]["available"]==false);
    req["turn"]=turnsView[0]["id"];
    req["op"]="attachment";req["side"]="q";req["index"]=0;req["file"]=0;
    auto binary=db(req.dump()).at("bytes").get_binary();
    CHECK(Text(binary.begin(),binary.end())==Text("private\0doc",11));
    auto denied=req;
    denied["owner"]=result["owner"];
    CHECK(db(denied.dump()).contains("error"));
    denied["op"]="version";
    CHECK(db(denied.dump()).contains("error"));
    req["op"]="version";
    req["side"]="a";req["index"]=0;
    CHECK(db(req.dump()).at("turns")[0]["a"]=="其他回复");
    req["index"]=45;
    CHECK(db(req.dump()).contains("error"));
    req["side"]="q";req["index"]=1;
    CHECK(db(req.dump()).at("turns")[0]["q"]=="［仅附件］");
    req["op"]="attachment";req["index"]=0;
    CHECK(db(req.dump()).contains("error"));
    req["index"]=1;
    CHECK(db(req.dump()).at("bytes").get_binary().size()==5);
    req["op"]="transcript";
    auto switched=db(req.dump()).at("markdown").get<Text>();
    CHECK(switched.find("其他回复")!=Text::npos && switched.find("选中的回复")==Text::npos);
    req["op"]="export";
    auto plain=db(req.dump()).at("backup");
    CHECK(plain.dump().find("\"data\"")==Text::npos && plain.dump().find("选中的回复")!=Text::npos);
    auto bad=plain;
    bad["accounts"][0]["chats"][0]["turns"][0]["versions"]["a"]["selected"]=99;
    CHECK(db("IMPORT\n"+bad.dump()).contains("error"));
    req["originals"]=true;
    CHECK(db(req.dump()).contains("error"));
    req["password"]="secure-test-pass";
    auto locked=db(req.dump()).at("backup").dump();
    auto selectedExport=req;
    selectedExport["ids"]=Json::array({req.at("chat")});
    selectedExport["chat"]="";
    auto selectedArchive=db(selectedExport.dump());
    CHECK(selectedArchive.at("exportedChats")==1);
    CHECK(decryptBackup(selectedArchive.at("backup"),"secure-test-pass")==decryptBackup(Json::parse(locked),"secure-test-pass"));
    auto roundtrip=db("MEDIA!\nsecure-test-pass\n"+locked);
    auto restored=db(select(roundtrip).dump()).at("turns")[0];
    CHECK(restored.at("marks")=="a");
    CHECK(restored["a"]=="其他回复" && restored["versions"]["q"]["files"][0]["available"]==true);
    auto noFiles=db("LOCKED\nsecure-test-pass\n"+locked);
    CHECK(db(select(noFiles).dump()).at("turns")[0]["versions"]["q"]["files"][0]["available"]==false);
    auto deletion=select(roundtrip);
    deletion["op"]="deleteTurn";
    deletion["turn"]=restored.at("id");
    auto empty=db(deletion.dump());
    CHECK(empty.at("turns").empty() && empty.at("chat")==deletion.at("chat") && empty.at("pinned")==true);
    {
        Db inspect(path);
        for(Text table:{"variants","recovered","turn_info","message_marks"}){
            auto sql="SELECT 1 FROM "+table+" WHERE turn=?";
            CHECK(!Query(inspect,sql.c_str(),{restored.at("id").get<Text>()}).next());
        }
    }
    // Removing a restored copy must leave the source conversation's files intact.
    req["op"]="attachment";
    CHECK(db(req.dump()).at("bytes").get_binary().size()==5);
    req["op"]="deleteChat";
    CHECK(db(req.dump()).at("chats").empty());
    req["op"]="attachment";
    CHECK(db(req.dump()).contains("error"));
    std::remove(path);
    std::cout<<"Legacy ZIP import, selected branch and rollback passed\n";
}
