#include "internal.hpp"
#include <mbedtls/sha256.h>
#include <miniz.h>
#include <cstdlib>
#include <exception>

namespace native {
namespace {
using namespace detail;
constexpr size_t MiB=1024*1024, MaxJSON=256*MiB, MaxThread=8*MiB;
constexpr char invalid[]="无法识别 ChatGPT 导出文件，请选择官方 ZIP 或 conversations JSON";
using Turns=std::vector<std::pair<Text,Text>>;

Text digest(const Text& value){
    unsigned char hash[32];
    require(mbedtls_sha256(reinterpret_cast<const unsigned char*>(value.data()),value.size(),hash,0)==0);
    Text result;
    constexpr char digits[]="0123456789abcdef";
    for(auto byte:hash){result+=digits[byte>>4];result+=digits[byte&15];}
    return result;
}
Text visibleText(const Json& message){
    if(message.contains("recipient") && !message.at("recipient").is_null() && message.at("recipient")!="all") return {};
    if(message.contains("metadata")){
        auto& meta=message.at("metadata");
        for(auto key:{"is_visually_hidden_from_conversation","is_hidden"}){
            if(meta.contains(key) && meta.at(key)!=false && !meta.at(key).is_null()) return {};
        }
    }
    const auto& content=message.at("content");
    auto kind=content.value("content_type","");
    if((kind!="text" && kind!="multimodal_text") || !content.contains("parts") || !content.at("parts").is_array()) return {};
    Text text;
    for(const auto& part:content.at("parts")){
        if(!part.is_string()) continue; // Never follow file pointers or import tool payloads.
        if(!text.empty()) text+='\n';
        text+=part.get_ref<const Text&>();
    }
    if(text.find('\0')!=Text::npos || trim(text).empty()) return {};
    return text;
}
Turns readBranch(const Json& entry){
    const auto& nodes=entry.at("mapping");
    require(nodes.is_object() && nodes.size()<=30000);
    Text cursor=field(entry,"current_node",256);
    std::vector<const Json*> path;
    // A valid parent chain can never be longer than the mapping, even with a null root.
    while(!cursor.empty()){
        require(path.size()<nodes.size());
        const auto& node=nodes.at(cursor);
        path.push_back(&node);
        if(!node.contains("parent") || node.at("parent").is_null() || node.at("parent")=="") break;
        cursor=field(node,"parent",256);
    }
    Turns turns;
    Text question,answer;
    auto finish=[&]{
        if(!question.empty() && !answer.empty()){
            require(question.size()<=65536 && answer.size()<=MiB);
            turns.emplace_back(std::move(question),std::move(answer));
        }
        question.clear();answer.clear();
    };
    for(auto i=path.rbegin();i!=path.rend();++i){
        const auto& node=**i;
        if(!node.contains("message") || node.at("message").is_null()) continue;
        const auto& msg=node.at("message");
        const auto& role=msg.at("author").at("role");
        if(role=="user"){
            finish();
            question=visibleText(msg);
        }else if(role=="assistant" && !question.empty()){
            if(msg.contains("status") && !msg.at("status").is_null() && msg.at("status")!="finished_successfully") continue;
            auto text=visibleText(msg);
            if(text.empty()) continue;
            if(!answer.empty()) answer+="\n\n";
            answer+=text;
        }
    }
    finish();
    return turns;
}
Text title(const Json& entry,bool conflict){
    Text text;
    if(entry.contains("title") && entry.at("title").is_string()) text=entry.at("title").get<Text>();
    for(auto& c:text) if((unsigned char)c<32 || c==127) c=' ';
    text=trim(text);
    if(text.empty()) text="ChatGPT 对话";
    if(conflict) text="官网分支 · "+text;
    if(text.size()>256){
        size_t n=256;
        while((text[n]&0xc0)==0x80) --n;
        text.resize(n);
    }
    return text;
}

struct Sync {
    Db& d;
    const Text& owner;
    const std::atomic_bool& cancel;
    Text model;
    size_t added=0,updated=0,branches=0,unchanged=0,skipped=0,rounds=0,entries=0,recognized=0;
    std::set<Text> seen;
    void check() const {require(!cancel,"已取消同步，未更改历史");}
    void merge(const Text& source,const Json& entry,const Turns& incoming){
        Query candidates(d,"SELECT c.id,h.revision,EXISTS(SELECT 1 FROM drafts WHERE chat=c.id) "
                           "FROM chatgpt_history h JOIN chats c ON h.chat=c.id WHERE c.owner=? AND h.source=?",
                           {owner,source});
        auto revision=digest(Json(incoming).dump());
        Text target;
        size_t prefix=0;
        bool exists=false;
        while(candidates.next()){
            check();
            exists=true;
            if(candidates.get(1)==revision){++unchanged;return;}
            Query rows(d,"SELECT q,a FROM turns WHERE chat=? ORDER BY id",{candidates.get(0)});
            size_t i=0;
            bool match=true;
            while(rows.next()){
                if(i==incoming.size()) break;
                if(rows.get(0)!=incoming[i].first || rows.get(1)!=incoming[i].second){match=false;break;}
                ++i;
            }
            if(!match) continue;
            // A repeated or older export must not remove locally appended rounds.
            if(i==incoming.size()){++unchanged;return;}
            if(i>prefix && candidates.get(2)=="0"){target=candidates.get(0);prefix=i;}
        }
        if(target.empty()){
            target=addChat(d,owner,model,title(entry,exists));
            if(exists) ++branches; else ++added;
        }else ++updated;
        for(size_t i=prefix;i<incoming.size();++i){
            check();
            addTurn(d,target,incoming[i].first,incoming[i].second);
            ++rounds;
        }
        Query(d,"INSERT INTO chatgpt_history(chat,source,revision) VALUES(?,?,?) "
                "ON CONFLICT(chat) DO UPDATE SET revision=excluded.revision",{target,source,revision}).next();
    }
    void record(const Text& bytes){
        check();
        require(++entries<=50000,"单次最多处理 50000 条对话");
        if(bytes.empty()){++skipped;return;}
        size_t count=0;
        auto entry=Json::parse(bytes,[&](int depth,Json::parse_event_t,Json&){
            require(depth<=64 && ++count<=600000,"单条对话结构超出限制");
            return true;
        });
        Text source;
        Turns turns;
        try{
            if(!entry.contains("mapping") || !entry.contains("current_node")){++skipped;return;}
            source=digest(field(entry,entry.contains("conversation_id") && !entry.at("conversation_id").is_null()?
                                "conversation_id":"id",256));
            ++recognized;
            turns=readBranch(entry);
        }catch(const Json::exception&){++skipped;return;}
         catch(const Error&){++skipped;return;}
        if(turns.empty() || !seen.insert(source).second){++skipped;return;}
        merge(source,entry,turns);
    }
};

// Split only the top-level array. All JSON values are decoded by nlohmann/json.
// An oversize conversation is drained without keeping its contents in memory.
struct Reader {
    Sync& sync;
    enum Phase { Start, First, Next, Object, Separator, End } phase=Start;
    bool quoted=false,escaped=false,large=false;
    size_t depth=0,n=0,bom=0;
    Text item;
    std::exception_ptr error;
    void feed(const char* data,size_t size){
        sync.check();
        n+=size;
        require(n<=MaxJSON,"对话数据超过 256 MiB");
        for(size_t i=0;i<size;++i){
            auto c=data[i];
            if(phase==Object){
                if(item.size()==MaxThread){large=true;item.clear();}
                if(!large) item+=c;
                if(quoted){
                    if(escaped) escaped=false;
                    else if(c=='\\') escaped=true;
                    else if(c=='"') quoted=false;
                }else if(c=='"') quoted=true;
                else if(c=='{') ++depth;
                else if(c=='}' && --depth==0){
                    sync.record(item);
                    item.clear();large=false;phase=Separator;
                }
                continue;
            }
            if(phase==Start && (bom || (unsigned char)c==0xef)){
                require(c=="\xef\xbb\xbf"[bom++],invalid);
                if(bom==3) bom=0;
                continue;
            }
            if(c==' ' || c=='\r' || c=='\n' || c=='\t') continue;
            if(phase==Start && c=='[') phase=First;
            else if((phase==First || phase==Next) && c=='{'){phase=Object;depth=1;item="{";}
            else if(phase==Separator && c==',') phase=Next;
            else if((phase==First || phase==Separator) && c==']') phase=End;
            else throw Error{invalid};
        }
    }
    void finish(){
        if(error) std::rethrow_exception(error);
        require(phase==End,"ChatGPT 历史文件不完整，未保存更改");
    }
    static size_t write(void* context,mz_uint64 offset,const void* data,size_t size) noexcept {
        auto& self=*static_cast<Reader*>(context);
        try{
            require(offset==self.n);
            self.feed(static_cast<const char*>(data),size);
            return size;
        }catch(...){self.error=std::current_exception();return 0;}
    }
};
bool isHistory(const Text& name){
    constexpr size_t prefix=13; // conversations
    if(name=="conversations.json") return true;
    if(name.size()<prefix+7 || name.size()>prefix+14 || name.rfind("conversations",0)!=0 ||
       (name[prefix]!='-' && name[prefix]!='_') || name.compare(name.size()-5,5,".json")) return false;
    return name.find_first_not_of("0123456789",prefix+1)==name.size()-5;
}
struct Zip {
    mz_zip_archive zip{};
    ~Zip(){mz_zip_reader_end(&zip);}
    void load(FILE* file,size_t length,Sync& sync){
        // Bound individual allocations before miniz reads the central directory.
        zip.m_pAlloc=[](void*,size_t count,size_t size)->void*{
            return count && size<=32*MiB/count?std::malloc(count*size):nullptr;
        };
        zip.m_pRealloc=[](void*,void* p,size_t count,size_t size)->void*{
            return count && size<=32*MiB/count?std::realloc(p,count*size):nullptr;
        };
        zip.m_pFree=[](void*,void* p){std::free(p);};
        require(mz_zip_reader_init_cfile(&zip,file,length,0),invalid);
        auto count=mz_zip_reader_get_num_files(&zip);
        require(count<=100000,"压缩包文件过多，请单独选择对话 JSON");
        size_t remaining=MaxJSON;
        std::set<Text> names;
        for(mz_uint i=0;i<count;++i){
            sync.check();
            mz_zip_archive_file_stat info{};
            require(mz_zip_reader_file_stat(&zip,i,&info),invalid);
            Text name=info.m_filename;
            if(!isHistory(name) || mz_zip_reader_get_filename(&zip,i,nullptr,0)!=name.size()+1) continue;
            require(names.insert(name).second && !info.m_is_encrypted && !info.m_is_directory,invalid);
            require(info.m_uncomp_size<=remaining,"对话合计超过 256 MiB，请分别选择编号 JSON");
            remaining-=size_t(info.m_uncomp_size);
            Reader reader{sync};
            auto ok=mz_zip_reader_extract_to_callback(&zip,i,Reader::write,&reader,0);
            reader.finish();
            require(ok && reader.n==info.m_uncomp_size,"压缩包校验失败，未保存更改");
        }
        require(!names.empty(),invalid);
    }
};
}

Json syncChatGPT(const Text& path,const Text& owner,const Text& chat,FILE* file,const std::atomic_bool& cancel){
    using namespace detail;
    try{
        require(file && !std::fseek(file,0,SEEK_END),"请选择已下载到本机的 ZIP 或 JSON 文件");
        auto length=std::ftell(file);
        require(length>0 && length<=1024*1024*1024,"文件为空或超过 1 GiB，请单独选择对话 JSON");
        require(!std::fseek(file,0,SEEK_SET));
        char header[2];
        require(std::fread(header,1,2,file)==2 && !std::fseek(file,0,SEEK_SET),invalid);
        Db d(path);
        d.exec("BEGIN IMMEDIATE");
        require(chatGPT(d,owner),"请先切换到目标 ChatGPT 账号");
        Sync sync{d,owner,cancel,Query(d,"SELECT model FROM profiles WHERE id=?",{owner}).one()};
        sync.check();
        if(header[0]=='P' && header[1]=='K'){
            Zip archive;
            archive.load(file,size_t(length),sync);
        }else{
            require(size_t(length)<=MaxJSON,"对话文件超过 256 MiB");
            Reader reader{sync};
            char buf[32768];
            while(auto n=std::fread(buf,1,sizeof(buf),file)) reader.feed(buf,n);
            require(!std::ferror(file) && reader.n==size_t(length),"无法读完所选文件");
            reader.finish();
        }
        require(sync.recognized>0 || sync.entries==0,invalid);
        sync.check();
        if(sync.added || sync.updated || sync.branches)
            Query(d,"DELETE FROM folder_selection WHERE owner=?",{owner}).next();
        auto result=snapshot(d,owner,chat,0);
        result["sync"]={{"added",sync.added},{"updated",sync.updated},{"branches",sync.branches},
                        {"unchanged",sync.unchanged},{"skipped",sync.skipped},{"rounds",sync.rounds}};
        result["summary"]="新增 "+std::to_string(sync.added)+" 条对话，更新 "+std::to_string(sync.updated)+
            " 条，另存分支 "+std::to_string(sync.branches)+" 条。\n共写入 "+std::to_string(sync.rounds)+
            " 轮问答，未变化 "+std::to_string(sync.unchanged)+" 条，跳过 "+std::to_string(sync.skipped)+" 条。";
        sync.check();
        d.exec("COMMIT");
        return result;
    }catch(const Error& e){return {{"error",e.message}};}
     catch(const Json::exception&){return {{"error","ChatGPT 历史 JSON 损坏，未保存更改"}};}
     catch(...){return {{"error","同步失败，请检查本机存储和导出文件"}};}
}
}
