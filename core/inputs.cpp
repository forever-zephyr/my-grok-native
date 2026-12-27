#include "inputs.hpp"
#include "internal.hpp"
#include <mbedtls/base64.h>

namespace native::detail {
namespace {
const std::set<Text> tools={"web_search","x_search","code_interpreter"};
void checkName(const Text& name){
    require(!name.empty() && name.size()<=240 && name.find_first_of("/\\:\r\n\t") == Text::npos &&
            name.find('\0')==Text::npos,"附件文件名无效，请重命名");
}
Text kind(const Text& name,const Text& bytes){
    checkName(name);
    auto pos=name.rfind('.');
    require(pos!=Text::npos && pos>0,"请选择有扩展名的附件");
    auto ext=name.substr(pos+1);
    for(char& c:ext) if(c>='A' && c<='Z') c=char(c+32);
    constexpr auto mismatch="附件内容与扩展名不符";
    if(ext=="jpg" || ext=="jpeg"){
        require(bytes.size()>10 && bytes.compare(0,3,"\xff\xd8\xff")==0,mismatch);
        return "image/jpeg";
    }
    if(ext=="png"){
        require(bytes.size()>24 && bytes.compare(0,8,"\x89PNG\r\n\x1a\n")==0,mismatch);
        return "image/png";
    }
    if(ext=="webp"){
        require(bytes.size()>16 && bytes.compare(0,4,"RIFF")==0 && bytes.compare(8,4,"WEBP")==0,mismatch);
        return "image/webp";
    }
    if(ext=="pdf"){
        require(bytes.rfind("%PDF-",0)==0,mismatch);
        return "application/pdf";
    }
    if(ext=="docx" || ext=="xlsx" || ext=="pptx"){
        require(bytes.rfind("PK\x03\x04",0)==0,mismatch);
        return "application/vnd.openxmlformats-officedocument."+Text(ext=="docx"?"wordprocessingml.document":
            ext=="xlsx"?"spreadsheetml.sheet":"presentationml.presentation");
    }
    static const std::set<Text> text={"txt","md","csv","json","log","xml","html","yaml","yml","py","cpp","h","c","js","ts","kt","java"};
    require(text.count(ext)!=0,"仅支持 JPEG、PNG、WebP、PDF、Office Open XML 和 UTF-8 文本");
    require(bytes.size()<=256*1024 && bytes.find('\0')==Text::npos,"文本须为 UTF-8，最大 256 KiB");
    try { (void)Json(bytes).dump(); } catch(const Json::exception&) {throw Error{"请将文本转换为 UTF-8"};}
    return "text/plain";
}
Text base64(const Text& bytes){
    Text out((bytes.size()+2)/3*4+1,'\0');
    size_t n=0;
    require(mbedtls_base64_encode(reinterpret_cast<unsigned char*>(out.data()),out.size(),&n,
        reinterpret_cast<const unsigned char*>(bytes.data()),bytes.size())==0);
    out.resize(n);
    return out;
}
bool validUrl(const Text& s){
    return s.size()>8 && s.size()<=2048 && s.rfind("https://",0)==0 &&
        s.find_first_of(" \r\n\t\\")==Text::npos && s.find('\0')==Text::npos;
}
void source(Json& info,const Json& item){
    if(!item.contains("type") || item["type"]!="url_citation" ||
       !item.contains("url") || !item["url"].is_string()) return;
    const auto& url=item["url"].get_ref<const Text&>();
    if(!validUrl(url)) return;
    auto& sources=info["sources"];
    if(sources.size()>=16) return;
    for(auto& s:sources) if(s["url"]==url) return;
    Text title;
    if(item.contains("title") && item["title"].is_string()) title=item["title"].get<Text>();
    if(title.size()>512 || title.find_first_of("\r\n\t")!=Text::npos || title.find('\0')!=Text::npos) title.clear();
    Json entry={{"url",url},{"title",title}};
    if(entry.dump().size()<=3072) sources.push_back(std::move(entry));
    else if(sources.empty()) info.erase("sources");
}
}
Text encodeFile(const Text& data){return base64(data);}
void recordResponse(const Json& event,Json& info){
    if(event.contains("annotation")) source(info,event["annotation"]);
    if(!event.contains("response") || !event["response"].is_object()) return;
    const auto& response=event["response"];
    if(response.contains("usage") && response["usage"].is_object()){
        const auto& u=response["usage"];
        for(auto key:{"input_tokens","output_tokens","total_tokens","num_server_side_tools_used"}){
            if(u.contains(key) && u[key].is_number_unsigned() && u[key].get<uint64_t>()<=1000000000)
                info["usage"][key]=u[key];
        }
    }
    if(response.contains("output")) for(auto& out:response["output"]){
        if(!out.contains("content")) continue;
        for(auto& content:out["content"]) if(content.contains("annotations"))
            for(auto& annotation:content["annotations"]) source(info,annotation);
    }
    if(response.contains("citations") && response["citations"].is_array()){
        for(const auto& url:response["citations"]){
            if(!url.is_string() || url.get_ref<const Text&>().size()>2048) continue;
            source(info,{{"type","url_citation"},{"url",url}});
            if(info.contains("sources") && info["sources"].size()>=16) break;
        }
    }
}
Json checkedInfo(const Json& info){
    require(info.is_object() && info.size()<=4 && info.dump().size()<=65536);
    Json result=Json::object();
    if(info.contains("files")){
        const auto& files=info.at("files");
        require(files.is_array() && files.size()<=4);
        for(auto& f:files){ auto name=f.get<Text>();checkName(name);result["files"].push_back(name); }
    }
    if(info.contains("tools")){
        const auto& list=info.at("tools");
        require(list.is_array() && list.size()<=tools.size());
        for(auto& t:list){require(tools.count(t.get<Text>())==1);result["tools"].push_back(t);}
    }
    if(info.contains("sources")){
        auto& list=info.at("sources");
        require(list.is_array() && list.size()<=16);
        for(auto& s:list) source(result,{{"type","url_citation"},{"url",s.at("url")},{"title",s.at("title")}});
    }
    if(info.contains("usage")) recordResponse({{"response",{{"usage",info.at("usage")}}}},result);
    require(info==result,"备份中的消息信息无效");
    return result;
}

Json Inputs::payload(const Json& command,const std::vector<Text>& files,Json history,const Text& model,
                     const Text& question,const std::atomic_bool& cancel){
    Json payload={{"model",model},{"store",false},{"stream",true}};
    auto enabled=command.value("tools",Json::array());
    require(enabled.is_array() && enabled.size()<=tools.size());
    std::set<Text> seen;
    for(auto& entry:enabled){
        auto name=entry.get<Text>();
        require(tools.count(name) && seen.insert(name).second,"工具配置无效");
        payload["tools"].push_back({{"type",name}});
        info["tools"].push_back(name);
    }
    const auto names=command.value("files",Json::array());
    require(names.is_array() && names.size()==files.size() && files.size()<=4,"每次最多选择四个附件");
    std::vector<Text> types;
    size_t total=0;
    // Validate every file before starting the first upload.
    for(size_t i=0;i<files.size();++i){
        auto& bytes=files[i];
        require(!bytes.empty() && bytes.size()<=MaxAttachments-total,"附件不能为空，合计最多 8 MiB");
        total+=bytes.size();
        types.push_back(kind(names[i].get<Text>(),bytes));
    }
    if(files.empty()) history.push_back({{"role","user"},{"content",question}});
    else {
        info["files"]=names;
        Json parts=Json::array();
        for(size_t i=0;i<files.size();++i){
            if(cancel) throw Error{"已停止，附件和输入已保留"};
            const auto& bytes=files[i];
            const auto& mime=types[i];
            if(mime.rfind("image/",0)==0){
                parts.push_back({{"type","input_image"},{"image_url","data:"+mime+";base64,"+base64(bytes)}});
            }else if(mime=="text/plain"){
                parts.push_back({{"type","input_text"},{"text","附件 "+names[i].get<Text>()+"\n"+bytes}});
            }else{
                Request upload;
                upload.key=account.key;upload.proxy=account.proxy;upload.proxyAuth=account.proxyAuth;
                upload.mime=mime;
                auto name=names[i].get<Text>();
                upload.filename="document"+std::to_string(i+1)+name.substr(name.rfind('.'));
                upload.file=&bytes;
                Text body;
                transport(upload,[&](const Text& s){require(body.size()+s.size()<=65536);body+=s;},cancel);
                auto result=parse(body);
                auto id=field(result,"id",160);
                require(id.find_first_not_of(Text(alphabet)+"-_")==Text::npos &&
                    (id.rfind("file_",0)==0 || id.rfind("file-",0)==0),"上传响应无效");
                uploaded.push_back(id);
                require(result.contains("created_at") && result["created_at"].is_number_unsigned() &&
                        result.contains("expires_at") && result["expires_at"].is_number_unsigned() &&
                        result["expires_at"].get<uint64_t>()>result["created_at"].get<uint64_t>() &&
                        result["expires_at"].get<uint64_t>()-result["created_at"].get<uint64_t>()<=3600,
                        "服务未确认文档一小时有效期，已停止发送");
                parts.push_back({{"type","input_file"},{"file_id",id}});
            }
        }
        parts.push_back({{"type","input_text"},{"text",question}});
        history.push_back({{"role","user"},{"content",std::move(parts)}});
    }
    payload["input"]=std::move(history);
    return payload;
}
bool Inputs::cleanup() noexcept {
    if(cleaned) return true;
    cleaned=true;
    bool success=true;
    const std::atomic_bool active{false};
    for(auto& id:uploaded){
        try{
            Request remove;
            remove.key=account.key;remove.proxy=account.proxy;remove.proxyAuth=account.proxyAuth;
            remove.removeId=id;
            Text body;
            transport(remove,[&](const Text& chunk){
                require(body.size()+chunk.size()<=65536);
                body+=chunk;
            },active);
            if(!body.empty()){
                auto result=parse(body);
                if(!result.value("deleted",false) || result.value("id",id)!=id) success=false;
            }
        }catch(...){success=false;}
    }
    return success;
}
}
