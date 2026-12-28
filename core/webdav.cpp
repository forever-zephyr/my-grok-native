#include "config.hpp"
#include <curl/curl.h>
#include <chrono>
#include <thread>

namespace native::detail {
#ifdef __ANDROID__
void androidRoots(CURL*);
#endif
namespace {
void checked(CURLcode rc){require(rc==CURLE_OK,"WebDAV 网络初始化失败");}
struct Transfer {
    const std::atomic_bool& stop;
    DavResponse reply;
    bool tooLarge=false;
};
int progress(void* p,curl_off_t,curl_off_t,curl_off_t,curl_off_t) noexcept {
    return static_cast<Transfer*>(p)->stop?1:0;
}
size_t receive(char* data,size_t size,size_t count,void* p) noexcept {
    auto& t=*static_cast<Transfer*>(p);
    auto n=size*count;
    if(t.stop) return 0;
    if(n>MaxFile-t.reply.body.size()){t.tooLarge=true;return 0;}
    try{t.reply.body.append(data,n);return n;}catch(...){return 0;}
}
size_t header(char* data,size_t size,size_t count,void* p) noexcept {
    auto& reply=static_cast<Transfer*>(p)->reply;
    try{
        Text line(data,size*count);
        if(line.rfind("HTTP/",0)==0){reply.etag.clear();reply.body.clear();}
        if(line.size()>=5 && curl_strnequal(line.c_str(),"ETag:",5))
            reply.etag=trim(line.substr(5));
        return line.size();
    }catch(...){return 0;}
}
bool strong(const Text& s){
    return s.size()>=2 && s.size()<=512 && s.front()=='"' && s.back()=='"' &&
        std::all_of(s.begin()+1,s.end()-1,[](unsigned char c){return c>=33 && c!=34 && c<=126;});
}
}
static DavResponse transfer(const Json& j,const std::atomic_bool& cancel,const Text& body,const Text& match){
    require(!cancel,"已取消同步");
    auto url=field(j,"url",2048);
    auto user=field(j,"user",256,true),pass=field(j,"auth",1024,true);
    require(user.empty()==pass.empty() && user.find(':')==Text::npos &&
            (user+pass).find_first_of("\r\n")==Text::npos,"请同时填写 WebDAV 用户名和密码");
    require(url.rfind("https://",0)==0 && url.find_first_of("?#\\ \t\r\n")==Text::npos &&
            url.find('/',8)!=Text::npos && url.back()!='/',"请输入 HTTPS 文件完整地址，不含查询参数");
    static const auto init=curl_global_init(CURL_GLOBAL_DEFAULT);
    checked(init);
    std::unique_ptr<CURLU,decltype(&curl_url_cleanup)> parsed(curl_url(),curl_url_cleanup);
    require(parsed && curl_url_set(parsed.get(),CURLUPART_URL,url.c_str(),CURLU_DISALLOW_USER)==CURLUE_OK,
            "WebDAV 地址无效，请分开填写账号");
    std::unique_ptr<CURL,decltype(&curl_easy_cleanup)> handle(curl_easy_init(),curl_easy_cleanup);
    auto h=handle.get();
    require(h,"WebDAV 连接创建失败");
    Transfer t{cancel,{}};
    checked(curl_easy_setopt(h,CURLOPT_CURLU,parsed.get()));
    checked(curl_easy_setopt(h,CURLOPT_PROTOCOLS_STR,"https"));
    checked(curl_easy_setopt(h,CURLOPT_FOLLOWLOCATION,0L));
    checked(curl_easy_setopt(h,CURLOPT_PROXY,""));
    checked(curl_easy_setopt(h,CURLOPT_SSL_VERIFYPEER,1L));
    checked(curl_easy_setopt(h,CURLOPT_SSL_VERIFYHOST,2L));
    checked(curl_easy_setopt(h,CURLOPT_SSLVERSION,long(CURL_SSLVERSION_TLSv1_2)));
#ifdef __ANDROID__
    androidRoots(h);
#elif defined(__linux__)
    // Honour the same CA bundle convention as the curl command-line tool.
    if(const char* ca=std::getenv("CURL_CA_BUNDLE");ca && *ca) checked(curl_easy_setopt(h,CURLOPT_CAINFO,ca));
#endif
    if(!user.empty()){
        checked(curl_easy_setopt(h,CURLOPT_HTTPAUTH,long(CURLAUTH_BASIC)));
        checked(curl_easy_setopt(h,CURLOPT_USERNAME,user.c_str()));
        checked(curl_easy_setopt(h,CURLOPT_PASSWORD,pass.c_str()));
    }
    checked(curl_easy_setopt(h,CURLOPT_NOSIGNAL,1L));
    checked(curl_easy_setopt(h,CURLOPT_CONNECTTIMEOUT,15L));
    checked(curl_easy_setopt(h,CURLOPT_TIMEOUT,60L));
    checked(curl_easy_setopt(h,CURLOPT_WRITEFUNCTION,receive));
    checked(curl_easy_setopt(h,CURLOPT_WRITEDATA,&t));
    checked(curl_easy_setopt(h,CURLOPT_HEADERFUNCTION,header));
    checked(curl_easy_setopt(h,CURLOPT_HEADERDATA,&t));
    checked(curl_easy_setopt(h,CURLOPT_XFERINFOFUNCTION,progress));
    checked(curl_easy_setopt(h,CURLOPT_XFERINFODATA,&t));
    checked(curl_easy_setopt(h,CURLOPT_NOPROGRESS,0L));
    std::unique_ptr<curl_slist,decltype(&curl_slist_free_all)> headers(nullptr,curl_slist_free_all);
    if(!body.empty()){
        require(body.size()<=MaxFile && (match.empty() || strong(match)),"WebDAV 缺少有效强 ETag，已阻止覆盖");
        auto condition=match.empty()?Text("If-None-Match: *"):"If-Match: "+match;
        headers.reset(curl_slist_append(nullptr,condition.c_str()));
        require(headers && curl_slist_append(headers.get(),"Content-Type: application/json"));
        checked(curl_easy_setopt(h,CURLOPT_HTTPHEADER,headers.get()));
        checked(curl_easy_setopt(h,CURLOPT_CUSTOMREQUEST,"PUT"));
        checked(curl_easy_setopt(h,CURLOPT_POSTFIELDS,body.c_str()));
        checked(curl_easy_setopt(h,CURLOPT_POSTFIELDSIZE_LARGE,curl_off_t(body.size())));
    }
    auto rc=curl_easy_perform(h);
    checked(curl_easy_getinfo(h,CURLINFO_RESPONSE_CODE,&t.reply.status));
    auto status=t.reply.status;
    require(!cancel,"已取消，请重新同步以核对远端状态");
    require(!t.tooLarge,"WebDAV 文件超过 16 MiB");
    require(rc!=CURLE_PEER_FAILED_VERIFICATION,"WebDAV 证书校验失败");
    if(rc!=CURLE_OK) throw Error{"WebDAV 传输失败 ("+std::to_string(int(rc))+")，请检查网络、证书和地址"};
    require(status!=401 && status!=403,"WebDAV 认证失败或权限不足");
    require(status!=409 && status!=412,"WebDAV 文件已变化或目录不存在，请刷新后重试");
    if(body.empty()?status!=200 && status!=404:status!=200 && status!=201 && status!=204)
        throw Error{"WebDAV 请求失败，HTTP "+std::to_string(status)};
    return std::move(t.reply);
}

DavResponse davRequest(const Json& j,const std::atomic_bool& cancel,const Text& body,const Text& match){
    auto reply=transfer(j,cancel,body,match);
    // Apache can return a weak validator during the first second after a
    // write. Fetch the entire representation again, never strip the W/ prefix.
    if(body.empty() && reply.status==200 && reply.etag.rfind("W/",0)==0){
        for(int tick=0;tick<12 && !cancel;++tick)
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        reply=transfer(j,cancel,body,match);
    }
    return reply;
}
}
