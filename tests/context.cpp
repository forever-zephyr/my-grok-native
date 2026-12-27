#include "engine.hpp"
#include <cstdio>
#include <iostream>
#include <stdexcept>

using namespace native;
#define CHECK(x) do {if(!(x)) throw std::runtime_error("context check failed at line " + std::to_string(__LINE__));} while(false)

int main(){
    const char* db="context.db";
    std::remove(db);
    std::atomic_bool stop{false};
    Json payload;
    Vault vault=[](bool,const Text&,const Text& data){return data;};
    Transport fake=[&](const Request& request,const Sink& write,const std::atomic_bool&){
        payload=Json::parse(request.body);
        write("data: {\"type\":\"response.output_text.delta\",\"delta\":\"ok\"}\n\n"
              "data: {\"type\":\"response.completed\"}\n\n");
    };
    auto exec=[&](const Json& command){
        return run(db,command.dump(),vault,[](const Text&){},stop,fake);
    };
    Json account={{"op","save"},{"name","Work"},{"model","fast"},{"key","fake"},{"proxy",""}};
    auto first=exec(account);
    CHECK(first.at("context").at("rounds")==20);
    Text owner=first.at("owner");
    account["name"]="Home";
    Text other=exec(account).at("owner");
    Json send={{"op","send"},{"owner",owner},{"text","old"}};
    auto old=exec(send).at("chat");
    CHECK(!payload.contains("instructions"));
    Json settings={{"op","context"},{"owner",owner},{"context",{{"rounds",1},{"prompt","请简答"}}}};
    CHECK(exec(settings).at("context").at("review")==false);
    CHECK(exec({{"op","view"},{"owner",other}}).at("context").at("prompt")=="");
    CHECK(exec({{"op","view"},{"owner",owner},{"chat",old}}).at("context").at("rounds")==20);
    send["text"]="one";
    auto chat=exec(send).at("chat");
    CHECK(payload.at("instructions")=="请简答" && payload.at("input").size()==1);
    settings["context"]={{"rounds",5},{"prompt","different default"}};
    CHECK(!exec(settings).contains("error"));
    send["chat"]=chat;
    send["text"]="two";
    auto second=exec(send);
    CHECK(second.at("context").at("rounds")==1 && payload.at("instructions")=="请简答");
    send["text"]="three";
    CHECK(exec(send).at("turns").size()==3);
    CHECK(payload.at("input").size()==3 && payload.at("input")[0].at("content")=="two");
    settings["chat"]=chat;
    settings["owner"]=other;
    CHECK(exec(settings).contains("error"));
    settings["owner"]=owner;
    for(auto bad:Json::array({-1,21,2.5,true,"2",nullptr})){
        settings["context"]["rounds"]=bad;
        CHECK(exec(settings).contains("error"));
    }
    settings["context"]={{"rounds",0},{"prompt",Text(8193,'x')}};
    CHECK(exec(settings).contains("error"));
    settings["context"]["prompt"]="local only";
    settings["before"]=second.at("turns")[1].at("id");
    settings["search"]="two";
    auto limited=exec(settings);
    CHECK(limited.at("turns").size()==1 && limited.at("search")=="two");
    send["fork"]=settings["before"];
    auto branch=exec(send);
    CHECK(branch.at("chat")!=chat && branch.at("turns").size()==2);
    CHECK(payload.at("input").size()==1 && payload.at("instructions")=="local only");
    CHECK(branch.at("context").at("rounds")==0);
    CHECK(exec({{"op","transcript"},{"owner",owner},{"chat",chat}}).dump().find("local only")==Text::npos);
    auto single=exec({{"op","export"},{"owner",owner},{"chat",chat}}).at("backup");
    CHECK(!single.at("accounts")[0].contains("context"));
    CHECK(single.at("accounts")[0].at("chats")[0].at("context").at("prompt")=="local only");
    auto file=exec({{"op","export"},{"owner",owner}}).at("backup");
    auto bad=file;
    bad["accounts"][0]["chats"][1]["context"]["review"]=false;
    CHECK(exec({{"op","import"},{"backup",bad}}).contains("error"));
    CHECK(exec({{"op","view"}}).at("accounts").size()==2);
    auto imported=exec({{"op","import"},{"backup",file}});
    CHECK(imported.at("context").at("review")==true);
    account["owner"]=imported.at("owner");
    account["name"]="Restored";
    CHECK(exec(account).at("context").at("review")==true);
    send.erase("fork");
    send.erase("chat");
    send["owner"]=account["owner"];
    auto fresh=exec(send);
    CHECK(!payload.contains("instructions") && fresh.at("context").at("rounds")==5);
    CHECK(fresh.at("context").at("prompt")=="");
    send["chat"]=imported.at("chats")[0].at("id");
    auto unconfirmed=exec(send);
    CHECK(unconfirmed.at("context").at("review")==true && !payload.contains("instructions"));
    CHECK(payload.at("input").size()==1);
    settings.erase("before");
    settings["owner"]=send["owner"];
    settings["chat"]=send["chat"];
    CHECK(exec(settings).at("context").at("review")==false);
    CHECK(!exec(send).contains("error") && payload.at("instructions")=="local only");
    std::remove(db);
    std::cout<<"Chat context, request history and import review passed\n";
}
