#include "versions.hpp"
#include <mbedtls/base64.h>

namespace native::detail {
namespace {
Text indexOf(const Json& j,const char* key,size_t limit) {
    const auto& n=j.at(key);
    require(n.is_number_integer() && n.get<uint64_t>()<limit,"版本或附件序号无效");
    return std::to_string(n.get<uint64_t>());
}
struct Selection {
    Text turn,side,pos;
    Selection(Db& d,const Json& j):turn(field(j,"turn",20)),side(field(j,"side",1)),pos(indexOf(j,"index",256)){
        require(side=="q" || side=="a");
        Query(d,"SELECT t.id FROM turns t JOIN chats c ON c.id=t.chat WHERE t.id=? AND c.id=? AND c.owner=?",
              {turn,field(j,"chat",32),field(j,"owner",32)}).one();
    }
};
Text decodeFile(const Text& encoded,size_t remaining){
    require(!encoded.empty() && encoded.size()%4==0 && encoded.size()/4*3<=remaining+2,"恢复附件合计不能超过 8 MiB");
    Text data(encoded.size()/4*3,'\0');
    size_t n=0;
    require(mbedtls_base64_decode(reinterpret_cast<unsigned char*>(data.data()),data.size(),&n,
            reinterpret_cast<const unsigned char*>(encoded.data()),encoded.size())==0 && n && n<=remaining);
    data.resize(n);
    return data;
}
}
Text ImportStats::summary() const {
    Text s="已追加导入。使用 API 账号前请核对代理并补填密钥。本机模型需自行启动服务。";
    if(marks) s+=" 消息收藏 "+std::to_string(marks)+" 条。";
    if(versions) s+=" 其他版本 "+std::to_string(versions)+" 条。";
    if(restored) s+=" 已恢复 "+std::to_string(restored)+" 个附件。";
    if(omitted) s+=" 仅保留名称 "+std::to_string(omitted)+" 个。";
    if(skippedFolders) s+=" 未恢复 "+std::to_string(skippedFolders)+" 个文件夹，相关对话保留在未分类中。";
    if(skipped) s+=" 跳过 "+std::to_string(skipped)+" 条无可迁移内容或无法配对的消息。";
    return s;
}
// Only archive labels with a known extension can become suggested save names.
// The original path is never stored or opened.
bool supportedName(const Text& name){
    if(name.empty() || name.size()>180 || name.front()=='.' || name.front()==' ' ||
       name.find_first_of("/\\:*?\"<>|")!=Text::npos) return false;
    for(unsigned char c:name) if(c<32 || c==127) return false;
    for(auto marker:{"\xe2\x80\xaa","\xe2\x80\xab","\xe2\x80\xac","\xe2\x80\xad","\xe2\x80\xae",
                     "\xe2\x81\xa6","\xe2\x81\xa7","\xe2\x81\xa8","\xe2\x81\xa9"})
        if(name.find(marker)!=Text::npos) return false;
    auto dot=name.rfind('.');
    if(dot==Text::npos) return false;
    auto ext=name.substr(dot+1);
    for(char& c:ext) if(c>='A' && c<='Z') c=char(c+32);
    static const std::set<Text> allowed={"jpg","jpeg","png","gif","webp","bmp","avif","heic","heif",
        "mp3","aac","m4a","ogg","wav","flac","opus","mp4","mov","mkv","webm",
        "pdf","docx","xlsx","pptx","txt","md","csv","json","log","xml","yaml","yml","cpp","h","c","kt","java"};
    return allowed.count(ext)>0;
}
void restoreVersions(Db& d,const Text& turn,const Json& entry,ImportStats& stats){
    if(!entry.contains("versions")) return;
    const auto& versions=entry.at("versions");
    require(!entry.contains("info") && versions.is_object() && !versions.empty() && versions.size()<=2);
    for(auto it=versions.begin();it!=versions.end();++it){
        auto side=it.key();
        require(side=="q" || side=="a");
        const auto& items=it->at("items");
        require(it->size()==2 && items.is_array() && !items.empty() && items.size()<=256);
        auto selected=indexOf(*it,"selected",items.size());
        stats.versions+=items.size()-1;
        for(size_t i=0;i<items.size();++i){
            auto pos=std::to_string(i);
            auto& item=items[i];
            auto active=pos==selected;
            require(item.is_object() && item.size()==size_t(!active)+size_t(item.contains("files")));
            auto body=active?entry.at(side).get<Text>():field(item,"text",side=="q"?65536:1024*1024);
            Query(d,"INSERT INTO variants(turn,side,pos,active,body) VALUES(?,?,?,?,?)",
                  {turn,side,pos,active?"1":"0",body}).next();
            if(!item.contains("files")) continue;
            auto& files=item.at("files");
            require(files.is_array() && !files.empty() && files.size()<=32);
            for(size_t n=0;n<files.size();++n){
                const auto& file=files[n];
                auto name=field(file,"name",180);
                require(file.size()==(file.contains("data")?2:1) && supportedName(name),"附件名称或类型无效");
                Query save(d,"INSERT INTO recovered(turn,side,pos,num,name,content) VALUES(?,?,?,?,?,?)",
                           {turn,side,pos,std::to_string(n),name});
                if(stats.originals && file.contains("data")){
                    auto data=decodeFile(file.at("data").get_ref<const Text&>(),MaxAttachments-stats.bytes);
                    stats.bytes+=data.size();
                    save.blob(6,data);
                    ++stats.restored;
                }else ++stats.omitted;
                save.next();
            }
        }
    }
}
void exportVersions(Db& d,const Text& turn,Json& entry,bool originals,size_t& bytes){
    Query rows(d,"SELECT side,pos,active,body FROM variants WHERE turn=? ORDER BY side,pos",{turn});
    while(rows.next()){
        auto side=rows.get(0),pos=rows.get(1);
        auto& group=entry["versions"][side];
        Json item=Json::object();
        if(rows.get(2)=="1") group["selected"]=std::stoi(pos);
        else item["text"]=rows.get(3);
        Query files(d,"SELECT name,CASE WHEN ?='1' THEN content END FROM recovered WHERE turn=? AND side=? AND pos=? ORDER BY num",
                    {originals?"1":"0",turn,side,pos});
        while(files.next()){
            Json file={{"name",files.get(0)}};
            auto data=files.get(1);
            if(!data.empty()){
                bytes+=data.size();
                require(bytes<=MaxAttachments,"附件合计超过 8 MiB，请分对话导出或取消包含附件");
                file["data"]=encodeFile(data);
            }
            item["files"].push_back(std::move(file));
        }
        group["items"].push_back(std::move(item));
    }
}
void describeVersions(Db& d,const Text& turn,Json& entry){
    Query rows(d,"SELECT side,max(CASE WHEN active THEN pos END),count(*) FROM variants WHERE turn=? GROUP BY side",{turn});
    while(rows.next()){
        auto side=rows.get(0),pos=rows.get(1);
        auto& v=entry["versions"][side];
        v={{"selected",std::stoi(pos)},{"count",std::stoi(rows.get(2))}};
        Query files(d,"SELECT name,content IS NOT NULL FROM recovered WHERE turn=? AND side=? AND pos=? ORDER BY num",
                    {turn,side,pos});
        while(files.next()) v["files"].push_back({{"name",files.get(0)},{"available",files.get(1)=="1"}});
    }
}
void copyVersions(Db& d,const Text& from,const Text& to){
    Query(d,"INSERT INTO variants SELECT ?,side,pos,active,body FROM variants WHERE turn=?",{to,from}).next();
    Query(d,"INSERT INTO recovered SELECT ?,side,pos,num,name,content FROM recovered WHERE turn=?",{to,from}).next();
}
void selectVersion(Db& d,const Json& j){
    Selection s(d,j);
    auto body=Query(d,"SELECT body FROM variants WHERE turn=? AND side=? AND pos=?",{s.turn,s.side,s.pos}).one();
    Query(d,"UPDATE variants SET active=(pos=?) WHERE turn=? AND side=?",{s.pos,s.turn,s.side}).next();
    Query(d,s.side=="q"?"UPDATE turns SET q=? WHERE id=?":"UPDATE turns SET a=? WHERE id=?",{body,s.turn}).next();
}
Text recoveredFile(Db& d,const Json& j){
    Selection s(d,j);
    return Query(d,"SELECT content FROM recovered JOIN variants USING(turn,side,pos) "
                   "WHERE turn=? AND side=? AND pos=? AND active=1 AND num=? AND content IS NOT NULL",
                 {s.turn,s.side,s.pos,indexOf(j,"file",32)}).one();
}
}
