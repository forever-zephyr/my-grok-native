#include "engine.hpp"
#include <cstdio>
#include <iostream>
#include <stdexcept>
using namespace native;
#define CHECK(x) do {if(!(x)) throw std::runtime_error("failed at line " + std::to_string(__LINE__));} while(false)

int main() {
    const char* db="test.db";
    std::remove(db);
    std::atomic_bool stop{false};
    Text received;
    int calls=0;
    Text lastAuth;
    Vault vault=[](bool seal,const Text& owner,const Text& bytes){
        return seal?owner+Text(1,'\0')+bytes:bytes.substr(owner.size()+1);
    };
    Transport fake=[&](const Request& req,const Sink& write,const std::atomic_bool&){
        ++calls;
        lastAuth=req.proxyAuth;
        if(req.models) {write(R"({"data":[{"id":"fast"}]})");return;}
        auto j=Json::parse(req.body);
        CHECK(j.at("stream")==true && j.at("store")==false);
        CHECK(j.at("model")=="fast");
        CHECK(req.key=="KEY_A" && req.proxy=="socks5h://localhost:1080");
        auto q=j.at("input").back().at("content");
        if(q=="second") CHECK(j.at("input").size()==3);
        Text reply=": heartbeat\r\ndata: {\"type\":\"response.output_text.delta\",\"delta\":\"好 😃\"}\r\n\r\n";
        for(char c:reply) write(Text(1,c));
        if(q=="broken") return;
        if(q=="cancel") stop=true;
        write("data: {\"type\":\"response.completed\"}\n\n");
    };
    auto exec=[&](Json j){
        return run(db,j.dump(),vault,[&](const Text& s){received+=s;},stop,fake);
    };
    Json a={{"op","save"},{"name","工作"},{"model","fast"},{"key","KEY_A"},{"proxy","socks5h://localhost:1080"}};
    a["auth"]="alice:password-fixture";
    auto first=exec(a);
    CHECK(!first.contains("error") && first.dump().find("KEY_A")==Text::npos);
    Text owner=first.at("owner");
    auto b=a;
    b["name"]="Home"; b["key"]="KEY_B"; b["proxy"]="http://localhost:8888";
    b["auth"]="";
    Text other=exec(b).at("owner");
    CHECK(exec({{"op","models"},{"owner",other}}).at("models").at(0)=="fast");
    Json q={{"op","send"},{"owner",owner},{"text","hello 💡"}};
    auto result=exec(q);
    CHECK(lastAuth=="alice:password-fixture");
    CHECK(received=="好 😃" && result.at("turns").size()==1);
    q["chat"]=result.at("chat"); q["owner"]=other;
    CHECK(exec(q).contains("error") && calls==2);
    q["owner"]=owner;
    a["auth"]="";
    a["owner"]=owner; a["key"]=""; a["model"]="new";
    CHECK(exec(a).at("accounts")[0]["ready"]==true);
    q["text"]="second"; CHECK(exec(q).at("turns").size()==2);
    for(auto text:{"broken","cancel"}) {
        q["text"]=text; CHECK(exec(q).contains("error"));stop=false;
    }
    CHECK(lastAuth=="alice:password-fixture");
    auto file=exec({{"op","export"}}).at("backup");
    CHECK(file.dump().find("KEY_")==Text::npos && file.dump().find("password-fixture")==Text::npos);
    auto malformed=run(db,"IMPORT\n{},\"op\":\"export\"",vault,{},stop,fake);
    CHECK(malformed.contains("error"));
    CHECK(file["accounts"][0]["chats"][0]["turns"].size()==2);
    auto invalid=file;
    invalid["accounts"][1]["proxy"]="http://key@host:80";
    CHECK(exec({{"op","import"},{"backup",invalid}}).contains("error"));
    CHECK(exec({{"op","view"}}).at("accounts").size()==2);
    auto restored=run(db,"IMPORT\n"+file.dump(),vault,{},stop,fake);
    CHECK(restored.at("accounts").size()==4 && restored["accounts"][2]["ready"]==false);
    CHECK(restored.at("chats").size()==1);
    CHECK(exec({{"op","send"},{"owner",restored["owner"]},{"text","hi"}}).contains("error"));
    a["proxy"]="http://other:8888";
    CHECK(!exec(a).contains("error"));
    CHECK(exec({{"op","models"},{"owner",owner}}).contains("models") && lastAuth.empty());
    auto signedOut=exec({{"op","logout"},{"owner",owner}});
    CHECK(signedOut.at("chats").size()==1 && signedOut.at("accounts")[0]["ready"]==false);
    CHECK(exec({{"op","deleteChat"},{"owner",owner},{"chat",q["chat"]}}).at("chats").empty());
    CHECK(exec({{"op","deleteAccount"},{"owner",other}}).at("accounts").size()==3);
    std::remove(db);
    std::cout<<"Account isolation, streaming, cancellation, persistence and backup checks passed\n";
}
