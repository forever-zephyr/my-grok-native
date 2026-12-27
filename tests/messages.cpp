#include "engine.hpp"
#include <cstdio>
#include <iostream>
#include <stdexcept>

using namespace native;
#define CHECK(x) do {if(!(x)) throw std::runtime_error("message check failed at line "+std::to_string(__LINE__));} while(false)

int main(){
    const char* path="messages.db";
    std::remove(path);
    std::atomic_bool stop{false};
    auto exec=[&](const Json& cmd){return run(path,cmd.dump(),{},{},stop);};
    Json blocks;
    richText("inline `int x`\n\n```cpp\n  int a = 1;\n\n  // 你好\n```\n~~~py\nprint('ok')\n~~~",&blocks);
    CHECK(blocks.size()==2 && blocks[0]["lang"]=="cpp" && blocks[1]["lang"]=="py");
    CHECK(blocks[0]["text"]=="  int a = 1;\n\n  // 你好\n" && blocks[1]["text"]=="print('ok')\n");
    richText("no blocks `x`",&blocks);
    CHECK(blocks.empty());
    Json turns=Json::array();
    turns.push_back({{"q","早期 Needle 问题"},{"a","早期回答"}});
    for(int i=0;i<55;++i) turns.push_back({{"q",std::to_string(i)},{"a","plain"}});
    turns.push_back({{"q","last"},{"a","回复 😃 NEEDLE\r\n第二行\n~~~c\nint n;\n~~~"}});
    Json chat={{"title","thread"},{"model","fast"},{"turns",turns}};
    Json account={{"model","fast"},{"name","profile"},{"proxy",""},{"chats",Json::array({chat})}};
    Json file={{"format","my-grok-native"},{"version",1},{"accounts",Json::array({account,account})}};
    auto initial=exec({{"op","import"},{"backup",file}});
    Text owner=initial.at("owner"),other=initial.at("accounts")[1].at("id"),thread=initial.at("chats")[0].at("id");
    Json find={{"op","find"},{"owner",owner},{"chat",thread},{"query","needle"}};
    auto latest=exec(find);
    CHECK(latest.at("turns").size()==50 && latest.at("match").at("side")=="a");
    const auto& preview=latest.at("match").at("preview");
    CHECK(preview.at("prefix")=="回复 😃 " && preview.at("hit")=="NEEDLE");
    CHECK(preview.at("suffix").get<Text>().find("第二行")!=Text::npos);
    CHECK(latest.at("match").at("older")==true && latest.at("match").at("newer")==false);
    CHECK(latest.at("turns").back().at("blocks")[0].at("text")=="int n;\n");
    Text last=latest.at("match").at("id");
    find["turn"]=last;
    find["direction"]="older";
    auto early=exec(find);
    CHECK(early.at("turns").size()==1 && early.at("match").at("side")=="q");
    CHECK(early.at("match").at("older")==false && early.at("match").at("newer")==true);
    Text first=early.at("match").at("id");
    find["turn"]=first;
    CHECK(exec(find).contains("error"));
    find["direction"]="newer";
    CHECK(exec(find).at("match").at("id")==last);
    find["owner"]=other;
    CHECK(exec(find).contains("error"));
    Json view={{"op","view"},{"owner",owner},{"chat",thread}};
    auto draft=view;
    draft.update(Json{{"op","draft"},{"text","my text"},{"fork",first},{"previous","unsent"}});
    CHECK(exec(draft).at("saved")==true);
    auto quote=draft;
    quote.update(Json{{"op","quote"},{"side","a"},{"turn",last},{"owner",other}});
    CHECK(exec(quote).contains("error"));
    quote["owner"]=owner;
    auto quoted=exec(quote).at("draft");
    CHECK(quoted.at("text").get<Text>().find("my text\n\n> Grok：\n> 回复 😃 NEEDLE\n> 第二行\n")==0);
    CHECK(quoted.at("fork")==first && quoted.at("previous")=="unsent");
    CHECK(exec(quote).contains("error"));
    auto remove=view;
    remove.update(Json{{"op","deleteTurn"},{"turn",first}});
    CHECK(exec(remove).contains("error"));
    draft.update(Json{{"text","unsent"},{"fork",""},{"previous",""}});
    CHECK(exec(draft).at("saved")==true);
    draft["text"]=Text(65530,'x');
    CHECK(exec(draft).at("saved")==true);
    quote.update(Json{{"text",draft.at("text")},{"fork",""},{"side","q"}});
    CHECK(exec(quote).contains("error"));
    CHECK(exec(view).at("draft").at("text")==draft.at("text"));
    draft["text"]="unsent";
    CHECK(exec(draft).at("saved")==true);
    remove["owner"]=other;
    CHECK(exec(remove).contains("error"));
    remove["owner"]=owner;
    remove["before"]=early.at("before");
    auto after=exec(remove);
    CHECK(after.at("before")=="" && after.at("turns").size()==50 && after.at("draft").at("text")=="unsent");
    CHECK(exec(remove).contains("error"));
    auto backup=exec({{"op","export"},{"owner",owner}}).at("backup");
    CHECK(backup.dump().find("早期")==Text::npos && backup.at("accounts")[0].at("chats")[0].at("turns").size()==56);
    auto check=view;
    check.update(Json{{"op","find"},{"query","第二行"}});
    CHECK(exec(check).at("match").at("id")==last);
    CHECK(exec(check).at("match").at("preview").at("hit")=="第二行");
    check["query"]="早期";
    CHECK(exec(check).contains("error"));
    std::remove(path);
    std::cout<<"Turn lookup, quotation, deletion and code blocks passed\n";
}
