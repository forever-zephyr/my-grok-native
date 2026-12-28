#include "engine.hpp"
#include <stdexcept>
#include <cstdio>

using namespace native;
#define CHECK(x) do {if(!(x)) throw std::runtime_error("config failure at "+std::to_string(__LINE__));} while(false)
int main(){
    const char *a="configA.db", *b="configB.db";
    std::remove(a);std::remove(b);
    std::atomic_bool stop{false};
    auto exec=[&](const char* path,Json cmd){
        return run(path,cmd.dump(),[](bool,const Text&,const Text& value){return value;},{},stop);
    };
    auto id=exec(a,{{"op","saveWeb"},{"name","Personal"}}).at("owner");
    auto thread=exec(a,{{"op","record"},{"owner",id},{"text","private-question"},{"answer","private-answer"}}).at("chat");
    exec(a,{{"op","context"},{"owner",id},{"follow",false},{"context",{{"prompt","Review me"},{"rounds",4}}}});
    auto api=exec(a,{{"op","save"},{"name","API"},{"key","private-key"},{"model","grok"},{"proxy","http://localhost:80"},{"auth","user:private-auth"}}).at("owner");
    exec(a,{{"op","favorite"},{"owner",api},{"model","fast"},{"enabled",true}});
    Json config={{"op","export"},{"config",true}};
    auto file=exec(a,config).at("backup");
    CHECK(file.dump().find("private-")==Text::npos && file.dump().find("chats")==Text::npos);
    Json load={{"op","import"},{"backup",file}};
    CHECK(exec(b,load).at("accounts").size()==2);
    CHECK(exec(b,load).at("accounts").size()==2);
    CHECK(exec(b,config).at("backup")==file);
    Json view={{"op","view"},{"owner",id}};
    CHECK(exec(b,view).at("context").at("review")==true && !exec(b,view).at("follow").get<bool>());
    CHECK(exec(a,load).at("accounts").size()==2);
    CHECK(exec(a,view).at("context").at("review")==false);
    view["chat"]=thread;
    CHECK(exec(a,view).at("turns").size()==1);
    auto& rows=load["backup"]["accounts"];
    rows[id.get<Text>()]["name"]="changed";
    rows[api.get<Text>()]["proxy"]="http://elsewhere:8080";
    CHECK(exec(a,load).contains("error"));
    CHECK(exec(a,config).at("backup")==file);
    rows[api.get<Text>()]["proxy"]="http://localhost:80";
    CHECK(exec(a,load).contains("summary"));
    CHECK(exec(a,config).at("backup")!=file);
    CHECK(exec(a,{{"op","dav"},{"action","undo"}}).contains("summary"));
    CHECK(exec(a,config).at("backup")==file);
    rows[api.get<Text>()]["secret"]="not-allowed";
    CHECK(exec(a,load).contains("error"));
    CHECK(exec(a,config).at("backup")==file);
    for(auto url:{"http://localhost/config","https://user@example.org/file","https://server/root/","https://server/file?token=bad"}){
        CHECK(exec(a,{{"op","dav"},{"action","check"},{"url",url},{"user",""},{"auth",""},{"password","test-password"}}).contains("error"));
    }
    std::remove(a);std::remove(b);
}
