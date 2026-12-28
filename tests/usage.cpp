#include "internal.hpp"
#include <cstdio>
#include <stdexcept>
using namespace native;
#define CHECK(x) do {if(!(x)) throw std::runtime_error("usage check failed at line "+std::to_string(__LINE__));} while(false)

int main(){
    const char* path="usage.db";
    std::remove(path);
    std::atomic_bool stop{false};
    Vault vault=[](bool,const Text&,const Text& data){return data;};
    Json usage={{"input_tokens",9},{"output_tokens",4},{"total_tokens",15}};
    bool incomplete=false;
    auto exec=[&](Json cmd){
        return run(path,cmd.dump(),vault,[](const Text&){},stop,
            [&](const Request&,const Sink& sink,const std::atomic_bool&){
                sink("data: {\"type\":\"response.output_text.delta\",\"delta\":\"answer\"}\n\n");
                if(incomplete) return;
                Json completed={{"type","response.completed"},{"response",{{"usage",usage}}}};
                sink("data: "+completed.dump()+"\n\n");
            });
    };
    auto profile=exec({{"op","save"},{"name","one"},{"model","alpha"},{"proxy",""},{"key","fixture"}});
    Text owner=profile.at("owner");
    Json report={{"op","usage"},{"owner",owner},{"days",0}};
    CHECK(exec(report).at("summary").at("replies")==0);
    CHECK(exec({{"op","usage"},{"owner","unknown"}}).contains("error"));
    CHECK(exec({{"op","usage"},{"owner",owner},{"days",2}}).contains("error"));
    Json send={{"op","send"},{"owner",owner},{"text","question"}};
    auto first=exec(send);
    Text chat=first.at("chat");
    send["chat"]=chat;
    usage={{"input_tokens",6},{"output_tokens",3}};
    auto second=exec(send);
    auto total=exec(report).at("summary");
    CHECK(total.at("tokens")==24 && total.at("replies")==2 && total.at("totals")==2);
    CHECK(total.at("prompt")==15 && total.at("completion")==7);
    CHECK(!exec({{"op","switchModel"},{"owner",owner},{"chat",chat},{"model","beta"}}).contains("error"));
    send["fork"]=second.at("turns").back().at("id");
    usage={{"input_tokens",7},{"output_tokens",-1},{"total_tokens",1000000001}};
    CHECK(exec(send).at("turns").size()==2);
    incomplete=true;
    CHECK(exec(send).contains("error"));
    incomplete=false;
    usage=nullptr;
    CHECK(exec(send).at("turns").size()==2);
    auto result=exec(report);
    CHECK(result.at("items").size()==2 && result.at("items")[0].at("label")=="alpha");
    const auto& beta=result.at("items")[1];
    CHECK(beta.at("label")=="beta" && beta.at("totals")==0 && beta.at("replies")==2);
    CHECK(beta.at("inputs")==1 && beta.at("prompt")==7 && beta.at("outputs")==0);
    CHECK(result.at("summary").at("replies")==4 && result.at("summary").at("tokens")==24);
    auto backup=exec({{"op","export"},{"owner",owner}}).at("backup");
    auto copy=exec({{"op","import"},{"backup",backup}}).at("owner");
    CHECK(copy!=owner && exec({{"op","usage"},{"owner",copy}}).at("items").empty());
    CHECK(!exec({{"op","deleteChat"},{"owner",owner},{"chat",chat}}).contains("error"));
    CHECK(exec(report).at("summary").at("tokens")==24);

    // Seed calendar boundaries without relying on when the network fixture completed.
    auto seed=[&](Text id){
        detail::Db db(path);
        detail::Query(db,"DELETE FROM daily_usage WHERE owner=?",{id}).next();
        detail::Query(db,"WITH RECURSIVE offsets(n) AS (VALUES(0) UNION ALL SELECT n+1 FROM offsets WHERE n<30) "
                         "INSERT INTO daily_usage SELECT ?,date('now','localtime','-'||n||' days'),'m'||n,"
                         "1,1,1000000000,1,1000000000,1,0 FROM offsets",{id}).next();
    };
    seed(owner);
    seed(copy.get<Text>());
    report["daily"]=true;
    for(int days:{1,7,30,0}){
        report["days"]=days;
        result=exec(report);
        int count=days?days:31;
        CHECK(result.at("summary").at("tokens")==count*1000000000LL);
        CHECK(result.at("more")==bool(count>20));
    }
    CHECK(result.at("items").size()==20);
    report["page"]=1;
    auto page=exec(report);
    CHECK(page.at("items").size()==11 && page.at("more")==false);
    CHECK(page.at("items")[0].at("label")<result.at("items").back().at("label"));
    report["op"]="clearUsage";
    CHECK(exec(report).contains("error"));
    report["confirmed"]=true;
    report["days"]=2;
    CHECK(exec(report).contains("error"));
    CHECK(exec({{"op","usage"},{"owner",owner},{"days",0}}).at("summary").at("replies")==31);
    report["days"]=7;
    auto cleared=exec(report);
    CHECK(cleared.at("page")==0 && cleared.at("items").empty());
    CHECK(exec({{"op","usage"},{"owner",owner},{"days",0}}).at("items").empty());
    CHECK(exec({{"op","usage"},{"owner",copy},{"days",0}}).at("summary").at("replies")==31);
    CHECK(!exec({{"op","deleteAccount"},{"owner",copy}}).contains("error"));
    {
        detail::Db db(path);
        CHECK(detail::Query(db,"SELECT count(*) FROM daily_usage").one()=="0");
    }
    std::remove(path);
}
