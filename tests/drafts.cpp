#include "engine.hpp"
#include <cstdio>
#include <iostream>
#include <stdexcept>

using namespace native;
#define CHECK(x) do { if(!(x)) throw std::runtime_error("draft check failed at line "+std::to_string(__LINE__)); } while(false)

int main(){
    const char* db="drafts.db";
    std::remove(db);
    std::atomic_bool stop{false};
    int requests=0;
    bool fail=false;
    Vault vault=[](bool,const Text&,const Text& bytes){return bytes;};
    Transport fake=[&](const Request& req,const Sink& sink,const std::atomic_bool&){
        ++requests;
        CHECK(req.body.find("private-draft")==Text::npos);
        if(fail) throw Error{"offline",true};
        sink("data: {\"type\":\"response.output_text.delta\",\"delta\":\"reply\"}\n\n"
             "data: {\"type\":\"response.completed\"}\n\n");
    };
    auto exec=[&](Json cmd){return run(db,cmd.dump(),vault,[](const Text&){},stop,fake);};
    auto view=[&](Text owner,Text chat=""){return exec({{"op","view"},{"owner",owner},{"chat",chat}});};
    auto draft=[&](Text owner,Text chat,Text text,Text fork="",Text previous=""){
        return exec({{"op","draft"},{"owner",owner},{"chat",chat},{"text",text},{"fork",fork},{"previous",previous}});
    };
    Json profile={{"op","save"},{"name","one"},{"model","fast"},{"key","test"},{"proxy",""}};
    Text one=exec(profile).at("owner");
    profile["name"]="two";
    Text two=exec(profile).at("owner");
    auto starters=view(one).at("starters");
    CHECK(starters.size()==3 && !starters[1].at("prompt").get<Text>().empty());
    const auto defaults=view(one).at("preferences");
    auto prefs=defaults;
    prefs["theme"]="dark";
    prefs["size"]=115;
    prefs["loose"]=true;
    prefs["starters"][1]={{"title"," 翻译 "},{"prompt","Translate:\r\n"}};
    Json edit={{"op","preferences"},{"owner",one},{"preferences",prefs}};
    auto changed=exec(edit).at("preferences");
    CHECK(changed.at("starters")[1].at("prompt")=="Translate:\n");
    CHECK(view(one).at("starters")[1].at("title")=="翻译" && view(two).at("preferences")==defaults);
    auto copy=exec({{"op","export"},{"owner",one}}).at("backup");
    CHECK(exec({{"op","import"},{"backup",copy}}).at("preferences")==changed);
    for(const auto& bad:Json::array({-1,0,99,101,300,100.0,"100"})){
        edit["preferences"]["size"]=bad;
        CHECK(exec(edit).contains("error") && view(one).at("preferences")==changed);
    }
    edit["preferences"]=prefs;
    edit["preferences"]["starters"][2]["title"]="翻译";
    CHECK(exec(edit).contains("error"));
    copy["accounts"][0]["preferences"]["starters"][2]["prompt"]=Text(4097,'x');
    CHECK(exec({{"op","import"},{"backup",copy}}).contains("error"));
    CHECK(view(one).at("accounts").size()==3);
    edit["reset"]=true;
    CHECK(exec(edit).at("preferences")==defaults);
    CHECK(draft(one,"","草稿\n😃").at("saved")==true);
    CHECK(view(one).at("draft").at("text")=="草稿\n😃");
    CHECK(view(two).at("draft").empty() && requests==0);
    CHECK(view(one).at("accounts")[0].at("hasDraft")==true);
    CHECK(draft(one,"","first").at("saved")==true);
    Json send={{"op","send"},{"owner",one},{"text","first"}};
    fail=true;
    CHECK(exec(send).at("retryable")==true && requests==1);
    CHECK(view(one).at("chats").empty());
    CHECK(view(one).at("draft").at("text")=="first");
    fail=false;
    auto result=exec(send);
    Text chat=result.at("chat"),turn=result.at("turns")[0].at("id");
    CHECK(view(one).at("draft").empty() && result.at("draft").empty());
    CHECK(result.at("starters").empty());
    CHECK(draft(one,"","private-draft start").at("saved")==true);
    CHECK(draft(one,chat,"private-draft original").at("saved")==true);
    CHECK(draft(two,chat,"wrong account").contains("error"));
    CHECK(draft(one,chat,"bad","999999").contains("error"));
    CHECK(draft(one,chat,Text(262145,'x')).contains("error"));
    CHECK(view(one).at("chats")[0].at("hasDraft")==true);
    CHECK(view(one,chat).at("draft").at("text")=="private-draft original");
    CHECK(exec({{"op","export"}}).dump().find("private-draft")==Text::npos);
    CHECK(exec({{"op","transcript"},{"owner",one},{"chat",chat}}).dump().find("private-draft")==Text::npos);
    CHECK(exec({{"op","view"},{"owner",one},{"search","private-draft"}}).at("chats").empty());
    CHECK(draft(one,chat,"edited",turn,"private-draft original").at("saved")==true);
    auto editing=view(one,chat).at("draft");
    CHECK(editing.at("fork")==turn && editing.at("previous")=="private-draft original");
    send["chat"]=chat;
    send["fork"]=turn;
    send["text"]="edited";
    auto branch=exec(send);
    CHECK(branch.at("chat")!=chat && branch.at("draft").empty());
    CHECK(view(one,chat).at("draft").at("text")=="private-draft original");
    CHECK(view(one,chat).at("draft").at("fork")=="");
    CHECK(view(one).at("draft").at("text")=="private-draft start");
    CHECK(draft(one,branch.at("chat"),"bad",turn).contains("error"));
    send.erase("fork");
    send["text"]="from another window";
    CHECK(exec(send).at("draft").at("text")=="private-draft original");
    CHECK(draft(one,chat,"").at("saved")==true);
    CHECK(view(one,chat).at("draft").empty());
    CHECK(draft(one,chat,"pending").at("saved")==true);
    send["text"]="pending";
    CHECK(exec(send).at("draft").empty());
    CHECK(draft(one,chat,"delete me").at("saved")==true);
    CHECK(!exec({{"op","deleteChat"},{"owner",one},{"chat",chat}}).contains("error"));
    CHECK(draft(one,chat,"late save").contains("error"));
    CHECK(!exec({{"op","deleteAccount"},{"owner",one}}).contains("error"));
    CHECK(draft(one,"","late save").contains("error"));
    CHECK(view(two).at("draft").empty());
    std::remove(db);
    std::cout<<"Local drafts, forks, isolation and cleanup passed\n";
}
