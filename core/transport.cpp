#include "engine.hpp"
#include <curl/curl.h>
#include <exception>
#include <memory>
#ifdef __ANDROID__
#include <dirent.h>
#include <fstream>
#endif

namespace native {
namespace {
struct Call {
    CURL* handle;
    const Sink& sink;
    const std::atomic_bool& cancel;
    std::exception_ptr failure;
    bool token;
    Text oauthError;
};
size_t receive(char* buf,size_t size,size_t count,void* ptr) noexcept {
    auto& call=*static_cast<Call*>(ptr);
    if(call.cancel) return 0;
    long status=0;
    curl_easy_getinfo(call.handle,CURLINFO_RESPONSE_CODE,&status);
    try {
        if(call.token && status==400 && call.oauthError.size()+size*count<=8192){
            call.oauthError.append(buf,size*count);
            return size*count;
        }
        if(status<200 || status>=300) return 0; // Never expose provider error bodies or proxy responses.
        call.sink(Text(buf,size*count));
        return size*count;
    }
    catch(...) {call.failure=std::current_exception();return 0;}
}
int progress(void* ptr,curl_off_t,curl_off_t,curl_off_t,curl_off_t) noexcept {
    return static_cast<Call*>(ptr)->cancel ? 1 : 0;
}
void ok(CURLcode c) {
    if(c!=CURLE_OK) throw Error{"网络库初始化失败"};
}
#ifdef __ANDROID__
Text trustRoots() {
    for(const char* path:{"/apex/com.android.conscrypt/cacerts","/system/etc/security/cacerts"}){
        std::unique_ptr<DIR,decltype(&closedir)> dir(opendir(path),closedir);
        if(!dir) continue;
        Text roots;
        while(auto file=readdir(dir.get())){
            if(file->d_name[0]=='.') continue;
            std::ifstream in(Text(path)+"/"+file->d_name);
            Text pem((std::istreambuf_iterator<char>(in)),{});
            auto start=pem.find("-----BEGIN CERTIFICATE-----"), end=pem.find("-----END CERTIFICATE-----");
            if(start<end && end!=Text::npos) roots+=pem.substr(start,end+25-start)+"\n";
        }
        if(!roots.empty()) return roots;
    }
    throw Error{"无法读取系统根证书，连接已阻止"};
}
#endif
}
#ifdef __ANDROID__
namespace detail {
void androidRoots(CURL* h){
    static Text roots=trustRoots();
    curl_blob data{roots.data(),roots.size(),CURL_BLOB_NOCOPY};
    ok(curl_easy_setopt(h,CURLOPT_CAINFO_BLOB,&data));
}
}
#endif
void https(const Request& request,const Sink& sink,const std::atomic_bool& cancel) {
    static const auto init=curl_global_init(CURL_GLOBAL_DEFAULT);
    ok(init);
    std::unique_ptr<CURL,decltype(&curl_easy_cleanup)> handle(curl_easy_init(),curl_easy_cleanup);
    auto h=handle.get();
    if(!h) throw Error{"无法创建连接"};
    Call call{h,sink,cancel,nullptr,request.service==Service::Token,{}};
    std::unique_ptr<curl_slist,decltype(&curl_slist_free_all)> headers(nullptr,curl_slist_free_all);
    auto add=[&](const Text& line){
        auto next=curl_slist_append(headers.get(),line.c_str());
        if(!next) throw Error{"内存不足"};
        headers.release();
        headers.reset(next);
    };
    // The local transport has one fixed loopback origin. It can never carry credentials or uploads.
    const auto service=request.service;
    const bool openai=service!=Service::Grok;
    const bool auth=service==Service::Token || service==Service::Revoke;
    if(openai && (request.local || request.file || !request.removeId.empty() ||
       ((auth || service==Service::Keys) && !request.key.empty())))
        throw Error{"请求目标与账号不匹配"};
    if(request.local){
        if(!request.key.empty() || !request.proxy.empty() || !request.proxyAuth.empty() || request.file || !request.removeId.empty())
            throw Error{"本机请求不能携带密钥、代理或附件"};
    }else if(!auth && service!=Service::Keys) add("Authorization: Bearer "+request.key);
    const bool deleting=!request.removeId.empty();
    const bool chat=!auth && service!=Service::Keys && !request.models && !request.file && !deleting;
    Text endpoint="https://api.grok.com/v1/";
    if(service==Service::Token) endpoint="https://auth.openai.com/api/accounts/oauth/token";
    else if(service==Service::Revoke) endpoint="https://auth.openai.com/api/accounts/oauth/revoke";
    else if(service==Service::Keys) endpoint="https://auth.openai.com/.well-known/jwks.json";
    else if(service==Service::ChatGPT) endpoint=request.models?"https://api.openai.com/v1/models":"https://api.openai.com/v1/responses";
    else if(request.local) endpoint=request.models?"http://127.0.0.1:8080/v1/models":"http://127.0.0.1:8080/v1/chat/completions";
    else if(deleting) {
        if(request.removeId.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_")!=Text::npos)
            throw Error{"无效的文件标识"};
        endpoint+="files/"+request.removeId;
    } else endpoint+=request.models?"models":request.file?"files":"responses";
    if(auth) add("Content-Type: application/x-www-form-urlencoded");
    if(chat) add("Content-Type: application/json");
    add(chat?"Accept: text/event-stream":"Accept: application/json");
    ok(curl_easy_setopt(h,CURLOPT_URL,endpoint.c_str()));
    ok(curl_easy_setopt(h,CURLOPT_PROTOCOLS_STR,request.local?"http":"https"));
    ok(curl_easy_setopt(h,CURLOPT_FOLLOWLOCATION,0L));
    ok(curl_easy_setopt(h,CURLOPT_SSL_VERIFYPEER,1L));
    ok(curl_easy_setopt(h,CURLOPT_SSL_VERIFYHOST,2L));
    ok(curl_easy_setopt(h,CURLOPT_SSLVERSION,long(CURL_SSLVERSION_TLSv1_2)));
#ifdef __ANDROID__
    if(!request.local) detail::androidRoots(h);
#endif
    ok(curl_easy_setopt(h,CURLOPT_PROXY,request.proxy.c_str()));
    ok(curl_easy_setopt(h,CURLOPT_NOPROXY,""));
    if(!request.proxy.empty() && !request.proxyAuth.empty()){
        auto sep=request.proxyAuth.find(':');
        ok(curl_easy_setopt(h,CURLOPT_PROXYUSERNAME,request.proxyAuth.substr(0,sep).c_str()));
        ok(curl_easy_setopt(h,CURLOPT_PROXYPASSWORD,request.proxyAuth.substr(sep+1).c_str()));
        ok(curl_easy_setopt(h,CURLOPT_PROXYAUTH,long(CURLAUTH_BASIC)));
    }
    ok(curl_easy_setopt(h,CURLOPT_HEADEROPT,long(CURLHEADER_SEPARATE)));
    ok(curl_easy_setopt(h,CURLOPT_HTTPHEADER,headers.get()));
    ok(curl_easy_setopt(h,CURLOPT_NOSIGNAL,1L));
    ok(curl_easy_setopt(h,CURLOPT_CONNECTTIMEOUT,deleting?4L:20L));
    ok(curl_easy_setopt(h,CURLOPT_TIMEOUT,(deleting || service==Service::Revoke)?8L:chat?360L:40L));
    ok(curl_easy_setopt(h,CURLOPT_WRITEFUNCTION,receive));
    ok(curl_easy_setopt(h,CURLOPT_WRITEDATA,&call));
    ok(curl_easy_setopt(h,CURLOPT_XFERINFOFUNCTION,progress));
    ok(curl_easy_setopt(h,CURLOPT_XFERINFODATA,&call));
    ok(curl_easy_setopt(h,CURLOPT_NOPROGRESS,0L));
    std::unique_ptr<curl_mime,decltype(&curl_mime_free)> form(nullptr,curl_mime_free);
    if(request.file){
        form.reset(curl_mime_init(h));
        if(!form) throw Error{"无法创建文档上传请求"};
        auto part=[&](const char* name){
            auto p=curl_mime_addpart(form.get());
            if(!p) throw Error{"内存不足"};
            ok(curl_mime_name(p,name));
            return p;
        };
        // The Files API requires the expiration field before the file part.
        ok(curl_mime_data(part("expires_after"),"3600",CURL_ZERO_TERMINATED));
        ok(curl_mime_data(part("purpose"),"assistants",CURL_ZERO_TERMINATED));
        auto doc=part("file");
        ok(curl_mime_filename(doc,request.filename.c_str()));
        ok(curl_mime_type(doc,request.mime.c_str()));
        ok(curl_mime_data(doc,request.file->data(),request.file->size()));
        ok(curl_easy_setopt(h,CURLOPT_MIMEPOST,form.get()));
    } else if(deleting) ok(curl_easy_setopt(h,CURLOPT_CUSTOMREQUEST,"DELETE"));
    else if(chat || auth) ok(curl_easy_setopt(h,CURLOPT_POSTFIELDS,request.body.c_str()));
    auto rc=curl_easy_perform(h);
    if(cancel) throw Error{"已停止，输入已保留"};
    if(call.failure) std::rethrow_exception(call.failure);
    long code=0;
    curl_easy_getinfo(h,CURLINFO_RESPONSE_CODE,&code);
    if(request.local){
        if(rc==CURLE_COULDNT_CONNECT) throw Error{"无法连接本机模型，请确认 llama-server 正在 127.0.0.1:8080 运行"};
        if(code!=200 || rc!=CURLE_OK) throw Error{"本机请求失败，请检查服务、模型名称和上下文长度"};
        return;
    }
    if(!request.proxy.empty()){
        long tunnel=0;
        curl_easy_getinfo(h,CURLINFO_HTTP_CONNECTCODE,&tunnel);
        if(tunnel==407 || code==407) throw Error{"HTTP 代理要求认证，请核对代理用户名和密码"};
        if(tunnel>=400) throw Error{"代理未能建立隧道，HTTP "+std::to_string(tunnel)};
        if(rc==CURLE_COULDNT_RESOLVE_PROXY) throw Error{"无法解析代理地址，请检查主机名",true};
        if(rc==CURLE_PROXY) throw Error{"代理握手失败，请核对协议、端口和认证信息"};
    }
    if(openai){
        if(auth && code==400){
            auto j=Json::parse(call.oauthError,nullptr,false);
            Text reason;
            if(j.is_object() && j.contains("error") && j["error"].is_string()) reason=j["error"];
            bool expired=reason=="invalid_grant" || reason=="invalid_refresh_token" || reason=="token_expired" ||
                         reason=="refresh_token_expired" || reason=="refresh_token_invalidated" || reason=="refresh_token_reused";
            throw Error{"ChatGPT 授权失败，请重新登录",false,expired};
        }
        if(code==401) throw Error{"ChatGPT 授权已失效，请编辑账号重新登录"};
        if(code==403) throw Error{"ChatGPT 拒绝访问，请检查套餐资格、地区和工作区权限"};
        if(code==429) throw Error{"ChatGPT 请求受限，请稍后再试或检查套餐与应用限额",false,false,service==Service::ChatGPT};
        if(service==Service::Revoke && code>=200 && code<300 && code!=200) throw Error{"未确认撤销"};
    }
    if(code==401 || code==403) throw Error{"请检查 API Key 和访问权限"};
    if(code==429) throw Error{"请求受限，请检查额度或稍后重试",true};
    if(code==408 || code==500 || code==502 || code==503 || code==504)
        throw Error{"服务暂时不可用，HTTP "+std::to_string(code),true};
    if(deleting && code==404) return;
    if(code==400 || code==404) throw Error{"请检查模型 ID 和输入内容"};
    if(code!=0 && (code<200 || code>=300)) throw Error{"服务请求失败，HTTP "+std::to_string(code)};
    if(rc==CURLE_PEER_FAILED_VERIFICATION) throw Error{"TLS 证书校验失败，连接已阻止"};
    // Only offer a user-initiated retry. A lost response can still be billed.
    if(rc==CURLE_OPERATION_TIMEDOUT) throw Error{"请求超时，请检查网络后重试",true};
    if(rc==CURLE_COULDNT_RESOLVE_HOST || rc==CURLE_COULDNT_RESOLVE_PROXY || rc==CURLE_COULDNT_CONNECT ||
       rc==CURLE_SEND_ERROR || rc==CURLE_RECV_ERROR || rc==CURLE_PARTIAL_FILE || rc==CURLE_GOT_NOTHING)
        throw Error{"连接中断，请检查网络或此账号的代理",true};
    if(rc!=CURLE_OK || code<200 || code>=300) throw Error{"连接失败，请检查网络或此账号的代理"};
}
}
