#include "internal.hpp"

namespace native::detail {
namespace {
Text checkTurn(Db& d,const Text& owner,const Text& chat,const Json& j){
    auto id=field(j,"turn",20);
    require(id.find_first_not_of("0123456789")==Text::npos &&
            Query(d,"SELECT t.id FROM turns t JOIN chats c ON c.id=t.chat WHERE c.owner=? AND c.id=? AND t.id=?",
                  {owner,chat,id}).one()==id,"找不到此轮对话");
    return id;
}

Json excerpt(const Text& text,size_t match,size_t length){
    size_t begin=match>48?match-48:0,end=std::min(text.size(),match+length+72);
    while(begin<match && (static_cast<unsigned char>(text[begin])&0xc0)==0x80) ++begin;
    while(end<text.size() && (static_cast<unsigned char>(text[end])&0xc0)==0x80) ++end;
    auto display=text.substr(begin,end-begin);
    for(auto& ch:display) if(ch=='\n' || ch=='\r' || ch=='\t') ch=' ';
    return {{"prefix",(begin?"…":"")+display.substr(0,match-begin)},
            {"hit",display.substr(match-begin,length)},
            {"suffix",display.substr(match-begin+length)+(end<text.size()?"…":"")}};
}
}

Json markMessage(Db& d,const Text& owner,const Text& chat,const Json& j){
    auto id=checkTurn(d,owner,chat,j);
    auto side=field(j,"side",1);
    require(side=="q" || side=="a");
    bool enabled=j.at("enabled").get<bool>();
    Query(d,enabled?"INSERT OR IGNORE INTO message_marks(turn,side) VALUES(?,?)":
                    "DELETE FROM message_marks WHERE turn=? AND side=?",{id,side}).next();
    auto marks=Query(d,"SELECT group_concat(side,'' ORDER BY side) FROM message_marks WHERE turn=?",{id}).one();
    const bool marked=!marks.empty() || Query(d,"SELECT 1 FROM turns t JOIN message_marks m ON m.turn=t.id "
                                                 "WHERE t.chat=? LIMIT 1",{chat}).next();
    return {{"turn",id},{"marks",marks},{"enabled",enabled},{"marked",marked}};
}

// Only read short summaries. Full message bodies and Markdown stay on the chat page.
Json messageIndex(Db& d,const Text& owner,const Text& chat,int page,const Json& j){
    bool saved=j.at("saved").get<bool>();
    if(saved) Query(d,"SELECT id FROM profiles WHERE id=?",{owner}).one();
    else Query(d,"SELECT id FROM chats WHERE owner=? AND id=?",{owner,chat}).one();
    const auto offset=std::to_string(page*30);
    Query rows=saved?Query(d,
        "SELECT t.id,c.id,c.title,m.side,substr(CASE m.side WHEN 'q' THEN t.q ELSE t.a END,1,100) "
        "FROM message_marks m JOIN turns t ON t.id=m.turn JOIN chats c ON t.chat=c.id "
        "WHERE c.owner=? ORDER BY m.id DESC LIMIT 31 OFFSET ?",{owner,offset}):Query(d,
        "SELECT t.id,c.id,c.title,'q',substr(t.q,1,100) FROM turns t JOIN chats c ON t.chat=c.id "
        "WHERE c.owner=? AND c.id=? ORDER BY t.id DESC LIMIT 31 OFFSET ?",
        {owner,chat,offset});
    Json items=Json::array();
    bool more=false;
    while(rows.next()){
        if(items.size()==30){more=true;break;}
        auto preview=rows.get(4);
        for(auto& c:preview) if(c=='\r' || c=='\n' || c=='\t') c=' ';
        items.push_back({{"turn",rows.get(0)},{"chat",rows.get(1)},{"title",rows.get(2)},
                         {"side",rows.get(3)},{"preview",preview}});
    }
    return {{"items",std::move(items)},{"page",page},{"more",more},{"saved",saved}};
}

namespace {
Json pageEndingAt(Db& d,const Text& owner,const Text& chat,int page,const Json& j,const Text& id){
    Query next(d,"SELECT id FROM turns WHERE chat=? AND id>? ORDER BY id LIMIT 1",{chat,id});
    auto before=next.next()?next.get(0):"";
    auto result=snapshot(d,owner,chat,page,j.value("search",""),before,j.value("historyFilter",""));
    require(!result.at("turns").empty() && result.at("turns").back().at("id")==id);
    return result;
}
}

Json jumpTurn(Db& d,const Text& owner,const Text& chat,int page,const Json& j){
    auto id=checkTurn(d,owner,chat,j);
    auto side=field(j,"side",1);
    require(side=="a" || side=="q");
    auto result=pageEndingAt(d,owner,chat,page,j,id);
    result["target"]={{"id",id},{"side",side}};
    return result;
}

// Search the active versions one turn at a time. A keyset cursor avoids rescanning
// skipped pages and lets the UI show the target even when it exceeds the page budget.
Json findTurn(Db& d,const Text& owner,const Text& chat,int page,const Json& j){
    Query(d,"SELECT id FROM chats WHERE owner=? AND id=?",{owner,chat}).one();
    auto term=trim(field(j,"query",256));
    auto direction=j.value("direction","");
    require(direction.empty() || direction=="older" || direction=="newer");
    auto cursor=direction.empty()?"":checkTurn(d,owner,chat,j);
    bool newer=direction=="newer";
    // BLOB operands make instr return byte positions in the original UTF-8.
    // SQLite's built-in lower only folds ASCII, preserving byte offsets.
    Text sql="SELECT id,instr(CAST(lower(q) AS BLOB),CAST(lower(?) AS BLOB)) AS pos_q,"
             "instr(CAST(lower(a) AS BLOB),CAST(lower(?) AS BLOB)) AS pos_a "
             "FROM turns WHERE chat=? AND id";
    sql+=newer?">?":"<?";
    sql+=" AND (pos_q>0 OR pos_a>0) ORDER BY id ";
    sql+=newer?"ASC LIMIT 2":"DESC LIMIT 2";
    Query hits(d,sql.c_str(),{term,term,chat,cursor.empty()?"9223372036854775807":cursor});
    require(hits.next(),direction.empty()?"此对话没有匹配的问答":"这个方向没有更多匹配的问答");
    auto id=hits.get(0);
    bool question=hits.get(1)!="0";
    size_t pos=std::stoul(hits.get(question?1:2))-1;
    bool more=hits.next();
    auto result=pageEndingAt(d,owner,chat,page,j,id);
    const auto& last=result.at("turns").back();
    auto side=question?"q":"a";
    const auto& text=last.at(side).get_ref<const Text&>();
    require(pos<=text.size() && term.size()<=text.size()-pos);
    result["match"]={{"id",id},{"side",side},{"query",term},{"preview",excerpt(text,pos,term.size())},
                     {"older",newer || more},{"newer",newer?more:!direction.empty()}};
    return result;
}

void removeTurn(Db& d,const Text& owner,const Text& chat,const Json& j){
    auto id=checkTurn(d,owner,chat,j);
    require(!Query(d,"SELECT 1 FROM drafts WHERE chat=? AND fork=?",{chat,id}).next(),
            "此轮正在编辑，请先取消分支或完成发送");
    Query(d,"DELETE FROM turns WHERE chat=? AND id=? RETURNING id",{chat,id}).one();
}

Json quoteTurn(Db& d,const Text& owner,const Text& chat,const Json& j){
    auto id=checkTurn(d,owner,chat,j);
    auto side=field(j,"side",1);
    require(side=="q" || side=="a");
    auto original=Query(d,side=="q"?"SELECT q FROM turns WHERE chat=? AND id=?":
                                    "SELECT a FROM turns WHERE chat=? AND id=?",{chat,id}).one();
    auto draft=loadDraft(d,owner,chat);
    auto text=draft.value("text","");
    require(text==field(j,"text",256*1024,true) && draft.value("fork","")==j.value("fork",""),
            "草稿已变化，请重新打开对话再引用");
    const Text newline=j.value("crlf",false)?"\r\n":"\n";
    if(!text.empty()) text+=newline+newline;
    text+=side=="q"?"> 我：":webProfile(d,owner)?"> 回复（手动记录）：":localProfile(d,owner)?"> 本机模型：":chatGPT(d,owner)?"> ChatGPT：":"> Grok：";
    text+=newline+"> ";
    for(size_t i=0;i<original.size();++i){
        if(original[i]=='\r' || original[i]=='\n'){
            if(original[i]=='\r' && i+1<original.size() && original[i+1]=='\n') ++i;
            text+=newline+"> ";
        }else text+=original[i];
        require(text.size()<=65536,"引用后超过 64 KiB，请选择较短的内容复制");
    }
    text+=newline+newline;
    require(text.size()<=65536,"引用后超过 64 KiB，请选择较短的内容复制");
    Json updated={{"text",std::move(text)},{"fork",draft.value("fork","")},{"previous",draft.value("previous","")}};
    if(draft.contains("reply")) updated["reply"]=std::move(draft.at("reply"));
    storeDraft(d,owner,chat,updated);
    return {{"draft",std::move(updated)}};
}
}
