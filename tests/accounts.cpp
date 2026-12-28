#include "engine.hpp"
#include <cstdio>
#include <stdexcept>
using namespace native;
#define CHECK(x) do { if(!(x)) throw std::runtime_error("failed at line "+std::to_string(__LINE__)); } while(false)

int main(){
    const char* db="account_test.db";
    std::remove(db);
    std::atomic_bool stop{false};
    int seals=0,reads=0,calls=0;
    Vault vault=[&](bool seal,const Text& owner,const Text& data){
        if(seal){++seals;return owner+data;}
        ++reads;
        CHECK(data.rfind(owner,0)==0);
        return data.substr(owner.size());
    };
    Request last;
    Text models=R"({"data":[{"id":"fast"},{"id":"fast"},{"id":"grok-4.7"},{"id":"bad id"}]})";
    Transport transport=[&](const Request& req,const Sink& output,const std::atomic_bool&){
        ++calls;
        last=req;
        if(req.models){
            output(models.substr(0,5));output(models.substr(5));
        }else{
            output("data: {\"type\":\"response.output_text.delta\",\"delta\":\"answer\"}\n\n"
                   "data: {\"type\":\"response.completed\"}\n\n");
        }
    };
    auto exec=[&](Json data){return run(db,data.dump(),vault,[](const Text&){},stop,transport);};
    auto view=[&](){return exec({{"op","view"}});};
    const Text http="http://localhost:9999", socks="socks5h://localhost:9999";
    Json probe={{"op","probe"},{"key","KEY_TEMP"},{"proxy",""}};
    auto result=exec(probe);
    CHECK(result.at("models").size()==2 && result.at("route")=="直连" && result.at("elapsedMs")>=0);
    CHECK(last.models && last.body.empty() && !last.file && last.removeId.empty() && last.key=="KEY_TEMP");
    CHECK(result.dump().find("KEY_")==Text::npos && view().at("accounts").empty() && seals==0);
    probe["proxy"]=http;
    probe["auth"]="foo:private";
    CHECK(exec(probe).at("route")=="HTTP" && last.proxyAuth=="foo:private" && seals==0);
    Json a={{"op","save"},{"name","Work"},{"model","fast"},{"proxy",http},{"auth","foo:private"},{"key","KEY_A"}};
    Text first=exec(a).at("owner");
    Json b={{"op","save"},{"name","Home"},{"model","slow"},{"proxy",""},{"key","KEY_B"}};
    Text second=exec(b).at("owner");
    CHECK(view().at("owner")==second && seals==2);
    probe["owner"]=first;probe["key"]="";probe["auth"]="";
    result=exec(probe);
    CHECK(result.at("route")=="HTTP" && last.key=="KEY_A" && last.proxyAuth=="foo:private");
    CHECK(result.dump().find("private")==Text::npos && result.dump().find("KEY_A")==Text::npos);
    probe["clearAuth"]=true;
    CHECK(exec(probe).contains("models") && last.proxyAuth.empty());
    probe["clearAuth"]=false;probe["proxy"]=socks;
    CHECK(exec(probe).at("route")=="SOCKS5" && last.proxyAuth.empty() && last.key=="KEY_A");
    probe["key"]="KEY_TEMP";
    int prior=reads;
    CHECK(exec(probe).contains("models") && last.key=="KEY_TEMP" && last.proxyAuth.empty() && reads==prior);
    CHECK(exec({{"op","models"},{"owner",first}}).at("route")=="HTTP" && last.key=="KEY_A" && last.proxyAuth=="foo:private");
    CHECK(view().at("owner")==second && seals==2);
    int sent=calls;
    for(auto bad:{"http://","socks5h://server:0","http://u:p@server:80","ftp://server:80"}){
        probe["proxy"]=bad;
        CHECK(exec(probe).contains("error"));
    }
    probe["proxy"]="";probe["auth"]="foo:private";
    CHECK(exec(probe).contains("error"));
    probe["auth"]="";stop=true;
    CHECK(exec(probe).contains("error") && calls==sent);
    stop=false;
    models=R"({"data":[]})";
    CHECK(exec(probe).contains("error") && seals==2);
    CHECK(exec({{"op","activate"},{"owner",first}}).at("chat")=="");
    CHECK(view().at("owner")==first);
    CHECK(exec({{"op","activate"},{"owner","absent"}}).contains("error") && view().at("owner")==first);
    auto chat=exec({{"op","send"},{"owner",first},{"text","hi"}}).at("chat");
    CHECK(exec({{"op","draft"},{"owner",first},{"chat",chat},{"text","local"},{"fork",""},{"previous",""}}).at("saved")==true);
    b["owner"]=second;b["key"]="";b["proxy"]=socks;b["returnOwner"]=first;b["chat"]=chat;
    auto edited=exec(b);
    CHECK(edited.at("owner")==first && edited.at("chat")==chat && edited.at("draft").at("text")=="local");
    CHECK(edited.at("accounts")[1].at("route")=="SOCKS5" && view().at("owner")==first);
    b["name"]="Rolled back";b["returnOwner"]=second;
    CHECK(exec(b).contains("error") && view().at("accounts")[1].at("name")=="Home" && view().at("owner")==first);
    CHECK(exec({{"op","logout"},{"owner",second},{"returnOwner",first},{"chat",chat}}).at("chat")==chat);
    CHECK(exec({{"op","deleteAccount"},{"owner",second},{"returnOwner",first},{"chat",chat}}).at("draft").at("text")=="local");
    CHECK(exec({{"op","deleteAccount"},{"owner",first}}).at("accounts").empty() && view().at("owner")=="");
    std::remove(db);
}
