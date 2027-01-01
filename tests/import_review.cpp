#include "internal.hpp"
#include <cstdio>
#include <stdexcept>

using namespace native;
#define CHECK(x) do { if(!(x)) throw std::runtime_error("review failure at "+std::to_string(__LINE__)); } while(false)

namespace {
struct Database {
    const char* path;
    std::atomic_bool stop{false};
    explicit Database(const char* file):path(file){ std::remove(path); }
    ~Database(){ std::remove(path); }

    Json raw(const Text& request) const { return run(path,request,{},{},stop); }
    Json call(const Json& request) const {
        auto result=raw(request.dump());
        CHECK(!result.contains("error"));
        return result;
    }
    Json exportFile(bool config=false,const Text& password={}) const {
        return call({{"op","export"},{"config",config},{"password",password}}).at("backup");
    }
    Json review(const Text& bytes,const Text& password={}) const {
        Json options={{"password",password},{"originals",false}};
        return raw("REVIEW\n"+options.dump()+"\n"+bytes);
    }
    Json apply(const Text& bytes,const Json& preview,const Json& selection,const Text& password={}) const {
        Json options={{"password",password},{"originals",false},{"receipt",preview.at("receipt")},{"selection",selection}};
        return raw("APPLY!\n"+options.dump()+"\n"+bytes);
    }
};

void rejected(const Json& result){
    CHECK(result.contains("error") && !result.contains("importedAccounts") && !result.contains("receipt"));
    CHECK(result.dump().find("private-")==Text::npos);
}

void checkPreview(const Json& preview,const Text& kind,size_t count){
    CHECK(preview.at("importKind")==kind);
    const auto receipt=preview.at("receipt").get<Text>();
    CHECK(receipt.size()==64 && receipt.find_first_not_of("0123456789abcdefABCDEF")==Text::npos);
    CHECK(preview.dump().find("private-")==Text::npos);
    const auto& items=preview.at("items");
    CHECK(items.is_array() && items.size()==count);
    for(size_t i=0;i<count;++i){
        const auto& row=items.at(i);
        CHECK(row.at("index").is_number_integer() && row.at("index")==i);
        for(auto key:{"name","model","type","action","problem","proxy","previousName"})
            CHECK(row.at(key).is_string());
        CHECK(row.at("chats").is_number_integer() && row.at("turns").is_number_integer());
        CHECK(row.at("hasPrompt").is_boolean());
    }
}

void checkBackup(const Database& source){
    Database target("review-backup.db");
    const auto existing=target.call({{"op","saveWeb"},{"name","Travel"}}).at("owner");
    const auto before=target.exportFile();
    const auto file=source.exportFile();
    const Text bytes=file.dump(2);
    const auto preview=target.review(bytes);
    checkPreview(preview,"backup",3);
    const auto& rows=preview.at("items");
    CHECK(rows[0].at("type")=="web" && rows[0].at("action")=="rename");
    CHECK(rows[0].at("chats")==1 && rows[0].at("turns")==2 && rows[0].at("hasPrompt")==true);
    CHECK(rows[1].at("type")=="local" && rows[1].at("model")=="local-one" && rows[1].at("action")=="add");
    CHECK(rows[2].at("name")=="Notes" && rows[2].at("chats")==0 && rows[2].at("hasPrompt")==false);
    CHECK(target.exportFile()==before && target.call({{"op","view"}}).at("owner")==existing);

    for(const auto& invalid:{Json::array(),Json::array({0,0}),Json::array({0,3}),Json::array({-1}),
                             Json::array({0.5}),Json::array({"0"}),Json::array({true}),Json(0),Json(nullptr)})
        rejected(target.apply(bytes,preview,invalid));
    Json incomplete={{"password",""},{"originals",false},{"receipt",preview.at("receipt")}};
    rejected(target.raw("APPLY!\n"+incomplete.dump()+"\n"+bytes));
    incomplete.erase("receipt");
    incomplete["selection"]=Json::array({0});
    rejected(target.raw("APPLY!\n"+incomplete.dump()+"\n"+bytes));
    auto stale=preview;
    stale["receipt"]=Text(64,'z');
    rejected(target.apply(bytes,stale,Json::array({0})));
    Json changedOptions={{"password",""},{"originals",true},{"receipt",preview.at("receipt")},
                         {"selection",Json::array({0})}};
    rejected(target.raw("APPLY!\n"+changedOptions.dump()+"\n"+bytes));
    rejected(target.apply(file.dump(),preview,Json::array({0}))); // Same JSON, different input bytes.
    // The displayed counts and account names are unchanged, only the hidden answer differs.
    auto edited=file;
    edited["accounts"][0]["chats"][0]["turns"][0]["a"]="private-edited";
    rejected(target.apply(edited.dump(2),preview,Json::array({0})));
    auto chain=file;
    chain["accounts"][1]["name"]="Travel (2)";
    CHECK(target.review(chain.dump()).at("items")[1].at("action")=="rename");
    auto malformed=file;
    malformed["accounts"][2]["model"]="bad model";
    rejected(target.review(malformed.dump()));
    target.stop=true;
    rejected(target.review(bytes));
    rejected(target.apply(bytes,preview,Json::array({0})));
    target.stop=false;
    CHECK(target.exportFile()==before);

    // Fail after a complete profile and its conversation have been inserted into the real database.
    {
        detail::Db db(target.path);
        db.exec("CREATE TRIGGER fail_second BEFORE INSERT ON profiles WHEN NEW.name='Notes' "
                "AND EXISTS(SELECT 1 FROM profiles WHERE name='Travel (2)') "
                "BEGIN SELECT RAISE(ABORT,'second insert rejected'); END;");
    }
    rejected(target.apply(bytes,preview,Json::array({0,2})));
    CHECK(target.exportFile()==before && target.call({{"op","view"}}).at("owner")==existing);
    {
        detail::Db db(target.path);
        CHECK(detail::Query(db,"SELECT count(*) FROM turns").one()=="0");
        db.exec("DROP TRIGGER fail_second");
    }
    // Selection is a set of source indices. It must not reorder the restored accounts.
    const auto result=target.apply(bytes,preview,Json::array({2,0}));
    CHECK(result.at("importKind")=="backup" && result.at("setupCount")==0);
    const auto& accounts=result.at("accounts");
    CHECK(accounts.size()==3 && accounts[0].at("id")==existing);
    CHECK(accounts[1].at("name")=="Travel (2)" && accounts[2].at("name")=="Notes");
    CHECK(result.at("importedAccounts")==Json::array({accounts[1].at("id"),accounts[2].at("id")}));
    CHECK(result.at("owner")==accounts[1].at("id"));
    CHECK(target.exportFile().at("accounts")[1].at("chats")==file.at("accounts")[0].at("chats"));
}

void checkEncrypted(const Database& source){
    Database target("review-encrypted.db");
    const Text password="review-test-password";
    auto bytes=source.exportFile(false,password).dump();
    rejected(target.review(bytes,"different-test-password"));
    const auto preview=target.review(bytes,password);
    checkPreview(preview,"backup",3);
    CHECK(preview.dump().find(password)==Text::npos);
    CHECK(target.call({{"op","view"}}).at("accounts").empty());
    const auto result=target.apply(bytes,preview,Json::array({1}),password);
    CHECK(result.at("importedAccounts").size()==1 && result.at("accounts").size()==1);
    CHECK(result.at("accounts")[0].at("local")==true && result.at("accounts")[0].at("name")=="Home");
}

void checkConfiguration(Json file){
    Database target("review-config.db");
    const Text first(32,'1'),second(32,'2'),third(32,'3');
    const auto bytes=file.dump();
    auto preview=target.review(bytes);
    checkPreview(preview,"config",3);
    CHECK(preview.at("items")[0].at("hasPrompt")==true);
    for(const auto& item:preview.at("items"))
        CHECK(item.at("action")=="add" && item.at("chats")==0 && item.at("turns")==0);
    CHECK(target.call({{"op","view"}}).at("accounts").empty());
    auto applied=target.apply(bytes,preview,Json::array({1,0}));
    CHECK(applied.at("importKind")=="config" && applied.at("importedAccounts")==Json::array({first,second}));
    CHECK(applied.at("accounts").size()==2);
    preview=target.review(bytes);
    CHECK(preview.at("items")[0].at("action")=="same" && preview.at("items")[2].at("action")=="add");
    CHECK(target.apply(bytes,preview,Json::array({0})).at("importedAccounts")==Json::array({first}));

    target.call({{"op","saveWeb"},{"name","Taken"}});
    const auto chat=target.call({{"op","record"},{"owner",first},
                                 {"text","private-existing"},{"answer","private-local"}}).at("chat");
    const auto original=target.exportFile(true);
    auto& rows=file["accounts"];
    rows[first]["name"]="Travel revised";
    rows[second]["type"]="api"; // Local and API configurations cannot be merged under the same ID.
    rows[third]["name"]="Taken"; // A different local ID already has this name.
    const auto changes=file.dump();
    preview=target.review(changes);
    checkPreview(preview,"config",3);
    CHECK(preview.at("items")[0].at("action")=="merge" && preview.at("items")[0].at("previousName")=="Travel");
    for(int index:{1,2}){
        const auto& blocked=preview.at("items").at(index);
        CHECK(blocked.at("action")=="blocked" && !blocked.at("problem").get<Text>().empty());
        rejected(target.apply(changes,preview,Json::array({0,index})));
    }
    CHECK(target.exportFile(true)==original);
    target.call({{"op","saveWeb"},{"owner",first},{"name","Local edit"}});
    auto local=target.exportFile(true);
    rejected(target.apply(changes,preview,Json::array({0})));
    CHECK(target.exportFile(true)==local);
    preview=target.review(changes);
    CHECK(preview.at("items")[0].at("previousName")=="Local edit");
    Json foreground={{"password",""},{"originals",false},{"receipt",preview.at("receipt")},
                     {"selection",Json::array({0})},{"returnOwner",first},{"returnChat",chat}};
    applied=target.raw("APPLY!\n"+foreground.dump()+"\n"+changes);
    CHECK(applied.at("owner")==first && applied.at("chat")==chat);
    CHECK(applied.at("importedAccounts")==Json::array({first}));
    local["accounts"][first]["name"]="Travel revised";
    CHECK(target.exportFile(true)==local);
    CHECK(target.call({{"op","view"},{"owner",first},{"chat",chat}}).at("turns").at(0).at("a")=="private-local");
    // A view-only switch to a new conversation need not change the persisted active account.
    target.call({{"op","activate"},{"owner",second}});
    foreground["receipt"]=target.review(changes).at("receipt");
    foreground["returnChat"]="";
    applied=target.raw("APPLY!\n"+foreground.dump()+"\n"+changes);
    CHECK(applied.at("owner")==first && applied.at("chat")=="");
    CHECK(target.call({{"op","view"}}).at("owner")==second);
}
}

int main(){
    Database source("review-source.db");
    auto web=source.call({{"op","saveWeb"},{"name","Travel"}}).at("owner").get<Text>();
    auto local=source.call({{"op","saveLocal"},{"name","Home"},{"model","local-one"}}).at("owner").get<Text>();
    auto notes=source.call({{"op","saveWeb"},{"name","Notes"}}).at("owner").get<Text>();
    source.call({{"op","context"},{"owner",web},{"context",{{"prompt","private-prompt"},{"rounds",3}}}});
    auto chat=source.call({{"op","record"},{"owner",web},
                           {"text","private-question"},{"answer","private-answer"}}).at("chat");
    source.call({{"op","record"},{"owner",web},{"chat",chat},{"text","private-next"},{"answer","private-second"}});
    checkBackup(source);
    checkEncrypted(source);
    auto file=source.exportFile(true);
    const auto& rows=file.at("accounts");
    // Fixed IDs keep the configuration's object iteration order independent of random database IDs.
    Json ordered={{Text(32,'1'),rows.at(web)},{Text(32,'2'),rows.at(local)},{Text(32,'3'),rows.at(notes)}};
    file["accounts"]=std::move(ordered);
    checkConfiguration(std::move(file));
}
