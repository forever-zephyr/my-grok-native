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
};
size_t receive(char* buf,size_t size,size_t count,void* ptr) noexcept {
    auto& call=*static_cast<Call*>(ptr);
    if(call.cancel) return 0;
    long status=0;
    curl_easy_getinfo(call.handle,CURLINFO_RESPONSE_CODE,&status);
    if(status!=200) return 0; // Never expose provider error bodies or proxy responses.
    try { call.sink(Text(buf,size*count));return size*count; }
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
void https(const Request& request,const Sink& sink,const std::atomic_bool& cancel) {
    static const auto init=curl_global_init(CURL_GLOBAL_DEFAULT);
    ok(init);
    std::unique_ptr<CURL,decltype(&curl_easy_cleanup)> handle(curl_easy_init(),curl_easy_cleanup);
    auto h=handle.get();
    if(!h) throw Error{"无法创建连接"};
    Call call{h,sink,cancel,nullptr};
    std::unique_ptr<curl_slist,decltype(&curl_slist_free_all)> headers(nullptr,curl_slist_free_all);
    auto add=[&](const Text& line){
        auto next=curl_slist_append(headers.get(),line.c_str());
        if(!next) throw Error{"内存不足"};
        headers.release();
        headers.reset(next);
    };
    add("Authorization: Bearer "+request.key);
    add("Content-Type: application/json");
    add(request.models?"Accept: application/json":"Accept: text/event-stream");
    ok(curl_easy_setopt(h,CURLOPT_URL,request.models?"https://api.grok.com/v1/models":"https://api.grok.com/v1/responses"));
    ok(curl_easy_setopt(h,CURLOPT_PROTOCOLS_STR,"https"));
    ok(curl_easy_setopt(h,CURLOPT_FOLLOWLOCATION,0L));
    ok(curl_easy_setopt(h,CURLOPT_SSL_VERIFYPEER,1L));
    ok(curl_easy_setopt(h,CURLOPT_SSL_VERIFYHOST,2L));
    ok(curl_easy_setopt(h,CURLOPT_SSLVERSION,long(CURL_SSLVERSION_TLSv1_2)));
#ifdef __ANDROID__
    static Text roots=trustRoots();
    curl_blob data{roots.data(),roots.size(),CURL_BLOB_NOCOPY};
    ok(curl_easy_setopt(h,CURLOPT_CAINFO_BLOB,&data));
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
    ok(curl_easy_setopt(h,CURLOPT_CONNECTTIMEOUT,20L));
    ok(curl_easy_setopt(h,CURLOPT_TIMEOUT,request.models?40L:360L));
    ok(curl_easy_setopt(h,CURLOPT_WRITEFUNCTION,receive));
    ok(curl_easy_setopt(h,CURLOPT_WRITEDATA,&call));
    ok(curl_easy_setopt(h,CURLOPT_XFERINFOFUNCTION,progress));
    ok(curl_easy_setopt(h,CURLOPT_XFERINFODATA,&call));
    ok(curl_easy_setopt(h,CURLOPT_NOPROGRESS,0L));
    if(!request.models) ok(curl_easy_setopt(h,CURLOPT_POSTFIELDS,request.body.c_str()));
    auto rc=curl_easy_perform(h);
    if(cancel) throw Error{"已停止，输入已保留"};
    if(call.failure) std::rethrow_exception(call.failure);
    long code=0;
    curl_easy_getinfo(h,CURLINFO_RESPONSE_CODE,&code);
    if(code==401 || code==403) throw Error{"请检查 API Key 和访问权限"};
    if(code==429) throw Error{"请求受限，请检查额度或稍后重试"};
    if(code==400 || code==404) throw Error{"请检查模型 ID 和输入内容"};
    if(code!=0 && code!=200) throw Error{"服务请求失败，HTTP "+std::to_string(code)};
    if(rc==CURLE_PEER_FAILED_VERIFICATION) throw Error{"TLS 证书校验失败，连接已阻止"};
    if(rc!=CURLE_OK || code!=200) throw Error{"连接失败，请检查网络或此账号的代理"};
}
}
