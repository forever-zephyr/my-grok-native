#include "engine.hpp"
#include <cstdio>
#include <stdexcept>
using namespace native;
#define CHECK(x) do { if(!(x)) throw std::runtime_error("directory failure at line "+std::to_string(__LINE__)); } while(false)

int main(){
    const char* db="directory.db";
    std::remove(db);
    std::atomic_bool stop{false};
    Text fail;
    int vaultCalls=0;
    Vault vault=[&](bool seal,const Text& id,const Text& bytes)->Text{
        ++vaultCalls;
        if(seal && id==fail) throw Error{"vault unavailable"};
        if(seal) return id+bytes;
        CHECK(bytes.find(id)==0);
        return bytes.substr(id.size());
    };
    Request last;
    auto call=[&](Json j){
        return run(db,j.dump(),vault,{},stop,[&](const Request& r,const Sink& sink,const std::atomic_bool&){
            last=r;sink(R"({"data":[{"id":"test"}]})");
        });
    };
    auto view=[&](){return call({{"op","view"}});};
    Text a=call({{"op","saveWeb"},{"name","A"}}).at("owner");
    Text chat=call({{"op","record"},{"owner",a},{"text","旧问题"},{"answer","中文 Needle"}}).at("chat");
    auto newer=call({{"op","record"},{"owner",a},{"chat",chat},{"text","问题"},{"answer","前缀 NEEDLE 新回答"}});
    auto turn=newer.at("turns").back().at("id");
    CHECK(!call({{"op","rename"},{"owner",a},{"chat",chat},{"title","标题唯一"}}).contains("error"));
    CHECK(call({{"op","draft"},{"owner",a},{"chat",chat},{"text","draft-only"},{"fork",""},{"previous",""}}).at("saved")==true);
    Text b=call({{"op","saveWeb"},{"name","B"}}).at("owner");
    for(int i=0;i<31;++i)
        CHECK(call({{"op","record"},{"owner",b},{"text","needle "+std::to_string(i)},{"answer","ok"}}).contains("chat"));
    auto label=call({{"op","labels"},{"id",a},{"group"," Team "},{"tags","中文"},{"note","my-note"},{"pinned",true}});
    CHECK(label.at("owner")==b && label.at("accounts")[0].at("pinned")==true && label.at("accounts")[0].at("group")=="Team");
    CHECK(call({{"op","labels"},{"id",a},{"note","bad\nline"}}).contains("error"));
    CHECK(call({{"op","export"},{"config",true}}).dump().find("my-note")==Text::npos);
    Json search={{"op","globalSearch"},{"query","needle"}};
    stop=true;
    CHECK(call(search).at("error")=="已停止搜索" && view().at("owner")==b);
    stop=false;
    auto page=call(search);
    CHECK(page.at("more")==true && page.at("items").size()==30 && page.at("items")[0].at("name")=="B");
    search["page"]=1;page=call(search);
    CHECK(page.at("more")==false && page.at("items").size()==2);
    Json item=page.at("items").back();
    CHECK(item.at("owner")==a && item.at("turn")==turn && item.at("side")=="a");
    CHECK(item.at("preview").get<Text>().find("前缀")!=Text::npos && view().at("owner")==b);
    item["op"]="openResult";item["owner"]=b;
    CHECK(call(item).contains("error") && view().at("owner")==b);
    item["owner"]=a;
    auto opened=call(item);
    CHECK(opened.at("owner")==a && opened.at("target").at("id")==turn && opened.at("draft").at("text")=="draft-only");
    CHECK(view().at("owner")==a && opened.at("accounts")[0].at("recent")>opened.at("accounts")[1].at("recent"));
    item=call({{"op","globalSearch"},{"query","标题唯一"}}).at("items")[0];
    CHECK(item.at("side")=="title");item["op"]="openResult";
    CHECK(call(item).at("chat")==chat);
    CHECK(call({{"op","globalSearch"},{"query","draft-only"}}).at("items").empty());
    CHECK(call({{"op","globalSearch"},{"query","  "}}).contains("error"));

    Text csv="\xef\xbb\xbfname,type,group,note\r\nA,web,X,ignored\r\nC,api,Y,\"note,1\"\r\nC,api,Y,dup\r\nD,local,Y,test";
    Json preview={{"op","previewAccounts"},{"text",csv}};
    auto report=call(preview);
    CHECK(report.at("added")==2 && report.at("skipped")==2 && view().at("accounts").size()==2);
    CHECK(report.at("items")[1].at("note")=="note,1");
    CHECK(report.at("items")[0].at("reason")=="本机已有" && report.at("items")[2].at("reason")=="清单内重名");
    CHECK(report.at("items")[1].at("location")=="CSV 第 3 行");
    Json apply={{"op","addAccounts"},{"text",csv},{"preview",report.at("items")}};
    apply["preview"][1]["name"]="changed";
    CHECK(call(apply).contains("error") && view().at("accounts").size()==2);
    apply["preview"]=report.at("items");
    auto imported=call(apply);
    CHECK(imported.at("accounts")[2].at("note")=="note,1" && imported.at("accounts")[3].at("local")==true);
    CHECK(call(apply).contains("error") && view().at("accounts").size()==4);
    preview["text"]=R"([{"name":"新建","type":"api","proxy":"http://localhost:80"}])";
    CHECK(call(preview).at("added")==1);
    preview["text"]="name,type\n\nok,web\nbad,unknown";
    CHECK(call(preview).at("error").get<Text>().find("CSV 第 4 行")!=Text::npos);
    preview["text"]=R"([{"name":"ok"},{"name":"A","name":"B"}])";
    CHECK(call(preview).at("error").get<Text>().find("JSON 第 2 项")!=Text::npos);
    preview["text"]=R"([{"name":"ok"},{"note":"do not echo"}])";
    auto err=call(preview);
    CHECK(err.at("error").get<Text>().find("JSON 第 2 项")!=Text::npos && err.dump().find("do not echo")==Text::npos);
    for(auto bad:{"name,key\nA,secret","name,type\nx,unknown","name,note\nx,\"unclosed",R"([{"name":"x","key":"invalid"}])"}){
        preview["text"]=bad;CHECK(call(preview).contains("error"));
    }
    auto api=[&](Text name){
        return call({{"op","save"},{"name",name},{"key","key-"+name},{"model","test"},
                     {"proxy","http://localhost:80"},{"auth","user:pass"}}).at("owner").get<Text>();
    };
    auto first=api("first"),second=api("second");
    auto check=[&](Text id,Text name,Text proxy,Text auth){
        auto result=call({{"op","models"},{"owner",id}});
        CHECK(result.contains("models") && last.key=="key-"+name && last.proxy==proxy && last.proxyAuth==auth);
    };
    Json batch={{"op","batchProxy"},{"ids",{first,second}},{"proxy","socks5h://localhost:8080"},{"confirmed",true}};
    int prior=vaultCalls;
    auto dry=batch;
    dry["op"]="previewProxy";
    auto routes=call(dry);
    CHECK(routes.at("changed")==2 && routes.at("unchanged")==0 && vaultCalls==prior);
    CHECK(routes.dump().find("key-")==Text::npos && routes.dump().find("user:pass")==Text::npos);
    batch["preview"]=routes;
    batch["preview"]["items"][0]["from"]="stale";
    CHECK(call(batch).contains("error") && vaultCalls==prior);
    batch["preview"]=routes;
    fail=second;
    CHECK(call(batch).contains("error") && vaultCalls>prior);fail="";batch.erase("preview");
    check(first,"first","http://localhost:80","user:pass");
    batch["ids"]={first,b};CHECK(call(batch).contains("error"));
    batch["ids"]={first,first};CHECK(call(batch).contains("error"));
    batch["ids"]={first,second};batch["confirmed"]=false;CHECK(call(batch).contains("error"));
    batch["confirmed"]=true;batch["proxy"]="http://localhost:80";CHECK(!call(batch).contains("error"));
    check(first,"first","http://localhost:80","user:pass");
    batch["proxy"]="socks5h://localhost:8080";
    auto changed=call(batch);
    CHECK(changed.at("owner")==second && changed.dump().find("key-first")==Text::npos);
    check(first,"first","socks5h://localhost:8080","");check(second,"second","socks5h://localhost:8080","");
    dry["ids"]={first,imported.at("accounts")[2].at("id")};
    auto mixed=call(dry);
    CHECK(mixed.at("changed")==1 && mixed.at("unchanged")==1);
    batch["proxy"]="";CHECK(!call(batch).contains("error"));
    check(second,"second","","");
    std::remove(db);
}
