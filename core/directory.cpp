#include "directory.hpp"
#include "accounts.hpp"

namespace native::detail {
void selectAccount(Db& d,const Text& id){
    Query(d,"INSERT INTO active_account(slot,owner) VALUES(1,?) "
            "ON CONFLICT(slot) DO UPDATE SET owner=excluded.owner",{id}).next();
    Query(d,"INSERT INTO account_labels(owner,recent) VALUES(?,(SELECT coalesce(max(recent),0)+1 FROM account_labels)) "
            "ON CONFLICT(owner) DO UPDATE SET recent=excluded.recent",{id}).next();
}

namespace {
Text label(const Json& item,const char* key,size_t limit){
    auto value=item.contains(key)?trim(field(item,key,limit,true)):Text{};
    require(value.find_first_of("\r\n\t")==Text::npos,"分组、标签和备注请各填一行");
    return value;
}
void saveLabels(Db& d,const Text& id,const Json& item){
    Query(d,"INSERT INTO account_labels(owner,category,tags,note,pinned) VALUES(?,?,?,?,?) "
            "ON CONFLICT(owner) DO UPDATE SET category=excluded.category,tags=excluded.tags,"
            "note=excluded.note,pinned=excluded.pinned",
            {id,label(item,"group",96),label(item,"tags",192),label(item,"note",512),
             item.value("pinned",false)?"1":"0"}).next();
}

// One CSV record per line. Quoted commas and escaped double quotes are supported.
std::vector<Text> columns(const Text& line){
    std::vector<Text> out;
    size_t i=0;
    for(;;){
        require(out.size()<7,"CSV 最多 7 列，请按模板填写");
        Text value;
        if(i<line.size() && line[i]=='"'){
            ++i;
            for(;;){
                require(i<line.size(),"CSV 引号未闭合");
                if(line[i++]!='"'){value+=line[i-1];continue;}
                if(i==line.size() || line[i]!='"') break;
                value+='"';++i;
            }
            require(i==line.size() || line[i]==',',"CSV 引号后请使用逗号");
        }else{
            auto start=i;
            while(i<line.size() && line[i]!=','){
                require(line[i]!='"',"CSV 引号位置无效");
                ++i;
            }
            value=line.substr(start,i-start);
        }
        out.push_back(trim(value));
        if(i==line.size()) return out;
        ++i;
    }
}
const std::set<Text> listFields={"name","type","model","proxy","group","tags","note"};
struct Entry {
    Text location;
    Json fields;
};

std::vector<Entry> readList(Text text){
    if(text.rfind("\xef\xbb\xbf",0)==0) text.erase(0,3);
    auto first=text.find_first_not_of(" \r\n\t");
    require(first!=Text::npos,"请提供账号清单");
    std::vector<Entry> rows;
    if(text[first]=='['){
        // The list format permits only an array of flat objects with string fields.
        // Reject duplicate keys before the JSON parser can discard an earlier value.
        size_t index=0;
        std::set<Text> keys;
        try{
            using Event=Json::parse_event_t;
            auto array=Json::parse(text,[&](int depth,Event event,Json& value){
                require(depth<=2,"账号字段必须是文字，不能嵌套");
                if(depth==1 && event==Event::object_start){
                    require(++index<=256,"每次最多导入 256 个账号");
                    keys.clear();
                }
                if(event==Event::key && !keys.insert(value.get<Text>()).second)
                    throw Error{"JSON 第 "+std::to_string(index)+" 项：字段重复"};
                if(depth==1 && (event==Event::value || event==Event::array_start))
                    throw Error{"JSON 第 "+std::to_string(index+1)+" 项：请使用账号对象"};
                return true;
            });
            for(auto& row:array){
                rows.push_back({"JSON 第 "+std::to_string(rows.size()+1)+" 项",std::move(row)});
            }
        }catch(const Json::parse_error& e){
            throw Error{"JSON 第 "+std::to_string(e.byte)+" 字节附近格式有误"};
        }
        return rows;
    }
    std::vector<Text> header;
    size_t number=0;
    for(size_t pos=0;pos<text.size();){
        ++number;
        auto end=text.find('\n',pos);
        auto line=trim(text.substr(pos,end-pos));
        pos=end==Text::npos?text.size():end+1;
        if(line.empty()) continue;
        auto location="CSV 第 "+std::to_string(number)+" 行";
        try{
            auto fields=columns(line);
            if(header.empty()){
                header=fields;
                std::set<Text> names;
                for(const auto& col:header)
                    require(listFields.count(col) && names.insert(col).second,"请检查表头，不支持凭据或重复列");
                require(names.count("name"),"表头必须包含 name 列");
            }else{
                require(fields.size()==header.size(),"列数与表头不一致");
                Json row=Json::object();
                for(size_t i=0;i<header.size();++i) row[header[i]]=fields[i];
                rows.push_back({location,std::move(row)});
                require(rows.size()<=256,"每次最多导入 256 个账号");
            }
        }catch(const Error& e){throw Error{location+"："+e.message};}
    }
    return rows;
}

Json normalize(const Entry& entry){
    try{
        const auto& row=entry.fields;
        require(row.is_object(),"请使用账号对象");
        for(const auto& [key,value]:row.items())
            require(listFields.count(key) && value.is_string(),"仅支持模板中的文字字段，请勿填写凭据");
        require(row.contains("name") && !trim(row.at("name").get<Text>()).empty(),"请填写 name 账号名称");
        auto type=label(row,"type",8);
        if(type.empty()) type="web";
        require(type=="api" || type=="web" || type=="local","type 请填 web、api 或 local");
        auto model=label(row,"model",128);
        if(model.empty()) model=type=="api"?"grok-4.7":type=="web"?"grok-web":"local";
        Profile p(Json{{"name",row.at("name")},{"model",model},{"proxy",row.value("proxy","")}});
        require(type=="api" || p.proxy.empty(),"只有 API 账号可填写代理");
        require(type!="web" || model=="grok-web","官网记录请留空模型或填写 grok-web");
        return {{"name",p.name},{"type",type},{"model",model},{"proxy",p.proxy},{"group",label(row,"group",96)},
                {"tags",label(row,"tags",192)},{"note",label(row,"note",512)}};
    }catch(const Error& e){throw Error{entry.location+"："+e.message};}
}

}

void updateLabels(Db& d,const Json& j){
    const auto id=field(j,"id",32);
    Query(d,"SELECT 1 FROM profiles WHERE id=?",{id}).one();
    saveLabels(d,id,j);
}

Json proxyChanges(Db& d,const Json& j,const Vault& vault,bool apply){
    const auto& ids=j.at("ids");
    require(ids.is_array() && !ids.empty() && ids.size()<=256,"请勾选 1 至 256 个 API 账号");
    if(apply) require(j.at("confirmed")==true,"请先确认代理更改");
    auto proxy=proxyAddress(j);
    std::set<Text> seen;
    Json items=Json::array();
    size_t changed=0;
    for(const auto& item:ids){
        auto id=item.get<Text>();
        require(id.size()==32 && seen.insert(id).second,"账号选择无效或重复");
        Query row(d,"SELECT p.name,p.proxy FROM profiles p WHERE p.id=? AND "
            "NOT EXISTS(SELECT 1 FROM web_profiles WHERE owner=p.id) AND "
            "NOT EXISTS(SELECT 1 FROM local_profiles WHERE owner=p.id) AND "
            "NOT EXISTS(SELECT 1 FROM chatgpt_profiles WHERE owner=p.id)",{id});
        require(row.next(),"请重新选择有效的 Grok API 账号");
        auto from=row.get(1);
        if(from!=proxy) ++changed;
        items.push_back({{"id",id},{"name",row.get(0)},{"from",from},{"change",from!=proxy}});
    }
    Json report={{"proxy",proxy},{"items",std::move(items)},{"changed",changed},{"unchanged",ids.size()-changed}};
    if(!apply) return report;
    // Recheck the reviewed names, original routes, selection and destination before any vault calls.
    if(j.contains("preview")) require(j.at("preview")==report,"账号或代理已变化，请重新核对");
    for(const auto& item:report.at("items")){
        if(item.at("change")==false) continue;
        const auto id=item.at("id").get<Text>();
        auto secret=Query(d,"SELECT secret FROM profiles WHERE id=?",{id}).one();
        if(!secret.empty()){
            Request req;
            fillSavedCredentials(req,id,secret,false,vault);
            checkKey(req.key);
            storeApiKey(d,id,req.key,proxy,"",vault);
        }
        Query(d,"UPDATE profiles SET proxy=? WHERE id=?",{proxy,id}).next();
    }
    return report;
}

Json importAccounts(Db& d,const Json& j,bool apply){
    auto rows=readList(field(j,"text",512*1024));
    require(!rows.empty() && rows.size()<=256,"请提供 1 至 256 行账号");
    Json preview=Json::array();
    std::set<Text> names;
    size_t added=0;
    for(const auto& entry:rows){
        auto item=normalize(entry);
        const auto& name=item.at("name").get_ref<const Text&>();
        Text reason;
        if(!names.insert(name).second) reason="清单内重名";
        else if(Query(d,"SELECT 1 FROM profiles WHERE name=?",{name}).next()) reason="本机已有";
        else ++added;
        item["skip"]=!reason.empty();
        item["reason"]=reason;
        item["location"]=entry.location;
        preview.push_back(std::move(item));
    }
    require(std::stoul(Query(d,"SELECT count(*) FROM profiles").one())+added<=256,
            "导入后将超过 256 个账号，请减少数量");
    if(apply){
        require(j.at("preview")==preview && added,"账号清单已变化或没有新增账号，请重新预览");
        for(const auto& item:preview){
            if(item.at("skip")==true) continue;
            auto id=Query(d,"INSERT INTO profiles(name,model,proxy) VALUES(?,?,?) RETURNING id",
                          {item.at("name"),item.at("model"),item.at("proxy")}).one();
            if(item.at("type")=="web") Query(d,"INSERT INTO web_profiles(owner) VALUES(?)",{id}).next();
            if(item.at("type")=="local") Query(d,"INSERT INTO local_profiles(owner) VALUES(?)",{id}).next();
            saveLabels(d,id,item);
        }
    }
    return {{"items",std::move(preview)},{"added",added},{"skipped",rows.size()-added}};
}

// Match the latest active turn per conversation, falling back to its title.
// Bound the excerpt in SQLite so large replies never reach the result list.
Json searchAll(Db& d,const Json& j,int page,const std::atomic_bool& cancel){
    const auto term=trim(field(j,"query",256));
    require(!cancel,"已停止搜索");
    struct Progress {
        sqlite3* db;
        const std::atomic_bool& flag;
        ~Progress(){sqlite3_progress_handler(db,0,nullptr,nullptr);}
    } progress{d.db.get(),cancel};
    sqlite3_progress_handler(progress.db,500,[](void* context)->int{
        return static_cast<Progress*>(context)->flag.load();
    },&progress);
    Query hits(d,
        "SELECT p.id,p.name,c.id,c.title,t.id,"
        "CASE WHEN t.id IS NULL THEN 'title' WHEN instr(lower(t.q),lower(?1)) THEN 'q' ELSE 'a' END,"
        "CASE WHEN t.id IS NULL THEN '' WHEN instr(lower(t.q),lower(?1)) THEN "
        "substr(t.q,max(1,instr(lower(t.q),lower(?1))-32),128) ELSE "
        "substr(t.a,max(1,instr(lower(t.a),lower(?1))-32),128) END "
        "FROM chats c JOIN profiles p ON p.id=c.owner LEFT JOIN turns t ON t.id=("
        "SELECT x.id FROM turns x WHERE x.chat=c.id AND (instr(lower(x.q),lower(?1)) OR instr(lower(x.a),lower(?1))) "
        "ORDER BY x.id DESC LIMIT 1) WHERE t.id IS NOT NULL OR instr(lower(c.title),lower(?1)) "
        "ORDER BY t.id DESC,c.rowid DESC LIMIT 31 OFFSET ?2",{term,std::to_string(page*30)});
    Json items=Json::array();
    bool more=false;
    while(true){
        int rc=sqlite3_step(hits.stmt.get());
        require(!cancel && rc!=SQLITE_INTERRUPT,"已停止搜索");
        if(rc==SQLITE_DONE) break;
        require(rc==SQLITE_ROW,"无法读取搜索结果");
        if(items.size()==30){more=true;break;}
        auto snippet=hits.get(6);
        for(auto& ch:snippet) if(ch=='\r' || ch=='\n' || ch=='\t') ch=' ';
        items.push_back({{"owner",hits.get(0)},{"name",hits.get(1)},{"chat",hits.get(2)},{"title",hits.get(3)},
                         {"turn",hits.get(4)},{"side",hits.get(5)},{"preview",snippet}});
    }
    return {{"items",std::move(items)},{"page",page},{"more",more},{"query",term},{"saved",false}};
}
}
