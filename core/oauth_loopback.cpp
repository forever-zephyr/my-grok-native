#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <sys/socket.h>
#include <netinet/in.h>
#include <unistd.h>
#include <poll.h>
#endif
#include "chatgpt.hpp"
#include <chrono>
#include <cctype>

namespace native::detail {
namespace {
#ifdef _WIN32
struct Network {
    WSADATA data;
    Network(){require(WSAStartup(MAKEWORD(2,2),&data)==0);}
    ~Network(){WSACleanup();}
};
using Handle=SOCKET;
constexpr Handle invalid=INVALID_SOCKET;
using Length=int;
#else
using Handle=int;
constexpr Handle invalid=-1;
using Length=socklen_t;
#endif
struct Socket {
    Handle fd;
    ~Socket(){
#ifdef _WIN32
        closesocket(fd);
#else
        close(fd);
#endif
    }
    bool readable() const {
#ifdef _WIN32
        WSAPOLLFD p{fd,POLLRDNORM,0};
        int n=WSAPoll(&p,1,150);
#else
        pollfd p{fd,POLLIN,0};
        int n=poll(&p,1,150);
#endif
        return n>0;
    }
};
Text decode(const Text& in){
    Text out;
    for(size_t i=0;i<in.size();++i){
        unsigned char c=in[i];
        if(c=='+') c=' ';
        else if(c=='%'){
            require(i+2<in.size() && std::isxdigit((unsigned char)in[i+1]) && std::isxdigit((unsigned char)in[i+2]));
            c=static_cast<unsigned char>(std::stoi(in.substr(i+1,2),nullptr,16));
            i+=2;
        }
        require(c>=32 && c<127);
        out+=char(c);
    }
    return out;
}
Json callback(const Text& raw,const Text& host,const Text& state){
    constexpr char prefix[]="GET /auth/callback?";
    auto end=raw.find("\r\n");
    require(raw.rfind(prefix,0)==0 && end!=Text::npos && end>sizeof(prefix)+8 &&
            raw.substr(end-9,9)==" HTTP/1.1");
    bool found=false;
    for(size_t pos=end+2;raw.compare(pos,2,"\r\n")!=0;){
        auto e=raw.find("\r\n",pos), sep=raw.find(':',pos);
        require(sep<e && e!=Text::npos);
        Text key=raw.substr(pos,sep-pos);
        for(auto& c:key) c=char(std::tolower((unsigned char)c));
        if(key=="host"){
            require(!found && trim(raw.substr(sep+1,e-sep-1))==host);
            found=true;
        }
        pos=e+2;
    }
    require(found);
    auto query=raw.substr(sizeof(prefix)-1,end-9-(sizeof(prefix)-1));
    Json params=Json::object();
    for(size_t pos=0;pos<query.size();){
        auto e=query.find('&',pos),sep=query.find('=',pos);
        require(sep<e && sep>pos && params.size()<24);
        auto key=decode(query.substr(pos,sep-pos));
        require(!params.contains(key));
        params[key]=decode(query.substr(sep+1,e-sep-1));
        if(e==Text::npos) break;
        pos=e+1;
    }
    require(params.contains("state") && params.at("state")==state);
    return params;
}
}
Text formEncode(const Text& in){
    Text result;
    constexpr char hex[]="0123456789ABCDEF";
    for(unsigned char c:in){
        if(std::isalnum(c) || c=='-' || c=='_' || c=='.' || c=='~') result+=c;
        else {result+='%';result+=hex[c>>4];result+=hex[c&15];}
    }
    return result;
}
Json loopback(const Text& url,const Text& state,const Sink& browser,const std::atomic_bool& cancel){
    require(bool(browser),"系统浏览器不可用");
#ifdef _WIN32
    Network network;
#endif
    Socket listener{socket(AF_INET,SOCK_STREAM,IPPROTO_TCP)};
    sockaddr_in addr{};
    addr.sin_family=AF_INET;
    addr.sin_addr.s_addr=htonl(INADDR_LOOPBACK);
    Length length=sizeof(addr);
    require(listener.fd!=invalid && bind(listener.fd,reinterpret_cast<sockaddr*>(&addr),length)==0 &&
            getsockname(listener.fd,reinterpret_cast<sockaddr*>(&addr),&length)==0 &&
            listen(listener.fd,5)==0,"无法启动本机登录回调");
    auto host="127.0.0.1:"+std::to_string(ntohs(addr.sin_port));
    auto redirect="http://"+host+"/auth/callback";
    if(cancel) throw Error{"已取消登录"};
    browser(url+"&redirect_uri="+formEncode(redirect));
    using namespace std::chrono;
    auto until=steady_clock::now()+minutes(5);
    while(!cancel && steady_clock::now()<until){
        if(!listener.readable()) continue;
        Socket client{accept(listener.fd,nullptr,nullptr)};
        if(client.fd==invalid) continue;
        Text raw;
        auto limit=steady_clock::now()+seconds(2);
        while(!cancel && raw.size()<16384 && steady_clock::now()<limit){
            if(!client.readable()) continue;
            char chunk[2048];
            auto n=recv(client.fd,chunk,sizeof(chunk),0);
            if(n<=0) break;
            raw.append(chunk,n);
            if(raw.find("\r\n\r\n")!=Text::npos) break;
        }
        Json params;
        try{
            require(raw.size()<=16384 && raw.find("\r\n\r\n")!=Text::npos);
            params=callback(raw,host,state);
        }catch(const Error&){continue;}
        constexpr char message[]="HTTP/1.1 200 OK\r\nContent-Type: text/plain; charset=utf-8\r\n"
            "Cache-Control: no-store\r\nReferrer-Policy: no-referrer\r\nConnection: close\r\n\r\n"
            "请返回 My Grok Native 查看登录结果。可以关闭此页。";
#ifdef _WIN32
        send(client.fd,message,sizeof(message)-1,0);
#else
        send(client.fd,message,sizeof(message)-1,MSG_NOSIGNAL);
#endif
        params["redirect_uri"]=redirect;
        return params;
    }
    throw Error{cancel?"已取消登录":"登录超时，请重新登录"};
}
}
