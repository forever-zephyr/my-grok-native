#include "internal.hpp"

namespace native::detail {
// Only a newly completed send reaches this function. Never count copies of turn_info
// created by branching or import. Use the request model, which may change later.
void countReply(Db& d,const Text& owner,const Text& model,const Json& info){
    const auto usage=info.value("usage",Json::object());
    const bool input=usage.contains("input_tokens"),output=usage.contains("output_tokens");
    const bool total=usage.contains("total_tokens") || (input && output);
    const auto prompt=usage.value("input_tokens",int64_t{0});
    const auto completion=usage.value("output_tokens",int64_t{0});
    const auto tokens=usage.value("total_tokens",total?prompt+completion:0);
    Query(d,"INSERT INTO daily_usage(owner,day,model,replies,totals,tokens,inputs,prompt,outputs,completion) "
            "VALUES(?,date('now','localtime'),?,1,?,?,?,?,?,?) "
            "ON CONFLICT(owner,day,model) DO UPDATE SET replies=replies+1,"
            "totals=totals+excluded.totals,tokens=tokens+excluded.tokens,"
            "inputs=inputs+excluded.inputs,prompt=prompt+excluded.prompt,"
            "outputs=outputs+excluded.outputs,completion=completion+excluded.completion",
          {owner,model,total?"1":"0",std::to_string(tokens),input?"1":"0",std::to_string(prompt),
           output?"1":"0",std::to_string(completion)}).next();
}

static Json counters(Query& row){
    Json result;
    int i=0;
    for(auto key:{"replies","totals","tokens","inputs","prompt","outputs","completion"})
        result[key]=sqlite3_column_int64(row.stmt.get(),i++);
    return result;
}

Json usageReport(Db& d,const Text& owner,int page,const Json& j){
    const auto days=j.value("days",7);
    require(days==0 || days==1 || days==7 || days==30);
    const bool daily=j.value("daily",false);
    const auto name=Query(d,"SELECT name FROM profiles WHERE id=?",{owner}).one();
    // Resolve both bounds against a single local calendar day, including across midnight.
    const auto today=Query(d,"SELECT date('now','localtime')").one();
    const auto first=days?Query(d,"SELECT date(?,?)",{today,std::to_string(1-days)+" days"}).one():"";
    const Text sums="sum(replies),sum(totals),sum(tokens),sum(inputs),sum(prompt),sum(outputs),sum(completion)";
    const Text range=" FROM daily_usage WHERE owner=? AND day BETWEEN ? AND ?";
    const Text last=days?today:"9999-12-31";
    Query summary(d,("SELECT "+sums+range).c_str(),{owner,first,last});
    require(summary.next());
    Json report={{"name",name},{"days",days},{"daily",daily},{"page",page},{"more",false},
                 {"summary",counters(summary)},{"items",Json::array()}};
    const auto group=daily?",day":",model";
    const auto order=daily?" GROUP BY day ORDER BY day DESC":" GROUP BY model ORDER BY sum(tokens) DESC,model";
    constexpr int limit=20;
    Query rows(d,("SELECT "+sums+group+range+order+" LIMIT ? OFFSET ?").c_str(),
               {owner,first,last,std::to_string(limit+1),std::to_string(page*limit)});
    while(rows.next()){
        if(report["items"].size()==limit){report["more"]=true;break;}
        auto item=counters(rows);
        item["label"]=rows.get(7);
        report["items"].push_back(std::move(item));
    }
    return report;
}
}
