#include "internal.hpp"

namespace native::detail {
Text addChat(Db& d, const Text& owner, const Text& model, const Text& title) {
    return Query(d,"INSERT INTO chats(owner,model,title) VALUES(?,?,?) RETURNING id",{owner,model,title}).one();
}
void addTurn(Db& d, const Text& chat, const Text& q, const Text& a,const Json& info) {
    Query(d,"INSERT INTO turns(chat,q,a) VALUES(?,?,?)",{chat,q,a}).next();
    if(!info.empty()) Query(d,"INSERT INTO turn_info(turn,info) VALUES(last_insert_rowid(),?)",{info.dump()}).next();
}
Json favoriteModels(Db& d,const Text& owner) {
    Json ids=Json::array();
    Query favorites(d,"SELECT model FROM favorites WHERE owner=? ORDER BY model COLLATE NOCASE",{owner});
    while(favorites.next()) ids.push_back(favorites.get(0));
    return ids;
}
Json snapshot(Db& d, Text owner, const Text& chat, int page,const Text& search,const Text& before) {
    require(search.size()<=256,"搜索内容过长");
    Json accounts=Json::array(), chats=Json::array(), messages=Json::array();
    Query rows(d,"SELECT id,name,model,proxy,secret IS NOT NULL FROM profiles ORDER BY rowid");
    while(rows.next()) {
        if(owner.empty()) owner=rows.get(0);
        accounts.push_back({{"id",rows.get(0)},{"name",rows.get(1)},{"model",rows.get(2)},
                            {"proxy",rows.get(3)},{"ready",rows.get(4)=="1"}});
    }
    if (!owner.empty()) Query(d,"SELECT id FROM profiles WHERE id=?",{owner}).one();
    Query list(d,"SELECT id,title,model FROM chats WHERE owner=? AND "
                 "(?='' OR instr(lower(title),lower(?)) OR EXISTS (SELECT 1 FROM turns t WHERE t.chat=chats.id "
                 "AND (instr(lower(t.q),lower(?)) OR instr(lower(t.a),lower(?))))) ORDER BY "
                 "(SELECT max(id) FROM turns WHERE chat=chats.id) DESC LIMIT 51 OFFSET ?",{owner,search,search,search,search,std::to_string(page*50)});
    while(list.next()) chats.push_back({{"id",list.get(0)},{"title",list.get(1)},{"model",list.get(2)}});
    bool more=chats.size()>50;
    if(more) chats.erase(50);
    Text model,title;
    bool older=false;
    if(!chat.empty()) {
        title=Query(d,"SELECT title FROM chats WHERE id=? AND owner=?",{chat,owner}).one();
        model=Query(d,"SELECT model FROM chats WHERE id=? AND owner=?",{chat,owner}).one();
        if(!before.empty()){
            require(before.size()<=20 && before.find_first_not_of("0123456789")==Text::npos);
            Query(d,"SELECT id FROM turns WHERE chat=? AND id=?",{chat,before}).one();
        }
        Query history(d,"SELECT q,a,id,(SELECT info FROM turn_info WHERE turn=turns.id) FROM turns WHERE chat=? AND (?='' OR id<?) ORDER BY id DESC LIMIT 51",
                      {chat,before,before});
        size_t size=0;
        while(history.next()) {
            auto q=history.get(0), a=history.get(1);
            size+=q.size()+a.size();
            if(messages.size()>=50 || size>2*1024*1024) {older=true;break;}
            messages.push_back({{"q",q},{"a",a},{"id",history.get(2)}});
            if(!history.get(3).empty()) messages.back()["info"]=parse(history.get(3));
            auto spans=richText(a);
            if(!spans.empty()) messages.back()["spans"]=std::move(spans);
        }
        std::reverse(messages.begin(),messages.end());
    }
    return {{"accounts",accounts},{"owner",owner},{"chat",chat},{"chats",chats},{"model",model},
            {"turns",messages},{"more",more},{"page",page},{"search",search},
            {"title",title},{"favorites",favoriteModels(d,owner)},{"older",older},{"before",before}};
}
}
