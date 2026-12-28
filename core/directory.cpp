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
Json readList(Text text){
    if(text.rfind("\xef\xbb\xbf",0)==0) text.erase(0,3);
    text=trim(text);
    require(!text.empty(),"请粘贴账号清单");
    if(text.front()=='[') return parse(text);
    Json rows=Json::array();
    std::vector<Text> header;
    const std::vector<Text> allowed={"name","type","model","proxy","group","tags","note"};
    for(size_t pos=0;pos<text.size();){
        auto end=text.find('\n',pos);
        auto line=trim(text.substr(pos,end-pos));
        pos=end==Text::npos?text.size():end+1;
        if(line.empty()) continue;
        auto fields=columns(line);
        if(header.empty()){
            header=fields;
            std::set<Text> names;
            for(const auto& col:header)
                require(std::find(allowed.begin(),allowed.end(),col)!=allowed.end() && names.insert(col).second,
                        "请检查 CSV 表头，不支持密钥或重复列");
            require(names.count("name"),"CSV 必须包含 name 列");
        }else{
            require(fields.size()==header.size(),"CSV 行与表头列数不一致");
            Json row=Json::object();
            for(size_t i=0;i<header.size();++i) row[header[i]]=fields[i];
            rows.push_back(std::move(row));
            require(rows.size()<=256,"每次最多导入 256 个账号");
        }
    }
    return rows;
}
}

void updateLabels(Db& d,const Json& j){
    const auto id=field(j,"id",32);
    Query(d,"SELECT 1 FROM profiles WHERE id=?",{id}).one();
    saveLabels(d,id,j);
}

void updateProxies(Db& d,const Json& j,const Vault& vault){
    const auto& ids=j.at("ids");
    require(j.at("confirmed")==true && ids.is_array() && !ids.empty() && ids.size()<=256,
            "请勾选 1 至 256 个 API 账号并确认");
    auto proxy=proxyAddress(j);
    std::set<Text> seen;
    for(const auto& item:ids){
        auto id=item.get<Text>();
        require(id.size()==32 && seen.insert(id).second && !webProfile(d,id) && !localProfile(d,id) && !chatGPT(d,id),
                "批量代理仅支持不重复的 Grok API 账号");
        Query row(d,"SELECT proxy,secret FROM profiles WHERE id=?",{id});
        require(row.next(),"账号已删除，请重新选择");
        if(row.get(0)==proxy) continue;
        // Re-seal each key independently. Never carry proxy credentials to another endpoint.
        Request req;
        fillSavedCredentials(req,id,row.get(1),false,vault);
        if(!row.get(1).empty()){
            checkKey(req.key);
            storeApiKey(d,id,req.key,proxy,"",vault);
        }
        Query(d,"UPDATE profiles SET proxy=? WHERE id=?",{proxy,id}).next();
    }
}

Json importAccounts(Db& d,const Json& j,bool apply){
    auto rows=readList(field(j,"text",512*1024));
    require(rows.is_array() && !rows.empty() && rows.size()<=256,"请提供 1 至 256 行账号");
    Json preview=Json::array();
    std::set<Text> names;
    size_t added=0;
    for(const auto& row:rows){
        require(row.is_object());
        for(const auto& [key,value]:row.items())
            require((key=="name" || key=="type" || key=="model" || key=="proxy" || key=="group" ||
                    key=="tags" || key=="note") && value.is_string(),"仅支持模板中的文字字段，请勿填写凭据");
        auto type=label(row,"type",8);
        if(type.empty()) type="web";
        require(type=="api" || type=="web" || type=="local","type 请填 web、api 或 local");
        auto model=label(row,"model",128);
        if(model.empty()) model=type=="api"?"grok-4.7":type=="web"?"grok-web":"local";
        Profile p(Json{{"name",row.at("name")},{"model",model},{"proxy",row.value("proxy","")}});
        require(type=="api" || p.proxy.empty(),"只有 API 账号可填写代理");
        require(type!="web" || model=="grok-web","官网记录请留空模型或填写 grok-web");
        auto group=label(row,"group",96);
        auto tags=label(row,"tags",192),note=label(row,"note",512);
        bool duplicate=!names.insert(p.name).second || Query(d,"SELECT 1 FROM profiles WHERE name=?",{p.name}).next();
        preview.push_back({{"name",p.name},{"type",type},{"model",model},{"proxy",p.proxy},{"group",group},
                           {"tags",tags},{"note",note},{"skip",duplicate}});
        if(duplicate) continue;
        ++added;
        if(!apply) continue;
        auto id=Query(d,"INSERT INTO profiles(name,model,proxy) VALUES(?,?,?) RETURNING id",{p.name,model,p.proxy}).one();
        if(type=="web") Query(d,"INSERT INTO web_profiles(owner) VALUES(?)",{id}).next();
        if(type=="local") Query(d,"INSERT INTO local_profiles(owner) VALUES(?)",{id}).next();
        saveLabels(d,id,row);
    }
    require(std::stoul(Query(d,"SELECT count(*) FROM profiles").one())+(apply?0:added)<=256,
            "导入后将超过 256 个账号，请减少数量");
    if(apply) require(j.at("preview")==preview && added,"账号清单已变化或没有新增账号，请重新预览");
    return {{"items",std::move(preview)},{"added",added},{"skipped",rows.size()-added}};
}

// Match the latest active turn per conversation, falling back to its title.
// Bound the excerpt in SQLite so large replies never reach the result list.
Json searchAll(Db& d,const Json& j,int page){
    const auto term=trim(field(j,"query",256));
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
    while(hits.next()){
        if(items.size()==30){more=true;break;}
        auto snippet=hits.get(6);
        for(auto& ch:snippet) if(ch=='\r' || ch=='\n' || ch=='\t') ch=' ';
        items.push_back({{"owner",hits.get(0)},{"name",hits.get(1)},{"chat",hits.get(2)},{"title",hits.get(3)},
                         {"turn",hits.get(4)},{"side",hits.get(5)},{"preview",snippet}});
    }
    return {{"items",std::move(items)},{"page",page},{"more",more},{"query",term},{"saved",false}};
}
}
