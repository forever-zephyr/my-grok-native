#include "internal.hpp"
#include <cstdio>
#include <stdexcept>

using namespace native;
#define CHECK(x) do { if(!(x)) throw std::runtime_error("history batch check failed at "+std::to_string(__LINE__)); } while(false)

namespace {
constexpr auto path="history-batch.db";
const std::atomic_bool stop{false};
Json request(const Json& j){
    return run(path,j.dump(),{},{},stop,{});
}
Json call(const Json& j){
    auto result=request(j);
    if(result.contains("error")) throw std::runtime_error(result.at("error").get<Text>());
    return result;
}
void rejected(const Json& j){
    auto result=request(j);
    CHECK(result.contains("error") && !result.contains("backup") && !result.contains("markdown"));
}
}

int main(){
    std::remove(path);
    const auto owner=call({{"op","saveWeb"},{"name","Work"}}).at("owner").get<Text>();
    auto record=[&](const Text& text,const Text& chat=""){
        return call({{"op","record"},{"owner",owner},{"chat",chat},{"text",text},{"answer","reply "+text}});
    };
    const auto first=record("First topic").at("chat").get<Text>();
    const auto more=record("Needle",first);
    const auto second=record("Second topic").at("chat").get<Text>();
    const auto other=record("Unselected completely").at("chat").get<Text>();
    const auto otherOwner=call({{"op","saveWeb"},{"name","Personal"}}).at("owner").get<Text>();
    const auto foreign=call({{"op","record"},{"owner",otherOwner},{"text","Foreign"},{"answer","Unrelated"}}).at("chat");
    const auto selection=Json::array({second,first});
    auto view=[&](const Text& filter,const Text& search="",int page=0){
        auto result=call({{"op","view"},{"owner",owner},{"historyFilter",filter},{"search",search},{"page",page}});
        CHECK(result.at("historyFilter")==filter && result.at("search")==search);
        return result;
    };
    auto folder=[&](const Text& name,const Json& ids){
        return call({{"op","organize"},{"action","create"},{"owner",owner},{"folder",""},{"name",name},{"ids",ids}})
            .at("folder").get<Text>();
    };
    folder("Excluded folder",Json::array({other}));
    const auto work=folder("Work folder",selection);
    const auto firstTurn=more.at("turns")[0].at("id");
    const auto lastTurn=more.at("turns")[1].at("id");
    Json mark={{"op","mark"},{"owner",owner},{"chat",first},{"turn",firstTurn},{"side","q"},{"enabled",true}};
    CHECK(call(mark).at("marked")==true);
    mark["turn"]=lastTurn;
    CHECK(call(mark).at("marked")==true);
    mark["enabled"]=false;
    CHECK(call(mark).at("marked")==true); // The other turn is still saved.
    mark["turn"]=firstTurn;
    CHECK(call(mark).at("marked")==false);
    CHECK(view("marked").at("chats").empty());
    mark["enabled"]=true;
    call(mark);
    Json draft={{"op","draft"},{"owner",owner},{"chat",second},{"text",""},{"fork",""},{"previous",""},{"reply","Unsent reply"}};
    call(draft);
    draft["chat"]=other;
    call(draft);
    draft["chat"]="";
    call(draft);
    CHECK(view("draft").at("chats").size()==1);
    CHECK(view("draft","Unsent").at("chats").empty());
    const auto matching=view("marked","NEEDLE").at("chats");
    CHECK(matching.size()==1 && matching[0].at("id")==first && matching[0].at("turnCount")==2);
    CHECK(matching[0].at("marked")==true && matching[0].at("hasDraft")==false);
    CHECK(view("marked","Second").at("chats").empty());
    rejected({{"op","view"},{"owner",owner},{"historyFilter","typo"}});
    Json pin={{"op","organize"},{"owner",owner},{"chat",first},{"action","pin"},{"folder",work},{"enabled",true},
              {"ids",selection},{"historyFilter","pinned"},{"search","topic"},{"before",lastTurn}};
    Json backup={{"op","export"},{"owner",owner},{"ids",selection}};
    Json markdown={{"op","transcript"},{"owner",owner},{"ids",selection}};
    for(auto bad:{Json(nullptr),Json::array(),Json::array({first,first}),Json::array({first,foreign}),
                  Json::array({first,Text(32,'0')}),Json::array({first,42}),Json("all")}){
        for(auto cmd:{pin,backup,markdown}){
            cmd["ids"]=bad;
            rejected(cmd);
        }
    }
    for(auto cmd:{backup,markdown}){
        cmd["chat"]=first;
        rejected(cmd);
        cmd["chat"]="";
        cmd["owner"]="";
        rejected(cmd);
    }
    auto config=backup;
    config["config"]=true;
    rejected(config);
    auto protectedText=markdown;
    protectedText["password"]="never-plaintext";
    rejected(protectedText);
    CHECK(view("pinned").at("chats").empty());
    auto invalid=pin;
    invalid["historyFilter"]="unknown";
    rejected(invalid); // Rebuilding the snapshot fails after the update. Roll back both pins.
    CHECK(view("pinned").at("chats").empty());
    auto pinned=call(pin);
    CHECK(pinned.at("chats").size()==2 && pinned.at("folder")==work && pinned.at("search")=="topic");
    CHECK(pinned.at("chat")==first && pinned.at("before")==lastTurn && pinned.at("turns").size()==1);
    CHECK(pinned.at("pinned")==true && call(pin).at("chats")==pinned.at("chats"));
    call({{"op","context"},{"owner",owner},{"context",{{"prompt","Account only"},{"rounds",2}}}});
    call({{"op","context"},{"owner",owner},{"chat",first},{"context",{{"prompt","Selected prompt"},{"rounds",1}}}});
    const auto copy=call(backup);
    const auto& account=copy.at("backup").at("accounts")[0];
    CHECK(copy.at("exportedChats")==2 && account.at("folders")==Json::array({"Work folder"}));
    CHECK(account.at("chats")[0].at("title")=="Second topic" && account.at("chats")[1].at("title")=="First topic");
    CHECK(account.at("chats")[1].at("turns")[0].at("marks")=="q" && account.at("chats")[0].at("pinned")==true);
    CHECK(account.at("chats")[1].at("context").at("prompt")=="Selected prompt");
    const auto text=call(markdown).at("markdown").get<Text>();
    CHECK(text.find("# Second topic")==0 && text.find("---\n\n# First topic")!=Text::npos && text.find("Needle")!=Text::npos);
    for(auto excluded:{"Unselected","Excluded folder","Account only","Unsent reply","Foreign"}){
        CHECK(copy.dump().find(excluded)==Text::npos && text.find(excluded)==Text::npos);
    }
    CHECK(text.find("Selected prompt")==Text::npos && text.find("Work folder")==Text::npos);
    CHECK(call({{"op","view"}}).at("owner")==otherOwner);
    CHECK(call({{"op","view"},{"owner",owner},{"chat",second}}).at("draft").at("reply")=="Unsent reply");
    auto restored=call({{"op","import"},{"backup",copy.at("backup")}});
    CHECK(restored.at("chats").size()==2 && restored.at("folders").size()==1 && restored.at("folders")[0].at("count")==2);
    pin["enabled"]=false;
    CHECK(call(pin).at("chats").empty() && view("").at("chats").size()==2);
    call({{"op","organize"},{"owner",owner},{"action","select"},{"folder",""}});
    CHECK(view("draft").at("chats").size()==2);
    // The first marked conversation is now older than a full unfiltered page.
    Json ids=Json::array();
    {
        detail::Db d(path);
        d.exec("BEGIN IMMEDIATE");
        for(int i=0;i<51;++i){
            auto id=detail::addChat(d,owner,"grok-web","Series "+std::to_string(i));
            auto turn=detail::addTurn(d,id,"question","answer");
            detail::Query(d,"INSERT INTO message_marks(turn,side) VALUES(?,'a')",{turn}).next();
            ids.push_back(id);
        }
        d.exec("COMMIT");
    }
    CHECK(view("marked","first").at("chats").at(0).at("id")==first);
    CHECK(view("marked","Series").at("more")==true);
    auto last=view("marked","Series",1);
    CHECK(last.at("more")==false && last.at("chats").size()==1 && last.at("chats")[0].at("id")==ids[0]);
    backup["ids"]=ids;
    rejected(backup);
    ids.erase(50);
    backup["ids"]=ids;
    const auto fifty=call(backup).at("backup").at("accounts")[0];
    CHECK(fifty.at("chats").size()==50 && !fifty.contains("folders"));
    CHECK(fifty.at("chats")[10].at("title")=="Series 10");
    call({{"op","deleteChat"},{"owner",owner},{"chat",first}});
    rejected(markdown);
    std::remove(path);
}
