#include "versions.hpp"
#include "context.hpp"
#include "folders.hpp"

namespace native::detail {
Text addChat(Db& d, const Text& owner, const Text& model, const Text& title) {
    return Query(d,"INSERT INTO chats(owner,model,title) VALUES(?,?,?) RETURNING id",{owner,model,title}).one();
}
Text addTurn(Db& d, const Text& chat, const Text& q, const Text& a,const Json& info) {
    Query(d,"INSERT INTO turns(chat,q,a) VALUES(?,?,?)",{chat,q,a}).next();
    auto turn=std::to_string(sqlite3_last_insert_rowid(d.db.get()));
    if(!info.empty()) Query(d,"INSERT INTO turn_info(turn,info) VALUES(last_insert_rowid(),?)",{info.dump()}).next();
    return turn;
}
Json favoriteModels(Db& d,const Text& owner) {
    Json ids=Json::array();
    Query favorites(d,"SELECT model FROM favorites WHERE owner=? ORDER BY model COLLATE NOCASE",{owner});
    while(favorites.next()) ids.push_back(favorites.get(0));
    return ids;
}
Text transcript(Db& d,const Text& owner,const Json& ids) {
    Text markdown;
    auto append=[&](const Text& part){
        require(part.size()<=MaxFile-markdown.size(),"Markdown 超过 16 MiB，请减少所选对话");
        markdown+=part;
    };
    const Text heading=webProfile(d,owner)?"## 回复（手动记录）":localProfile(d,owner)?"## 本机模型":chatGPT(d,owner)?"## ChatGPT":"## Grok";
    for(const auto& id:ids){
        const auto& chat=id.get_ref<const Text&>();
        auto title=Query(d,"SELECT title FROM chats WHERE owner=? AND id=?",{owner,chat}).one();
        if(!markdown.empty()) append("---\n\n");
        append("# "+title+"\n\n");
        Query turns(d,"SELECT q,a FROM turns WHERE chat=? ORDER BY id",{chat});
        while(turns.next()){
            append("## 我\n\n");
            append(turns.get(0));
            append("\n\n"+heading+"\n\n");
            append(turns.get(1));
            append("\n\n");
        }
    }
    return markdown;
}
Json snapshot(Db& d, Text owner, const Text& chat, int page,const Text& search,const Text& before,const Text& historyFilter) {
    require(search.size()<=256,"搜索内容过长");
    require(historyFilter.empty() || historyFilter=="pinned" || historyFilter=="draft" || historyFilter=="marked",
            "未知的对话筛选条件");
    Json accounts=Json::array(), chats=Json::array(), messages=Json::array();
    if(owner.empty()){
        Query selected(d,"SELECT owner FROM active_account WHERE slot=1");
        if(selected.next()) owner=selected.get(0);
    }
    Query rows(d,"SELECT id,name,model,proxy,secret IS NOT NULL,EXISTS(SELECT 1 FROM drafts WHERE owner=profiles.id AND chat IS NULL),EXISTS(SELECT 1 FROM web_profiles WHERE owner=profiles.id),"
                 "EXISTS(SELECT 1 FROM local_profiles WHERE owner=profiles.id),g.owner IS NOT NULL,g.enabled,g.session IS NOT NULL,"
                 "l.category,l.tags,l.note,l.pinned,coalesce(l.recent,0) FROM profiles LEFT JOIN chatgpt_profiles g ON g.owner=profiles.id "
                 "LEFT JOIN account_labels l ON l.owner=profiles.id ORDER BY profiles.rowid");
    while(rows.next()) {
        if(owner.empty()) owner=rows.get(0);
        bool web=rows.get(6)=="1",local=rows.get(7)=="1",gpt=rows.get(8)=="1";
        accounts.push_back({{"id",rows.get(0)},{"name",rows.get(1)},{"model",rows.get(2)},
                            {"proxy",rows.get(3)},{"web",web},{"local",local},{"chatgpt",gpt},{"signedIn",rows.get(10)=="1"},{"route",gpt?"ChatGPT · "+routeName(rows.get(3)):web?"官网":local?"本机":routeName(rows.get(3))},
                            {"group",rows.get(11)},{"tags",rows.get(12)},{"note",rows.get(13)},
                            {"pinned",rows.get(14)=="1"},{"recent",std::stoll(rows.get(15))},
                            {"hasDraft",rows.get(5)=="1"},{"ready",gpt?rows.get(9)=="1":local || rows.get(4)=="1"}});
    }
    if (!owner.empty()) Query(d,"SELECT id FROM profiles WHERE id=?",{owner}).one();
    auto folder=selectedFolder(d,owner);
    // Apply the status before paging. Only count turns for the visible page and
    // use the row ID as a stable tie-breaker for chats with no remaining turns.
    Query list(d,R"SQL(
        WITH page AS MATERIALIZED (
            SELECT c.id,c.title,c.model,p.chat IS NOT NULL AS pinned,m.folder,c.rowid AS seq,
                   (SELECT max(t.id) FROM turns t WHERE t.chat=c.id) AS latest
            FROM chats c LEFT JOIN filed_chats m ON m.chat=c.id LEFT JOIN pinned_chats p ON p.chat=c.id
            WHERE c.owner=?1 AND (?2='' OR ifnull(m.folder,'-')=?2)
              AND (?3!='pinned' OR p.chat IS NOT NULL)
              AND (?3!='draft' OR EXISTS(SELECT 1 FROM drafts WHERE chat=c.id))
              AND (?3!='marked' OR EXISTS(SELECT 1 FROM turns t JOIN message_marks mm ON mm.turn=t.id WHERE t.chat=c.id))
              AND (?4='' OR instr(lower(c.title),lower(?4)) OR EXISTS(
                  SELECT 1 FROM turns t WHERE t.chat=c.id AND (instr(lower(t.q),lower(?4)) OR instr(lower(t.a),lower(?4)))))
            ORDER BY pinned DESC,latest DESC,seq DESC LIMIT 51 OFFSET ?5
        )
        SELECT id,title,model,pinned,EXISTS(SELECT 1 FROM drafts WHERE chat=page.id),folder,
               EXISTS(SELECT 1 FROM turns t JOIN message_marks mm ON mm.turn=t.id WHERE t.chat=page.id),
               (SELECT count(*) FROM turns WHERE chat=page.id)
        FROM page ORDER BY pinned DESC,latest DESC,seq DESC
    )SQL",{owner,folder,historyFilter,search,std::to_string(page*50)});
    while(list.next()) chats.push_back({{"id",list.get(0)},{"title",list.get(1)},{"model",list.get(2)},
        {"pinned",list.get(3)=="1"},{"hasDraft",list.get(4)=="1"},{"folder",list.get(5)},
        {"marked",list.get(6)=="1"},{"turnCount",std::stoull(list.get(7))}});
    bool more=chats.size()>50;
    if(more) chats.erase(50);
    Text model,title,link;
    bool older=false,pinned=false;
    if(!chat.empty()) {
        if(webProfile(d,owner)){
            Query saved(d,"SELECT link FROM web_links WHERE chat=?",{chat});
            if(saved.next() && conversationUrl(saved.get(0))) link=saved.get(0);
        }
        pinned=Query(d,"SELECT 1 FROM pinned_chats WHERE chat=?",{chat}).next();
        title=Query(d,"SELECT title FROM chats WHERE id=? AND owner=?",{chat,owner}).one();
        model=Query(d,"SELECT model FROM chats WHERE id=? AND owner=?",{chat,owner}).one();
        if(!before.empty()){
            require(before.size()<=20 && before.find_first_not_of("0123456789")==Text::npos);
            Query(d,"SELECT id FROM turns WHERE chat=? AND id=?",{chat,before}).one();
        }
        Query history(d,"SELECT q,a,id,(SELECT info FROM turn_info WHERE turn=turns.id),EXISTS(SELECT 1 FROM variants WHERE turn=turns.id),"
                      "(SELECT group_concat(side,'' ORDER BY side) FROM message_marks WHERE turn=turns.id) FROM turns WHERE chat=? AND (?='' OR id<?) ORDER BY id DESC LIMIT 51",
                      {chat,before,before});
        size_t size=0;
        while(history.next()) {
            auto q=history.get(0), a=history.get(1);
            size+=q.size()+a.size();
            if(messages.size()>=50 || size>2*1024*1024) {older=true;break;}
            messages.push_back({{"q",q},{"a",a},{"id",history.get(2)}});
            if(!history.get(3).empty()) messages.back()["info"]=parse(history.get(3));
            if(history.get(4)=="1") describeVersions(d,history.get(2),messages.back());
            if(!history.get(5).empty()) messages.back()["marks"]=history.get(5);
            Json blocks;
            auto spans=richText(a,&blocks);
            if(!blocks.empty()) messages.back()["blocks"]=std::move(blocks);
            if(!spans.empty()) messages.back()["spans"]=std::move(spans);
        }
        std::reverse(messages.begin(),messages.end());
    }
    auto prefs=preferences(d,owner);
    auto prompts=!owner.empty() && chat.empty()?prefs.at("starters"):Json::array();
    Json dav=Json::object();
    Query savedDav(d,"SELECT url,user FROM dav_settings WHERE slot=1");
    if(savedDav.next()) dav={{"url",savedDav.get(0)},{"user",savedDav.get(1)}};
    return {{"dav",std::move(dav)},{"preferences",std::move(prefs)},{"accounts",std::move(accounts)},{"owner",owner},{"chat",chat},{"chats",std::move(chats)},{"model",model},{"webLink",link},
            {"follow",!Query(d,"SELECT 1 FROM manual_scroll WHERE owner=?",{owner}).next()},
            {"folders",folderList(d,owner)},{"folder",folder},{"historyFilter",historyFilter},
            {"draft",loadDraft(d,owner,chat)},{"starters",std::move(prompts)},
            {"turns",std::move(messages)},{"context",ChatContext::read(d,owner,chat).view()},{"more",more},{"page",page},{"search",search},
            {"title",title},{"pinned",pinned},{"favorites",favoriteModels(d,owner)},{"older",older},{"before",before}};
}
}
