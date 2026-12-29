#pragma once
#include "engine.hpp"
#include "sqlite3.h"
#include <algorithm>
#include <memory>
#include <set>
#include <mbedtls/sha256.h>

namespace native {
namespace detail {
inline void require(bool ok, const char* why = "格式无效或数据超出限制") {
    if (!ok) throw Error{why};
}

inline Json parse(const Text& raw) {
    require(raw.size() <= MaxFile + 1024 * 1024);
    size_t nodes = 0;
    return Json::parse(raw, [&](int depth, Json::parse_event_t, Json&) {
        require(depth <= 14 && ++nodes <= 500000);
        return true;
    });
}
inline Text field(const Json& object, const char* name, size_t max, bool empty = false) {
    const auto& value = object.at(name).get_ref<const Text&>();
    require(value.size() <= max && value.find('\0') == Text::npos &&
            (empty || value.find_first_not_of(" \r\n\t") != Text::npos));
    return value;
}
inline Text trim(const Text& s) {
    auto pos = s.find_first_not_of(" \r\n\t");
    return pos == Text::npos ? "" : s.substr(pos, s.find_last_not_of(" \r\n\t") - pos + 1);
}
constexpr auto alphabet = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789";
inline Text proxyAddress(const Json& j) {
    auto proxy=trim(field(j,"proxy",320,true));
    if (proxy.empty()) return proxy;
    constexpr auto help = "代理请填 http://主机:端口 或 socks5h://主机:端口，不含密码";
    require(proxy.rfind("http://",0)==0 || proxy.rfind("socks5h://",0)==0, help);
    auto start = proxy.find("//")+2, end = proxy.rfind(':');
    require(end > start, help);
    auto host = proxy.substr(start,end-start), port = proxy.substr(end+1);
    require(host.size()<=253 && host.find_first_not_of(Text(alphabet)+".-")==Text::npos &&
            host.front()!='.' && host.back()!='.' && host.find("..")==Text::npos, help);
    require(!port.empty() && port.size()<=5 && port.find_first_not_of("0123456789")==Text::npos &&
            std::stoi(port)>0 && std::stoi(port)<=65535, help);
    return proxy;
}
inline Text routeName(const Text& proxy){
    return proxy.empty()?"直连":proxy.rfind("socks5h://",0)==0?"SOCKS5":"HTTP";
}
struct Profile {
    Text name, model, proxy;
    explicit Profile(const Json& j) : name(trim(field(j,"name",96))), model(trim(field(j,"model",128))),
                                      proxy(proxyAddress(j)) {
        require(name.find_first_of("\r\n\t") == Text::npos, "账号名称不能换行");
        require(model.find_first_not_of(Text(alphabet)+"-_.:") == Text::npos, "请填写有效的模型 ID");
    }
};
inline Text digestHex(const Text& value) {
    unsigned char bytes[32];
    require(mbedtls_sha256(reinterpret_cast<const unsigned char*>(value.data()),value.size(),bytes,0)==0,
            "无法计算凭据指纹");
    Text hash;
    hash.reserve(64);
    for(auto byte:bytes){
        hash+="0123456789abcdef"[byte>>4];
        hash+="0123456789abcdef"[byte&15];
    }
    return hash;
}
inline Text uniqueAccountName(Db& d,const Text& wanted) {
    Text name=wanted;
    int suffix=1;
    while(Query(d,"SELECT 1 FROM profiles WHERE name=?",{name}).next()){
        auto tail=" ("+std::to_string(++suffix)+")";
        while(name.size()+tail.size()>96){
            do {name.pop_back();} while(!name.empty() &&
                (static_cast<unsigned char>(name.back())&0xc0)==0x80);
            if(!name.empty() && static_cast<unsigned char>(name.back())>=0xc0) name.pop_back();
        }
        name=wanted+tail;
    }
    return name;
}
inline void checkKey(const Text& key) {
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
        sqlite3_limit(raw,SQLITE_LIMIT_LENGTH,path==":memory:"?2*1024*1024:MaxAttachments+4096);
        exec("PRAGMA foreign_keys=ON; PRAGMA trusted_schema=OFF;"
             "CREATE TABLE IF NOT EXISTS profiles(id TEXT PRIMARY KEY DEFAULT(lower(hex(randomblob(16)))),"
             "name TEXT UNIQUE NOT NULL,model TEXT NOT NULL,proxy TEXT NOT NULL,secret BLOB);"
             "CREATE TABLE IF NOT EXISTS dav_settings(slot INTEGER PRIMARY KEY CHECK(slot=1),url TEXT NOT NULL,user TEXT NOT NULL,secret BLOB NOT NULL);"
             "CREATE TABLE IF NOT EXISTS oauth_host(slot INTEGER PRIMARY KEY CHECK(slot=1),uri TEXT NOT NULL);"
             "CREATE TABLE IF NOT EXISTS chatgpt_profiles(owner TEXT PRIMARY KEY REFERENCES profiles(id) ON DELETE CASCADE,"
             "binding BLOB,session BLOB,enabled INTEGER NOT NULL DEFAULT 0);"
             "CREATE TABLE IF NOT EXISTS local_profiles(owner TEXT PRIMARY KEY REFERENCES profiles(id) ON DELETE CASCADE);"
             "CREATE TABLE IF NOT EXISTS web_profiles(owner TEXT PRIMARY KEY REFERENCES profiles(id) ON DELETE CASCADE);"
             "CREATE TABLE IF NOT EXISTS account_labels(owner TEXT PRIMARY KEY REFERENCES profiles(id) ON DELETE CASCADE,"
             "category TEXT NOT NULL DEFAULT '',tags TEXT NOT NULL DEFAULT '',note TEXT NOT NULL DEFAULT '',"
             "pinned INTEGER NOT NULL DEFAULT 0,recent INTEGER NOT NULL DEFAULT 0);"
             "CREATE TABLE IF NOT EXISTS active_account(slot INTEGER PRIMARY KEY CHECK(slot=1),"
             "owner TEXT NOT NULL REFERENCES profiles(id) ON DELETE CASCADE);"
             "CREATE TABLE IF NOT EXISTS favorites(owner TEXT NOT NULL REFERENCES profiles(id) ON DELETE CASCADE,"
             "model TEXT NOT NULL, PRIMARY KEY(owner,model));"
             "CREATE TABLE IF NOT EXISTS chats(id TEXT PRIMARY KEY DEFAULT(lower(hex(randomblob(16)))),"
             "owner TEXT NOT NULL REFERENCES profiles(id) ON DELETE CASCADE,model TEXT NOT NULL,title TEXT NOT NULL);"
             "CREATE TABLE IF NOT EXISTS chatgpt_history(chat TEXT PRIMARY KEY REFERENCES chats(id) ON DELETE CASCADE,"
             "source TEXT NOT NULL,revision TEXT NOT NULL);"
             "CREATE INDEX IF NOT EXISTS by_source ON chatgpt_history(source);"
             "CREATE INDEX IF NOT EXISTS by_owner ON chats(owner);"
             "CREATE TABLE IF NOT EXISTS web_links(chat TEXT PRIMARY KEY REFERENCES chats(id) ON DELETE CASCADE,link TEXT NOT NULL);"
             "CREATE TABLE IF NOT EXISTS folders(id TEXT PRIMARY KEY DEFAULT(lower(hex(randomblob(16)))),"
             "owner TEXT NOT NULL REFERENCES profiles(id) ON DELETE CASCADE,name TEXT NOT NULL COLLATE NOCASE,UNIQUE(owner,name));"
             "CREATE TABLE IF NOT EXISTS filed_chats(chat TEXT PRIMARY KEY REFERENCES chats(id) ON DELETE CASCADE,"
             "folder TEXT NOT NULL REFERENCES folders(id) ON DELETE CASCADE);"
             "CREATE INDEX IF NOT EXISTS by_folder ON filed_chats(folder);"
             "CREATE TABLE IF NOT EXISTS folder_selection(owner TEXT PRIMARY KEY REFERENCES profiles(id) ON DELETE CASCADE,"
             "folder TEXT REFERENCES folders(id) ON DELETE CASCADE);"
             "CREATE TABLE IF NOT EXISTS drafts(owner TEXT NOT NULL REFERENCES profiles(id) ON DELETE CASCADE,"
             "chat TEXT REFERENCES chats(id) ON DELETE CASCADE,body TEXT NOT NULL,fork TEXT NOT NULL,previous TEXT NOT NULL,reply TEXT NOT NULL DEFAULT '');"
             "CREATE UNIQUE INDEX IF NOT EXISTS draft_slot ON drafts(owner,ifnull(chat,''));"
             "CREATE INDEX IF NOT EXISTS draft_chat ON drafts(chat);"
             "CREATE TABLE IF NOT EXISTS profile_context(owner TEXT PRIMARY KEY NOT NULL REFERENCES profiles(id) ON DELETE CASCADE,"
             "prompt TEXT NOT NULL,rounds INTEGER NOT NULL,review INTEGER NOT NULL);"
             "CREATE TABLE IF NOT EXISTS chat_context(chat TEXT PRIMARY KEY NOT NULL REFERENCES chats(id) ON DELETE CASCADE,"
             "prompt TEXT NOT NULL,rounds INTEGER NOT NULL,review INTEGER NOT NULL);"
             "CREATE TABLE IF NOT EXISTS pinned_chats(chat TEXT PRIMARY KEY NOT NULL REFERENCES chats(id) ON DELETE CASCADE);"
             "CREATE TABLE IF NOT EXISTS turns(id INTEGER PRIMARY KEY AUTOINCREMENT,"
             "chat TEXT NOT NULL REFERENCES chats(id) ON DELETE CASCADE,q TEXT NOT NULL,a TEXT NOT NULL);"
             "CREATE INDEX IF NOT EXISTS by_chat ON turns(chat,id);"
             "CREATE TABLE IF NOT EXISTS message_marks(id INTEGER PRIMARY KEY AUTOINCREMENT,"
             "turn INTEGER NOT NULL REFERENCES turns(id) ON DELETE CASCADE,"
             "side TEXT NOT NULL CHECK(side IN ('q','a')),UNIQUE(turn,side));"
             "CREATE TABLE IF NOT EXISTS preferences(owner TEXT PRIMARY KEY REFERENCES profiles(id) ON DELETE CASCADE,"
             "settings TEXT NOT NULL);"
             "CREATE TABLE IF NOT EXISTS manual_scroll(owner TEXT PRIMARY KEY REFERENCES profiles(id) ON DELETE CASCADE);"
             "CREATE TABLE IF NOT EXISTS daily_usage(owner TEXT NOT NULL REFERENCES profiles(id) ON DELETE CASCADE,"
             "day TEXT NOT NULL,model TEXT NOT NULL,replies INTEGER NOT NULL,"
             "totals INTEGER NOT NULL,tokens INTEGER NOT NULL,inputs INTEGER NOT NULL,prompt INTEGER NOT NULL,"
             "outputs INTEGER NOT NULL,completion INTEGER NOT NULL,PRIMARY KEY(owner,day,model)) WITHOUT ROWID;"
             "CREATE TABLE IF NOT EXISTS turn_info(turn INTEGER PRIMARY KEY REFERENCES turns(id) ON DELETE CASCADE,"
             "info TEXT NOT NULL);"
             "CREATE TABLE IF NOT EXISTS variants(turn INTEGER NOT NULL REFERENCES turns(id) ON DELETE CASCADE,"
             "side TEXT NOT NULL,pos INTEGER NOT NULL,active INTEGER NOT NULL,body TEXT NOT NULL,PRIMARY KEY(turn,side,pos));"
             "CREATE TABLE IF NOT EXISTS recovered(turn INTEGER NOT NULL,side TEXT NOT NULL,pos INTEGER NOT NULL,"
             "num INTEGER NOT NULL,name TEXT NOT NULL,content BLOB,PRIMARY KEY(turn,side,pos,num),"
             "FOREIGN KEY(turn,side,pos) REFERENCES variants(turn,side,pos) ON DELETE CASCADE);");
        // Upgrade 0.20.0 and older databases without replacing existing question drafts.
        auto hasReply=[&](){
            return sqlite3_table_column_metadata(raw,"main","drafts","reply",nullptr,nullptr,nullptr,nullptr,nullptr)==SQLITE_OK;
        };
        if(!hasReply()){
            exec("BEGIN IMMEDIATE");
            if(!hasReply()) exec("ALTER TABLE drafts ADD COLUMN reply TEXT NOT NULL DEFAULT ''");
            exec("COMMIT");
        }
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

inline bool chatGPT(Db& d,const Text& owner){
    return Query(d,"SELECT 1 FROM chatgpt_profiles WHERE owner=?",{owner}).next();
}
inline bool localProfile(Db& d,const Text& owner){
    return Query(d,"SELECT 1 FROM local_profiles WHERE owner=?",{owner}).next();
}
// Only private conversation paths. Never retain queries, fragments, or arbitrary URLs.
inline bool conversationUrl(const Text& url){
    constexpr char prefix[]="https://grok.com/c/";
    constexpr size_t start=sizeof(prefix)-1;
    if(url.size()!=start+36 || url.rfind(prefix,0)!=0) return false;
    for(size_t n=0;n<36;++n){
        auto c=url[start+n];
        if(n==8 || n==13 || n==18 || n==23){if(c!='-') return false;}
        else if(!((c>='a' && c<='f') || (c>='A' && c<='F') || (c>='0' && c<='9'))) return false;
    }
    return true;
}
inline bool webProfile(Db& d,const Text& owner){
    return Query(d,"SELECT 1 FROM web_profiles WHERE owner=?",{owner}).next();
}
inline Text modelId(const Json& j) {
    auto id=trim(field(j,"model",128));
    require(id.find_first_not_of(Text(alphabet)+"-_.:")==Text::npos,"模型 ID 无效");
    return id;
}
void countReply(Db&,const Text& owner,const Text& model,const Json& info);
Json usageReport(Db&,const Text& owner,int page,const Json&);
Text addChat(Db&,const Text&,const Text&,const Text&);
Text addTurn(Db&,const Text&,const Text&,const Text&,const Json& info=Json::object());
void storeDraft(Db&,const Text& owner,const Text& chat,const Json&);
Json loadDraft(Db&,const Text& owner,const Text& chat);
void consumeDraft(Db&,const Text& owner,const Text& chat,const Text& fork,const Text& submitted,const Text& answer="");
Json defaultPreferences();
Json preferences(Db&,const Text& owner);
void savePreferences(Db&,const Text& owner,const Json& value);
Json messageIndex(Db&,const Text& owner,const Text& chat,int page,const Json&);
Json jumpTurn(Db&,const Text& owner,const Text& chat,int page,const Json&);
Json markMessage(Db&,const Text& owner,const Text& chat,const Json&);
Json findTurn(Db&,const Text& owner,const Text& chat,int page,const Json&);
void removeTurn(Db&,const Text& owner,const Text& chat,const Json&);
Json quoteTurn(Db&,const Text& owner,const Text& chat,const Json&);
Json snapshot(Db&,Text,const Text&,int,const Text& search="",const Text& before="");
Json favoriteModels(Db&,const Text&);
Text transcript(Db&,const Text& owner,const Text& chat);
Json encryptBackup(const Json&,const Text&);
Json decryptBackup(const Json&,const Text&);
}
}
