#include "engine.hpp"
#include "sqlite3.h"
#include <algorithm>
#include <memory>
#include <set>

namespace native {
namespace {
void require(bool ok, const char* why = "格式无效或数据超出限制") {
    if (!ok) throw Error{why};
}

Json parse(const Text& raw) {
    require(raw.size() <= MaxFile + 1024 * 1024);
    size_t nodes = 0;
    return Json::parse(raw, [&](int depth, Json::parse_event_t, Json&) {
        require(depth <= 14 && ++nodes <= 500000);
        return true;
    });
}
Text field(const Json& object, const char* name, size_t max, bool empty = false) {
    const auto& value = object.at(name).get_ref<const Text&>();
    require(value.size() <= max && value.find('\0') == Text::npos &&
            (empty || value.find_first_not_of(" \r\n\t") != Text::npos));
    return value;
}
Text trim(const Text& s) {
    auto pos = s.find_first_not_of(" \r\n\t");
    return pos == Text::npos ? "" : s.substr(pos, s.find_last_not_of(" \r\n\t") - pos + 1);
}
constexpr auto alphabet = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789";
struct Profile {
    Text name, model, proxy;
    explicit Profile(const Json& j) : name(trim(field(j,"name",96))), model(trim(field(j,"model",128))),
                                      proxy(trim(field(j,"proxy",320,true))) {
        require(name.find_first_of("\r\n\t") == Text::npos, "账号名称不能换行");
        require(model.find_first_not_of(Text(alphabet)+"-_.:") == Text::npos, "请填写有效的模型 ID");
        if (proxy.empty()) return;
        constexpr auto help = "代理请填 http://主机:端口 或 socks5h://主机:端口，不含密码";
        require(proxy.rfind("http://",0)==0 || proxy.rfind("socks5h://",0)==0, help);
        auto start = proxy.find("//")+2, end = proxy.rfind(':');
        require(end > start, help);
        auto host = proxy.substr(start,end-start), port = proxy.substr(end+1);
        require(host.size()<=253 && host.find_first_not_of(Text(alphabet)+".-")==Text::npos &&
                host.front()!='.' && host.back()!='.' && host.find("..")==Text::npos, help);
        require(!port.empty() && port.size()<=5 && port.find_first_not_of("0123456789")==Text::npos &&
                std::stoi(port)>0 && std::stoi(port)<=65535, help);
    }
};
void checkKey(const Text& key) {
    require(!key.empty() && key.size() <= 4096 &&
            std::all_of(key.begin(),key.end(),[](unsigned char c){return c>=33 && c<=126;}),
            "请先为此账号填写有效的 API Key");
}
struct Db {
    std::unique_ptr<sqlite3,decltype(&sqlite3_close)> db{nullptr,sqlite3_close};
    explicit Db(const Text& path) {
        sqlite3* raw = nullptr;
        int rc = sqlite3_open_v2(path.c_str(), &raw, SQLITE_OPEN_READWRITE|SQLITE_OPEN_CREATE, nullptr);
        db.reset(raw);
        require(rc==SQLITE_OK,"无法打开本地数据库");
        sqlite3_busy_timeout(raw,3000);
        sqlite3_limit(raw,SQLITE_LIMIT_LENGTH,2*1024*1024);
        exec("PRAGMA foreign_keys=ON; PRAGMA trusted_schema=OFF;"
             "CREATE TABLE IF NOT EXISTS profiles(id TEXT PRIMARY KEY DEFAULT(lower(hex(randomblob(16)))),"
             "name TEXT UNIQUE NOT NULL,model TEXT NOT NULL,proxy TEXT NOT NULL,secret BLOB);"
             "CREATE TABLE IF NOT EXISTS chats(id TEXT PRIMARY KEY DEFAULT(lower(hex(randomblob(16)))),"
             "owner TEXT NOT NULL REFERENCES profiles(id) ON DELETE CASCADE,model TEXT NOT NULL,title TEXT NOT NULL);"
             "CREATE INDEX IF NOT EXISTS by_owner ON chats(owner);"
             "CREATE TABLE IF NOT EXISTS turns(id INTEGER PRIMARY KEY AUTOINCREMENT,"
             "chat TEXT NOT NULL REFERENCES chats(id) ON DELETE CASCADE,q TEXT NOT NULL,a TEXT NOT NULL);"
             "CREATE INDEX IF NOT EXISTS by_chat ON turns(chat,id);");
    }
    void exec(const char* sql) {
        require(sqlite3_exec(db.get(),sql,nullptr,nullptr,nullptr)==SQLITE_OK,"数据库操作失败，请检查存储空间");
    }
};
struct Query {
    std::unique_ptr<sqlite3_stmt,decltype(&sqlite3_finalize)> stmt{nullptr,sqlite3_finalize};
    Query(Db& d, const char* sql, std::initializer_list<Text> args = {}) {
        sqlite3_stmt* raw = nullptr;
        int rc = sqlite3_prepare_v2(d.db.get(),sql,-1,&raw,nullptr);
        stmt.reset(raw);
        require(rc==SQLITE_OK,"无法读取数据");
        int index = 1;
        for (auto& a:args)
            require(sqlite3_bind_text(raw,index++,a.data(),int(a.size()),SQLITE_TRANSIENT)==SQLITE_OK);
    }
    bool next() {
        int rc = sqlite3_step(stmt.get());
        require(rc==SQLITE_ROW || rc==SQLITE_DONE, "保存失败，请检查名称是否重复和剩余空间");
        return rc==SQLITE_ROW;
    }
    Text get(int i) {
        auto p = static_cast<const char*>(sqlite3_column_blob(stmt.get(),i));
        return p ? Text(p,sqlite3_column_bytes(stmt.get(),i)) : "";
    }
    Text one() {
        require(next(),"账号或对话不存在");
        return get(0);
    }
    void blob(int i,const Text& bytes) {
        require(!bytes.empty() && sqlite3_bind_blob(stmt.get(),i,bytes.data(),int(bytes.size()),SQLITE_TRANSIENT)==SQLITE_OK,
                "无法保护密钥");
    }
};
Text addProfile(Db& d, const Profile& p) {
    return Query(d,"INSERT INTO profiles(name,model,proxy) VALUES(?,?,?) RETURNING id",{p.name,p.model,p.proxy}).one();
}
Text addChat(Db& d, const Text& owner, const Text& model, const Text& title) {
    return Query(d,"INSERT INTO chats(owner,model,title) VALUES(?,?,?) RETURNING id",{owner,model,title}).one();
}
void addTurn(Db& d, const Text& chat, const Text& q, const Text& a) {
    Query(d,"INSERT INTO turns(chat,q,a) VALUES(?,?,?)",{chat,q,a}).next();
}
Json snapshot(Db& d, Text owner, const Text& chat, int page) {
    Json accounts=Json::array(), chats=Json::array(), messages=Json::array();
    Query rows(d,"SELECT id,name,model,proxy,secret IS NOT NULL FROM profiles ORDER BY rowid");
    while(rows.next()) {
        if(owner.empty()) owner=rows.get(0);
        accounts.push_back({{"id",rows.get(0)},{"name",rows.get(1)},{"model",rows.get(2)},
                            {"proxy",rows.get(3)},{"ready",rows.get(4)=="1"}});
    }
    if (!owner.empty()) Query(d,"SELECT id FROM profiles WHERE id=?",{owner}).one();
    Query list(d,"SELECT id,title,model FROM chats WHERE owner=? ORDER BY "
                 "(SELECT max(id) FROM turns WHERE chat=chats.id) DESC LIMIT 51 OFFSET ?",{owner,std::to_string(page*50)});
    while(list.next()) chats.push_back({{"id",list.get(0)},{"title",list.get(1)},{"model",list.get(2)}});
    bool more=chats.size()>50;
    if(more) chats.erase(50);
    Text model;
    if(!chat.empty()) {
        model=Query(d,"SELECT model FROM chats WHERE id=? AND owner=?",{chat,owner}).one();
        Query history(d,"SELECT q,a FROM turns WHERE chat=? ORDER BY id DESC LIMIT 50",{chat});
        size_t size=0;
        while(history.next()) {
            auto q=history.get(0), a=history.get(1);
            size+=q.size()+a.size();
            if(size>2*1024*1024) break;
            messages.push_back({{"q",q},{"a",a}});
        }
        std::reverse(messages.begin(),messages.end());
    }
    return {{"accounts",accounts},{"owner",owner},{"chat",chat},{"chats",chats},{"model",model},
            {"turns",messages},{"more",more},{"page",page}};
}
Json backup(Db& d) {
    Json accounts=Json::array();
    size_t cost=0;
    auto bound=[&](const Json& item){
        cost+=item.dump().size()+1;
        require(cost<=MaxFile,"备份超过 16 MiB，请先精简对话");
    };
    Query profiles(d,"SELECT id,name,model,proxy FROM profiles ORDER BY rowid");
    while(profiles.next()) {
        Json p={{"name",profiles.get(1)},{"model",profiles.get(2)},{"proxy",profiles.get(3)},{"chats",Json::array()}};
        bound(p);
        Query chats(d,"SELECT id,title,model FROM chats WHERE owner=? ORDER BY rowid",{profiles.get(0)});
        while(chats.next()){
            Json chat={{"title",chats.get(1)},{"model",chats.get(2)},{"turns",Json::array()}};
            bound(chat);
            Query turns(d,"SELECT q,a FROM turns WHERE chat=? ORDER BY id",{chats.get(0)});
            while(turns.next()){
                Json t={{"q",turns.get(0)},{"a",turns.get(1)}};
                bound(t);
                chat["turns"].push_back(std::move(t));
            }
            p["chats"].push_back(std::move(chat));
        }
        accounts.push_back(std::move(p));
    }
    require(accounts.size()<=256,"最多备份 256 个账号");
    Json result={{"format","my-grok-native"},{"version",1},{"accounts",std::move(accounts)}};
    require(result.dump().size()<=MaxFile,"备份超过 16 MiB");
    return result;
}
const Json& array(const Json& j,const char* name) {
    const Json& a=j.at(name);
    require(a.is_array());
    return a;
}
Text restore(Db& d,const Json& file) {
    require(file.size()==3 && file.at("format")=="my-grok-native" && file.at("version")==1,"无法识别备份版本");
    Text first;
    auto& profiles=array(file,"accounts");
    require(!profiles.empty(),"备份里没有账号");
    require(profiles.size()<=256,"单次最多导入 256 个账号");
    for(auto& p:profiles) {
        require(p.size()==4);
        Profile profile(p);
        auto original=profile.name;
        int suffix=1;
        while(Query(d,"SELECT 1 FROM profiles WHERE name=?",{profile.name}).next()) {
            auto tail=" ("+std::to_string(++suffix)+")";
            while(original.size()+tail.size()>96) {
                do {original.pop_back();} while(!original.empty() && (static_cast<unsigned char>(original.back())&0xc0)==0x80);
                if(!original.empty() && static_cast<unsigned char>(original.back())>=0xc0) original.pop_back();
            }
            profile.name=original+tail;
        }
        auto id=addProfile(d,profile);
        if(first.empty()) first=id;
        for(auto& c:array(p,"chats")){
            require(c.size()==3);
            auto model=field(c,"model",128);
            require(model.find_first_not_of(Text(alphabet)+"-_.:")==Text::npos);
            auto chat=addChat(d,id,model,field(c,"title",256));
            for(auto& t:array(c,"turns")){
                require(t.size()==2);
                addTurn(d,chat,field(t,"q",65536),field(t,"a",1024*1024));
            }
        }
    }
    return first;
}
class Stream {
    Text pending,data;
    Sink emit;
    size_t bytes=0;
    void event() {
        if(data.empty()) return;
        if(data=="[DONE]") {data.clear();return;}
        Json j=parse(data);
        data.clear();
        auto type=j.value("type","");
        if(type=="error" || type=="response.failed" || type=="response.incomplete")
            throw Error{"响应未完成，请检查模型或额度后重试"};
        if(type=="response.completed") {done=true;return;}
        if(type=="response.output_text.delta"){
            require(!done);
            auto piece=field(j,"delta",1024*1024,true);
            require(answer.size()+piece.size()<=1024*1024,"回复过长");
            answer+=piece;
            emit(piece);
        }
    }
public:
    Text answer;
    bool done=false;
    explicit Stream(const Sink& out):emit(out){}
    void feed(const Text& part){
        bytes+=part.size();
        require(bytes<=MaxFile,"响应过大");
        pending+=part;
        size_t start=0,end;
        while((end=pending.find('\n',start))!=Text::npos){
            Text line=pending.substr(start,end-start);
            start=end+1;
            if(!line.empty() && line.back()=='\r') line.pop_back();
            if(line.empty()) event();
            else if(line.rfind("data:",0)==0) {
                if(!data.empty()) data+='\n';
                data+=line.substr(line[5]==' '?6:5);
            }
        }
        pending.erase(0,start);
        require(pending.size()+data.size()<=4*1024*1024,"响应事件过大");
    }
};
Text titleFor(const Text& q) {
    Text title=trim(q);
    auto n=std::min<size_t>(title.find_first_of("\r\n"),84);
    if(title.size()>n){
        while(n && (static_cast<unsigned char>(title[n])&0xc0)==0x80) --n;
        title.resize(n);
    }
    return title;
}
}

Json run(const Text& dbPath,const Text& command,const Vault& vault,const Sink& emit,
         const std::atomic_bool& cancel,const Transport& send) {
    try {
        Db d(dbPath);
        // A file is always a single JSON value. It cannot supply command fields.
        Json j;
        if(command.rfind("IMPORT\n",0)==0) {
            require(command.size()<=MaxFile+7);
            j={{"op","import"},{"backup",parse(command.substr(7))}};
        } else j=parse(command);
        Text op=field(j,"op",16), owner=j.value("owner",""), chat=j.value("chat","");
        int page=j.value("page",0);
        require(page>=0 && page<=100000 && owner.size()<=32 && chat.size()<=32);
        if(op=="export") {
            d.exec("BEGIN");
            auto file=backup(d);
            d.exec("COMMIT");
            return {{"backup",std::move(file)}};
        }
        if(op=="view") return snapshot(d,owner,chat,page);
        if(op=="send" || op=="models") {
            Request req;
            Text model;
            {
                Query p(d,"SELECT model,proxy,secret FROM profiles WHERE id=?",{owner});
                require(p.next(),"请先添加账号");
                model=p.get(0); req.proxy=p.get(1);
                require(!p.get(2).empty(),"请先为此账号填写 API Key");
                auto saved=vault(false,owner,p.get(2));
                if(saved.rfind("v1\n",0)==0) {
                    auto data=parse(saved.substr(3));
                    req.key=field(data,"key",4096);
                    if(data.at("proxy")==req.proxy) req.proxyAuth=field(data,"auth",512,true);
                } else req.key=saved;
                checkKey(req.key);
            }
            if(cancel) throw Error{"已停止"};
            if(op=="models") {
                req.models=true;
                Text body;
                send(req,[&](const Text& s){require(body.size()+s.size()<=2*1024*1024);body+=s;},cancel);
                auto result=parse(body);
                std::set<Text> ids;
                for(auto& m:array(result,"data")) ids.insert(field(m,"id",128));
                require(!ids.empty(),"没有可用模型");
                return {{"models",ids}};
            }
            auto q=field(j,"text",65536);
            Json input=Json::array();
            if(!chat.empty()) {
                model=Query(d,"SELECT model FROM chats WHERE id=? AND owner=?",{chat,owner}).one();
                Query history(d,"SELECT q,a FROM turns WHERE chat=? ORDER BY id DESC LIMIT 20",{chat});
                size_t total=0;
                while(history.next()){
                    auto user=history.get(0), reply=history.get(1);
                    total+=user.size()+reply.size();
                    if(total>256*1024) break;
                    input.push_back({{"role","assistant"},{"content",reply}});
                    input.push_back({{"role","user"},{"content",user}});
                }
                std::reverse(input.begin(),input.end());
            }
            input.push_back({{"role","user"},{"content",q}});
            req.body=Json{{"model",model},{"input",input},{"stream",true},{"store",false}}.dump();
            Stream stream(emit);
            send(req,[&](const Text& s){stream.feed(s);},cancel);
            if(cancel) throw Error{"已停止，输入已保留"};
            stream.feed("\n\n");
            require(stream.done && !trim(stream.answer).empty(),"响应不完整，未写入历史");
            d.exec("BEGIN IMMEDIATE");
            if(chat.empty()) chat=addChat(d,owner,model,titleFor(q));
            addTurn(d,chat,q,stream.answer);
        } else {
            d.exec("BEGIN IMMEDIATE");
            if(op=="save") {
                Profile p(j);
                auto key=trim(field(j,"key",4096,true));
                auto auth=j.value("auth","");
                require(auth.size()<=512 && std::all_of(auth.begin(),auth.end(),[](unsigned char c){
                    return c>=32 && c!=127;
                }),"代理认证格式无效");
                if(!auth.empty()) {
                    auto sep=auth.find(':');
                    require(!p.proxy.empty() && sep>0 && sep!=Text::npos && sep+1<auth.size(),
                            "请填写代理地址及 用户名:密码");
                }
                if(owner.empty()) owner=addProfile(d,p);
                else {
                    auto secret=Query(d,"SELECT secret FROM profiles WHERE id=?",{owner}).one();
                    if(!secret.empty() && (key.empty() || (auth.empty() && !j.value("clearAuth",false)))) {
                        auto saved=vault(false,owner,secret);
                        if(saved.rfind("v1\n",0)==0) {
                            auto data=parse(saved.substr(3));
                            if(key.empty()) key=field(data,"key",4096);
                            if(auth.empty() && !j.value("clearAuth",false) && data.at("proxy")==p.proxy)
                                auth=field(data,"auth",512,true);
                        } else if(key.empty()) key=saved;
                    }
                    Query(d,"UPDATE profiles SET name=?,model=?,proxy=? WHERE id=? RETURNING id",
                          {p.name,p.model,p.proxy,owner}).one();
                }
                if(!key.empty()) {
                    checkKey(key);
                    Query update(d,"UPDATE profiles SET secret=? WHERE id=?");
                    Json bundle={{"key",key},{"proxy",p.proxy},{"auth",auth}};
                    update.blob(1,vault(true,owner,"v1\n"+bundle.dump()));
                    require(sqlite3_bind_text(update.stmt.get(),2,owner.data(),int(owner.size()),SQLITE_TRANSIENT)==SQLITE_OK);
                    update.next();
                }
                chat.clear();
            } else if(op=="import") {
                require(j.at("backup").dump().size()<=MaxFile);
                owner=restore(d,j.at("backup")); chat.clear();
            } else if(op=="logout") {
                Query(d,"UPDATE profiles SET secret=NULL WHERE id=? RETURNING id",{owner}).one();
                chat.clear();
            } else if(op=="deleteChat") {
                Query(d,"DELETE FROM chats WHERE id=? AND owner=? RETURNING id",{chat,owner}).one();
                chat.clear();
            } else if(op=="deleteAccount") {
                Query(d,"DELETE FROM profiles WHERE id=? RETURNING id",{owner}).one();
                owner.clear(); chat.clear();
            } else throw Error{"未知操作"};
        }
        auto result=snapshot(d,owner,chat,0);
        d.exec("COMMIT");
        return result;
    } catch(const Error& e) {return {{"error",e.message}};}
      catch(const Json::exception&) {return {{"error","数据格式有误，未保存更改"}};}
      catch(...) {return {{"error","操作失败，请检查本机存储和密钥保护设置"}};}
}
}
