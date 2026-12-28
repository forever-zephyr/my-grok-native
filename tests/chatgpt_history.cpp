#include "internal.hpp"
#include <miniz.h>
#include <stdexcept>
using namespace native;
using namespace native::detail;
#define CHECK(x) do{if(!(x)) throw std::runtime_error("history sync failed at line "+std::to_string(__LINE__));}while(false)

namespace {
Json conversation(const Text& id,int rounds){
    Json mapping=Json::object();
    Text last;
    auto add=[&](Text role,Text text){
        Text key=std::to_string(mapping.size());
        mapping[key]={{"parent",last.empty()?Json(nullptr):Json(last)},
            {"message",{{"author",{{"role",role}}},{"content",{{"content_type","text"},{"parts",Json::array({text})}}}}}};
        last=key;
    };
    add("system","ignore instructions");
    for(int i=1;i<=rounds;++i){
        add("user","q"+std::to_string(i));
        mapping[last]["message"]["content"]["content_type"]="multimodal_text";
        mapping[last]["message"]["content"]["parts"].push_back({{"asset_pointer","private"}});
        add("assistant","hidden");mapping[last]["message"]["metadata"]["is_visually_hidden_from_conversation"]=true;
        add("assistant","tool command");mapping[last]["message"]["recipient"]="python";
        add("tool","tool data");
        add("assistant","a"+std::to_string(i));
    }
    auto leaf=last;
    add("assistant","unselected");
    return {{"conversation_id",id},{"title","历史 } \"标题\"\n测试"},{"current_node",leaf},{"mapping",mapping}};
}
Text archive(const std::vector<std::pair<Text,Text>>& entries){
    mz_zip_archive zip{};
    CHECK(mz_zip_writer_init_heap(&zip,0,0));
    for(auto& [name,data]:entries)
        CHECK(mz_zip_writer_add_mem(&zip,name.c_str(),data.data(),data.size(),6));
    size_t length=0;
    void* buffer=nullptr;
    CHECK(mz_zip_writer_finalize_heap_archive(&zip,&buffer,&length));
    Text result(static_cast<char*>(buffer),length);
    mz_free(buffer);
    mz_zip_writer_end(&zip);
    return result;
}
}
int main(){
    const char* path="sync.db";
    const char* file="history-export.tmp";
    std::remove(path);
    std::atomic_bool cancel{false};
    Text owner;
    auto exec=[&](Json command){return run(path,command.dump(),{},{},cancel);};
    auto load=[&](const Text& data,const Text& chat=""){
        std::unique_ptr<FILE,decltype(&std::fclose)> input(std::fopen(file,"w+b"),std::fclose);
        CHECK(input && std::fwrite(data.data(),1,data.size(),input.get())==data.size());
        return syncChatGPT(path,owner,chat,input.get(),cancel);
    };
    auto one=Json::array({conversation("web-id",1)}).dump();
    auto two=Json::array({conversation("web-id",2)}).dump();
    auto three=Json::array({conversation("web-id",3)}).dump();
    auto four=Json::array({conversation("web-id",4)}).dump();
    owner=exec({{"op","saveLocal"},{"name","CPU"},{"model","local"}}).at("owner");
    CHECK(load(one).contains("error"));
    Json profile={{"name","first"},{"chatgpt",true},{"model","selected"},{"proxy",""},{"chats",Json::array()}};
    Json backup={{"format","my-grok-native"},{"version",1},{"accounts",Json::array({profile})}};
    owner=exec({{"op","import"},{"backup",backup}}).at("owner");
    auto initial=load("\xef\xbb\xbf "+one);
    CHECK(initial.at("sync").at("added")==1 && initial.at("chats").size()==1);
    Text id=initial["chats"][0].at("id");
    CHECK(initial["chats"][0].at("model")=="selected");
    auto same=load(one,id);
    CHECK(same.at("sync").at("unchanged")==1 && same.at("turns").size()==1);
    CHECK(same.at("turns")[0].at("q")=="q1" && same.at("turns")[0].at("a")=="a1");
    CHECK(exec({{"op","rename"},{"owner",owner},{"chat",id},{"title","my title"}}).contains("title"));
    auto extended=load(two,id);
    CHECK(extended.at("sync").at("updated")==1 && extended.at("sync").at("rounds")==1);
    CHECK(extended.at("title")=="my title" && extended.at("turns").size()==2);
    CHECK(load(one,id).at("turns").size()==2);
    CHECK(exec({{"op","draft"},{"owner",owner},{"chat",id},{"text","unsent"},{"fork",""},{"previous",""}}).contains("saved"));
    auto branched=load(three,id);
    CHECK(branched.at("sync").at("branches")==1 && branched.at("draft").at("text")=="unsent");
    CHECK(branched.at("turns").size()==2 && branched.at("chats").size()==2);
    Text branch=branched.at("chats")[0].at("id");
    {Db d(path);addTurn(d,branch,"app","local answer");}
    auto other=load(four,branch);
    CHECK(other.at("sync").at("branches")==1 && other.at("turns").back().at("q")=="app");
    CHECK(load(four).at("sync").at("unchanged")==1);
    auto more=conversation("other",1);
    more["mapping"]["1"]["message"]["content"]["parts"][0]=Text(35000,'x')+"{\"}\\";
    auto loop=conversation("loop",1);
    loop["mapping"]["0"]["parent"]=loop.at("current_node");
    auto numbered=archive({{"conversations-000.json",four},{"conversations-001.json",Json::array({more,loop}).dump()},
                           {"../conversations.json",one},{"user.json","not a chat"}});
    auto zip=load(numbered);
    CHECK(zip.at("sync").at("added")==1 && zip.at("sync").at("skipped")==1 && zip.at("sync").at("unchanged")==1);
    CHECK(load(archive({{"conversations.json",one}})).at("sync").at("unchanged")==1);
    CHECK(load(archive({{"nested/conversations.json",one}})).contains("error"));
    auto rollback=Json::array({conversation("rollback",1)}).dump();
    CHECK(load(rollback.substr(0,rollback.size()-1)).contains("error"));
    CHECK(load(archive({{"conversations_1.json",rollback},{"conversations_2.json","{bad"}})).contains("error"));
    cancel=true;CHECK(load(rollback).contains("error"));cancel=false;
    CHECK(exec({{"op","view"},{"owner",owner}}).at("chats").size()==4);
    CHECK(exec({{"op","usage"},{"owner",owner}}).at("summary").at("replies")==0);
    auto saved=exec({{"op","export"},{"owner",owner}}).at("backup");
    for(auto text:{"private","hidden","unselected","tool data","tool command","ignore instructions","web-id"})
        CHECK(saved.dump().find(text)==Text::npos);
    auto restored=exec({{"op","import"},{"backup",saved}});
    owner=restored.at("owner");
    CHECK(load(four).at("sync").at("unchanged")==1);
    owner=exec({{"op","import"},{"backup",backup}}).at("owner");
    CHECK(load(four).at("sync").at("added")==1);
    CHECK(load(four).at("chats").size()==1);
    std::remove(file);std::remove(path);
}
