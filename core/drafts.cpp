#include "internal.hpp"

namespace native::detail {
// A NULL chat is the account's single composer for a conversation not yet created.
// An edit keeps the original composer separately until the fork is sent or cancelled.
void storeDraft(Db& d,const Text& owner,const Text& chat,const Json& data) {
    if(chat.empty()) Query(d,"SELECT id FROM profiles WHERE id=?",{owner}).one();
    else Query(d,"SELECT id FROM chats WHERE owner=? AND id=?",{owner,chat}).one();
    auto text=field(data,"text",256*1024,true);
    auto fork=field(data,"fork",20,true);
    auto previous=field(data,"previous",256*1024,true);
    if(fork.empty()) require(previous.empty());
    else {
        require(!chat.empty() && fork.find_first_not_of("0123456789")==Text::npos);
        require(Query(d,"SELECT id FROM turns WHERE chat=? AND id=?",{chat,fork}).one()==fork);
    }
    // An omitted reply (e.g. quoting text, or an older caller) preserves the current one.
    Text reply;
    if(data.contains("reply")){
        reply=field(data,"reply",1024*1024,true);
        require(reply.empty() || (fork.empty() && webProfile(d,owner)),"只能为官网记录保存回复草稿");
    }else{
        Query prior(d,"SELECT reply FROM drafts WHERE owner=? AND ifnull(chat,'')=?",{owner,chat});
        if(prior.next()) reply=prior.get(0);
    }
    if(text.empty() && fork.empty() && reply.empty()){
        Query(d,"DELETE FROM drafts WHERE owner=? AND ifnull(chat,'')=?",{owner,chat}).next();
    }else{
        Query(d,"INSERT INTO drafts(owner,chat,body,fork,previous,reply) VALUES(?,nullif(?,''),?,?,?,?) "
                "ON CONFLICT DO UPDATE SET body=excluded.body,fork=excluded.fork,previous=excluded.previous,reply=excluded.reply",
                {owner,chat,text,fork,previous,reply}).next();
    }
}

Json loadDraft(Db& d,const Text& owner,const Text& chat) {
    Query row(d,"SELECT body,fork,previous,reply FROM drafts WHERE owner=? AND ifnull(chat,'')=?",{owner,chat});
    if(!row.next()) return Json::object();
    Json draft={{"text",row.get(0)},{"fork",row.get(1)},{"previous",row.get(2)}};
    auto reply=row.get(3);
    if(!reply.empty()) draft["reply"]=std::move(reply);
    return draft;
}

void consumeDraft(Db& d,const Text& owner,const Text& chat,const Text& fork,const Text& submitted,const Text& answer) {
    // A newer edit from another window must survive an older request completing.
    Query(d,"DELETE FROM drafts WHERE owner=? AND ifnull(chat,'')=? AND fork=? AND body=? AND previous='' "
            "AND (reply='' OR reply=?)",
          {owner,chat,fork,submitted,answer}).next();
    if(!fork.empty())
        Query(d,"UPDATE drafts SET body=previous,previous='',fork='' WHERE owner=? AND chat=? AND fork=? AND body=?",
              {owner,chat,fork,submitted}).next();
}

Json defaultPreferences(){
    auto prompts=Json::array({
        {{"title","讲解一个概念"},{"prompt","请用通俗的语言和一个具体例子，帮我理解："}},
        {{"title","润色文字"},{"prompt","请保留原意，让这段话更简洁自然："}},
        {{"title","制定计划"},{"prompt","请帮我把这个目标分解成可执行的步骤："}}
    });
    return {{"theme","system"},{"size",100},{"loose",false},{"starters",std::move(prompts)}};
}

Json preferences(Db& d,const Text& owner){
    Query row(d,"SELECT settings FROM preferences WHERE owner=?",{owner});
    return row.next()?parse(row.get(0)):defaultPreferences();
}

void savePreferences(Db& d,const Text& owner,const Json& value){
    Query(d,"SELECT id FROM profiles WHERE id=?",{owner}).one();
    require(value.is_object() && value.size()==4 && value.at("loose").is_boolean());
    auto theme=field(value,"theme",6);
    require(theme=="system" || theme=="dark" || theme=="light","不支持的主题");
    const auto& size=value.at("size");
    require(size.is_number_integer() && (size==90 || size==100 || size==115 || size==130),"不支持的字号");
    const auto& prompts=value.at("starters");
    require(prompts.is_array() && prompts.size()==3,"请设置三个快捷开场");
    Json normalized=value;
    std::set<Text> titles;
    for(size_t i=0;i<prompts.size();++i){
        const auto& item=prompts[i];
        require(item.is_object() && item.size()==2);
        auto title=trim(field(item,"title",48));
        require(std::none_of(title.begin(),title.end(),[](unsigned char c){return c<32 || c==127;}) &&
                titles.insert(title).second,"快捷开场名称不能重复或包含控制字符");
        auto prompt=field(item,"prompt",4096);
        Text lines;
        for(size_t n=0;n<prompt.size();++n){
            if(prompt[n]=='\r'){
                if(n+1<prompt.size() && prompt[n+1]=='\n') ++n;
                lines+='\n';
            }else lines+=prompt[n];
        }
        normalized["starters"][i]={{"title",title},{"prompt",std::move(lines)}};
    }
    if(normalized==defaultPreferences()) Query(d,"DELETE FROM preferences WHERE owner=?",{owner}).next();
    else Query(d,"INSERT OR REPLACE INTO preferences(owner,settings) VALUES(?,?)",{owner,normalized.dump()}).next();
}
}
