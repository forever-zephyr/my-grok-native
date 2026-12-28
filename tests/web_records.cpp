#include "internal.hpp"
#include <cstdio>
#include <stdexcept>
using namespace native;
#define CHECK(x) do { if(!(x)) throw std::runtime_error("failed at line "+std::to_string(__LINE__)); } while(false)

int main(){
    const char* db="web_records.db";
    std::remove(db);
    std::atomic_bool stop{false};
    int network=0,credentials=0;
    auto exec=[&](Json cmd){
        return run(db,cmd.dump(),[&](bool,const Text&,const Text&){++credentials;return Text{};},{},stop,
                   [&](const Request&,const Sink&,const std::atomic_bool&){++network;});
    };
    auto initial=exec({{"op","saveWeb"},{"name","官网记录"}});
    Text owner=initial.at("owner");
    auto profile=initial.at("accounts")[0];
    CHECK(profile.at("web")==true && profile.at("ready")==false && profile.at("proxy")=="");
    CHECK(exec({{"op","view"}}).at("owner")==owner);
    for(auto op:{"send","probe","models","save","switchModel"}){
        CHECK(exec({{"op",op},{"owner",owner},{"text","question"},{"key","dummy"},
                    {"model","fast"},{"name","API"},{"proxy",""}}).contains("error"));
    }
    Json draft={{"op","draft"},{"owner",owner},{"text","第一问"},{"fork",""},{"previous",""}};
    CHECK(exec(draft).at("saved")==true);
    // Simulate the 0.20.0 schema. Reopening must migrate the table and retain the question.
    {
        detail::Db legacy(db);
        legacy.exec("ALTER TABLE drafts DROP COLUMN reply");
    }
    CHECK(exec({{"op","view"}}).at("draft").at("text")=="第一问");
    draft["reply"]="**本地回复**";
    CHECK(exec(draft).at("saved")==true);
    CHECK(exec({{"op","view"}}).at("draft").at("reply")=="**本地回复**");
    CHECK(exec({{"op","export"}}).dump().find("本地回复")==Text::npos);
    Json record={{"op","record"},{"owner",owner},{"text","第一问"},{"answer","  "}};
    CHECK(exec(record).contains("error"));
    CHECK(exec({{"op","view"}}).at("draft").at("text")=="第一问");
    record["answer"]="**本地回复**";
    auto first=exec(record);
    Text chat=first.at("chat");
    CHECK(first.at("turns").size()==1 && first.at("draft").empty() && first.at("title")=="第一问");
    CHECK(exec({{"op","view"}}).at("draft").empty());
    record["chat"]=chat;record["text"]="第二问";record["answer"]="second";
    CHECK(exec(record).at("turns").size()==2);
    CHECK(exec({{"op","view"},{"owner",owner},{"search","SECOND"}}).at("chats").size()==1);
    CHECK(exec({{"op","usage"},{"owner",owner}}).at("summary").at("replies")==0);
    auto md=exec({{"op","transcript"},{"owner",owner},{"chat",chat}}).at("markdown").get<Text>();
    CHECK(md.find("手动记录")!=Text::npos && md.find("second")!=Text::npos);
    Text url="https://grok.com/c/11111111-aaaa-4444-bbbb-111111111111";
    Json link={{"op","linkWeb"},{"owner",owner},{"chat",chat},{"link",url}};
    CHECK(exec(link).at("webLink")==url);
    for(auto bad:{url+"?x=y",url+"#fragment",url+"/more",Text("https://example.org/c/test"),Text("file:///tmp")}){
        link["link"]=bad;
        CHECK(exec(link).contains("error"));
    }
    CHECK(exec({{"op","view"},{"owner",owner},{"chat",chat}}).at("webLink")==url);
    Json pending={{"op","draft"},{"owner",owner},{"chat",chat},{"text",""},{"fork",""},{"previous",""},{"reply","private pending"}};
    CHECK(exec(pending).at("saved")==true);
    auto waiting=exec({{"op","view"},{"owner",owner},{"chat",chat}});
    CHECK(waiting.at("draft").at("reply")=="private pending" && waiting.at("chats")[0].at("hasDraft")==true);
    CHECK(exec({{"op","view"},{"owner",owner}}).at("draft").empty());
    CHECK(exec({{"op","globalSearch"},{"query","private pending"}}).at("items").empty());
    auto quoted=exec({{"op","quote"},{"owner",owner},{"chat",chat},{"side","a"},{"text",""},
                      {"turn",waiting.at("turns")[0].at("id")}});
    CHECK(quoted.at("draft").at("reply")=="private pending");
    auto file=exec({{"op","export"},{"owner",owner},{"chat",chat}}).at("backup");
    CHECK(file.dump().find("private pending")==Text::npos);
    CHECK(file.at("accounts")[0].at("web")==true && file.dump().find(url)==Text::npos);
    link["link"]="";
    CHECK(exec(link).at("webLink")=="");
    auto restored=exec({{"op","import"},{"backup",file}});
    auto other=restored.at("owner");
    CHECK(other!=owner && restored.at("accounts")[1].at("web")==true);
    link["owner"]=other;link["link"]=url;
    CHECK(exec(link).contains("error"));
    record["owner"]=other;
    CHECK(exec(record).contains("error"));
    record["chat"]=restored.at("chats")[0].at("id");
    CHECK(exec(record).at("turns").size()==3);
    CHECK(exec({{"op","view"},{"owner",owner},{"chat",chat}}).at("turns").size()==2);
    file["accounts"][0]["proxy"]="http://localhost:8080";
    CHECK(exec({{"op","import"},{"backup",file}}).contains("error"));
    CHECK(exec({{"op","view"}}).at("accounts").size()==2);
    auto api=exec({{"op","save"},{"name","API"},{"model","fast"},{"key",""},{"proxy",""}}).at("owner");
    pending["chat"]="";pending["owner"]=api;
    CHECK(exec(pending).contains("error"));
    pending["owner"]=owner;pending["chat"]=chat;pending["text"]="pending question";
    CHECK(exec(pending).at("saved")==true);
    auto stale=exec({{"op","record"},{"owner",owner},{"chat",chat},{"text","pending question"},{"answer","older reply"}});
    CHECK(stale.at("draft").at("reply")=="private pending");
    pending["reply"]=Text(1024*1024+1,'x');
    CHECK(exec(pending).contains("error"));
    pending["text"]="";pending["reply"]="";
    CHECK(exec(pending).at("saved")==true);
    CHECK(exec({{"op","view"},{"owner",owner},{"chat",chat}}).at("draft").empty());
    CHECK(exec({{"op","saveWeb"},{"owner",api},{"name","wrong"}}).contains("error"));
    CHECK(exec({{"op","record"},{"owner",api},{"text","q"},{"answer","a"}}).contains("error"));
    CHECK(exec({{"op","deleteAccount"},{"owner",other},{"returnOwner",owner},{"chat",chat}}).at("chat")==chat);
    CHECK(network==0 && credentials==0);
    std::remove(db);
}
