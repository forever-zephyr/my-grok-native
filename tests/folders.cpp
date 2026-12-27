#include "engine.hpp"
#include <cstdio>
#include <iostream>
#include <stdexcept>

using namespace native;
#define CHECK(x) do {if(!(x)) throw std::runtime_error("folder check failed at line "+std::to_string(__LINE__));} while(false)

int main(){
    const char* path="folders.db";
    std::remove(path);
    std::atomic_bool stop{false};
    Vault vault=[](bool,const Text&,const Text& bytes){return bytes;};
    Transport fake=[](const Request& req,const Sink& sink,const std::atomic_bool&){
        CHECK(req.body.find("private folder")==Text::npos);
        sink("data: {\"type\":\"response.output_text.delta\",\"delta\":\"reply\"}\n\n"
             "data: {\"type\":\"response.completed\"}\n\n");
    };
    auto exec=[&](const Json& j){return run(path,j.dump(),vault,[](const Text&){},stop,fake);};
    Json account={{"op","save"},{"name","Alice"},{"model","fast"},{"key","fake"},{"proxy",""}};
    Text alice=exec(account).at("owner");
    account["name"]="Bob";
    Text bob=exec(account).at("owner");
    auto organize=[&](Text owner,Text action,Text folder="",Text name="",Json ids=nullptr){
        Json cmd={{"op","organize"},{"owner",owner},{"action",action},{"folder",folder},{"name",name}};
        if(!ids.is_null()) cmd["ids"]=ids;
        return exec(cmd);
    };
    auto send=[&](Text owner,Text text){return exec({{"op","send"},{"owner",owner},{"text",text}});};
    auto view=[&](Text owner){return exec({{"op","view"},{"owner",owner}});};
    Text foreign=send(bob,"other").at("chat");
    Text first=send(alice,"shared word").at("chat");
    Text work=organize(alice,"create","","private folder").at("folder");
    CHECK(!work.empty() && view(alice).at("chats").empty());
    CHECK(view(bob).at("folders").empty());
    CHECK(organize(bob,"select",work).contains("error"));
    CHECK(organize(bob,"delete",work).contains("error"));
    CHECK(organize(bob,"rename",work,"bad").contains("error"));
    CHECK(organize(alice,"create",""," PRIVATE FOLDER ").contains("error"));
    for(auto invalid:{" ","未分类","全部","two\nlines"}) CHECK(organize(alice,"create","",invalid).contains("error"));
    auto second=send(alice,"shared word");
    CHECK(second.at("chats").size()==1 && second.at("chats")[0].at("folder")==work);
    Text thread=second.at("chat");
    auto fork=exec({{"op","send"},{"owner",alice},{"chat",thread},{"fork",second["turns"][0]["id"]},{"text","edit"}});
    CHECK(fork.at("folders")[0].at("count")==2);
    CHECK(exec({{"op","view"},{"owner",alice},{"search","shared"}}).at("chats").size()==1);
    CHECK(organize(alice,"move",work,"",Json::array({first,foreign})).contains("error"));
    CHECK(organize(alice,"move",work,"",Json::array({first,first})).contains("error"));
    CHECK(organize(alice,"select","-").at("chats").size()==1);
    CHECK(organize(alice,"select").at("chats").size()==3);
    auto moved=organize(alice,"create","","收集",Json::array({first,thread}));
    CHECK(moved.at("chats").size()==2);
    Text box=moved.at("folder");
    CHECK(organize(alice,"rename",box,"整理").at("folder")==box);
    CHECK(!exec({{"op","pin"},{"owner",alice},{"chat",first},{"enabled",true}}).contains("error"));
    CHECK(view(alice).at("chats")[0].at("id")==first);
    auto one=exec({{"op","export"},{"owner",alice},{"chat",thread}}).at("backup");
    CHECK(one.at("accounts")[0].at("folders").size()==1 && one.dump().find("private folder")==Text::npos);
    CHECK(one.at("accounts")[0].at("chats")[0].at("folder")=="整理");
    auto file=exec({{"op","export"},{"owner",alice}}).at("backup");
    CHECK(file.at("accounts")[0].at("chats").size()==3);
    auto invalid=file;
    invalid["accounts"][0]["chats"][0]["folder"]="unknown";
    CHECK(exec({{"op","import"},{"backup",invalid}}).contains("error"));
    CHECK(view(alice).at("accounts").size()==2);
    auto copy=exec({{"op","import"},{"backup",file}});
    CHECK(copy.at("folder")=="" && copy.at("folders").size()==2 && copy.at("chats").size()==3);
    CHECK(copy.at("chats")[0].at("folder")!=box && copy.at("chats")[0].at("folder")!="");
    auto removed=organize(alice,"delete",box);
    CHECK(removed.at("folder")=="" && removed.at("chats").size()==3 && removed.at("chats")[0].at("pinned")==true);
    CHECK(organize(alice,"select","-").at("chats").size()==2);
    CHECK(organize(alice,"move","-","",Json::array({fork.at("chat")})).at("chats").size()==3);
    CHECK(view(bob).at("chats").size()==1);
    CHECK(exec({{"op","deleteAccount"},{"owner",alice}}).at("accounts").size()==2);
    std::remove(path);
    std::cout<<"Folder isolation, selection, batch moves and backups passed\n";
}
