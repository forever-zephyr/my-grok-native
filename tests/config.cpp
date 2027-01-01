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
    auto first=exec(b,load);
    CHECK(first.at("accounts").size()==2 && first.at("importKind")=="config");
    CHECK(first.at("importedAccounts").size()==2 && first.at("setupCount")==1);
    auto again=exec(b,load);
    CHECK(again.at("accounts").size()==2 && again.at("setupCount")==1);
    CHECK(again.at("importedAccounts")==first.at("importedAccounts"));
    CHECK(exec(b,config).at("backup")==file);
    Json view={{"op","view"},{"owner",id}};
    CHECK(exec(b,view).at("context").at("review")==true && !exec(b,view).at("follow").get<bool>());
    auto local=exec(a,load);
    CHECK(local.at("accounts").size()==2 && local.at("setupCount")==0);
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
    auto full=exec(a,{{"op","export"}}).at("backup");
    auto appended=exec(b,{{"op","import"},{"backup",full}});
    CHECK(appended.at("accounts").size()==4 && appended.at("importKind")=="backup");
    CHECK(appended.at("setupCount")==1 && appended.at("importedAccounts").size()==2);
    for(size_t i=0;i<2;++i) {
        const auto& account=appended.at("accounts").at(i+2);
        CHECK(appended.at("importedAccounts").at(i)==account.at("id"));
        CHECK(account.at("id")!=id && account.at("id")!=api);
        // The destination's existing accounts were merged in random ID order.
        CHECK(account.at("name")==full.at("accounts").at(i).at("name").get<Text>()+" (2)");
    }
    auto subset=exec(b,{{"op","import"},{"backup",exec(a,{{"op","export"},{"config",true},{"owner",id}}).at("backup")}});
    CHECK(subset.at("setupCount")==0 && subset.at("importedAccounts")==Json::array({id}));
    full["accounts"][1]["model"]="bad model";
    auto rejected=exec(b,{{"op","import"},{"backup",full}});
    CHECK(rejected.contains("error") && !rejected.contains("importedAccounts"));
    CHECK(exec(b,{{"op","view"}}).at("accounts").size()==4);
    for(auto url:{"http://localhost/config","https://user@example.org/file","https://server/root/","https://server/file?token=bad"}){
        CHECK(exec(a,{{"op","dav"},{"action","check"},{"url",url},{"user",""},{"auth",""},{"password","test-password"}}).contains("error"));
    }
    std::remove(a);std::remove(b);
}
