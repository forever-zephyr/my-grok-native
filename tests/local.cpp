#include "engine.hpp"
#include <cstdio>
#include <stdexcept>
using namespace native;
#define CHECK(x) do {if(!(x)) throw std::runtime_error("local model check failed at line "+std::to_string(__LINE__));} while(false)

int main(int argc,char** argv){
    bool live=argc==2 && Text(argv[1])=="--fixture";
    const char* db=live?"loopback.db":"local_model.db";
    std::remove(db);
    std::atomic_bool cancel{false};
    Text streamed,mode;
    int requests=0,credentials=0;
    Json payload;
    Transport transport=[&](const Request& r,const Sink& sink,const std::atomic_bool& stop){
        ++requests;
        CHECK(r.local && r.key.empty() && r.proxy.empty() && r.proxyAuth.empty() && !r.file);
        if(!r.models) payload=Json::parse(r.body);
        if(live){https(r,sink,stop);return;}
        if(r.models){sink(R"({"data":[{"id":"local"}]})");return;}
        Text s="data: {\"choices\":[{\"delta\":{\"role\":\"assistant\"},\"finish_reason\":null}]}\r\n\r\n"
               "data: {\"choices\":[{\"delta\":{\"content\":\"你好\"}}]}\n\n";
        if(mode!="missing") s+="data: {\"choices\":[{\"delta\":{},\"finish_reason\":\""+
                Text(mode=="limit"?"length":"stop")+"\"}]}\n\n";
        if(mode!="truncated") s+="data: [DONE]\n\n";
        for(char c:s) sink(Text(1,c));
        if(mode=="cancel") cancel=true;
    };
    auto exec=[&](const Json& j){
        return run(db,j.dump(),[&](bool,const Text&,const Text&){++credentials;return Text{};},
            [&](const Text& s){streamed+=s;},cancel,transport);
    };
    auto profile=exec({{"op","saveLocal"},{"name","CPU"},{"model","local"}});
    auto owner=profile.at("owner");
    CHECK(profile.at("accounts")[0].at("local")==true && profile.at("accounts")[0].at("ready")==true);
    CHECK(exec({{"op","models"},{"owner",owner}}).at("models")[0]=="local");
    CHECK(exec({{"op","context"},{"owner",owner},{"context",{{"rounds",1},{"prompt","brief"}}}}).contains("context"));
    Json send={{"op","send"},{"owner",owner},{"text","hello"}};
    auto reply=exec(send);
    auto chat=reply.at("chat");
    CHECK(streamed=="你好" && reply.at("turns")[0].at("a")==streamed);
    CHECK(payload.at("messages")[0].at("role")=="system" && payload.at("messages")[0].at("content")=="brief");
    CHECK(payload.at("messages")[1].at("content")=="hello" && !payload.contains("input") && payload.at("stream")==true);
    send["chat"]=chat;
    send["text"]="next";
    CHECK(exec(send).at("turns").size()==2);
    CHECK(payload.at("messages").size()==4 && payload.at("messages")[2].at("content")=="你好");
    CHECK(exec({{"op","usage"},{"owner",owner}}).at("summary").at("replies")==0);
    if(live){
        send["text"]="redirect";
        CHECK(exec(send).contains("error"));
    }else{
        for(auto scenario:{"missing","limit","truncated","cancel"}){
            mode=scenario;
            CHECK(exec(send).contains("error"));
            cancel=false;
        }
    }
    int before=requests;
    send["tools"]=Json::array({"web_search"});
    CHECK(exec(send).contains("error"));
    CHECK(exec({{"op","probe"},{"owner",owner},{"proxy",""},{"key","unused"}}).contains("error"));
    CHECK(exec({{"op","save"},{"owner",owner},{"name","wrong"},{"model","local"},{"key","unused"},{"proxy",""}}).contains("error"));
    CHECK(exec({{"op","view"},{"owner",owner},{"chat",chat}}).at("turns").size()==2);
    auto file=exec({{"op","export"}}).at("backup");
    CHECK(file.at("accounts")[0].at("local")==true);
    CHECK(exec({{"op","import"},{"backup",file}}).at("accounts")[1].at("local")==true);
    file["accounts"][0]["web"]=true;
    CHECK(exec({{"op","import"},{"backup",file}}).contains("error"));
    CHECK(requests==before && credentials==0);
    std::remove(db);
}
