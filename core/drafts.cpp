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
    if(text.empty() && fork.empty()){
        Query(d,"DELETE FROM drafts WHERE owner=? AND ifnull(chat,'')=?",{owner,chat}).next();
    }else{
        Query(d,"INSERT INTO drafts(owner,chat,body,fork,previous) VALUES(?,nullif(?,''),?,?,?) "
                "ON CONFLICT DO UPDATE SET body=excluded.body,fork=excluded.fork,previous=excluded.previous",
                {owner,chat,text,fork,previous}).next();
    }
}

Json loadDraft(Db& d,const Text& owner,const Text& chat) {
    Query row(d,"SELECT body,fork,previous FROM drafts WHERE owner=? AND ifnull(chat,'')=?",{owner,chat});
    if(!row.next()) return Json::object();
    return {{"text",row.get(0)},{"fork",row.get(1)},{"previous",row.get(2)}};
}

void consumeDraft(Db& d,const Text& owner,const Text& chat,const Text& fork,const Text& submitted) {
    // A newer edit from another window must survive an older request completing.
    Query(d,"DELETE FROM drafts WHERE owner=? AND ifnull(chat,'')=? AND fork=? AND body=? AND previous=''",
          {owner,chat,fork,submitted}).next();
    if(!fork.empty())
        Query(d,"UPDATE drafts SET body=previous,previous='',fork='' WHERE owner=? AND chat=? AND fork=? AND body=?",
              {owner,chat,fork,submitted}).next();
}

Json starters(){
    return Json::array({
        {{"title","讲解一个概念"},{"prompt","请用通俗的语言和一个具体例子，帮我理解："}},
        {{"title","润色文字"},{"prompt","请保留原意，让这段话更简洁自然："}},
        {{"title","制定计划"},{"prompt","请帮我把这个目标分解成可执行的步骤："}}
    });
}
}
