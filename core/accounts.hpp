#pragma once
#include "internal.hpp"
#include <chrono>

namespace native::detail {
inline void fillSavedCredentials(Request& req,const Text& owner,const Text& secret,bool reuseAuth,const Vault& vault){
    if(secret.empty() || (!req.key.empty() && !reuseAuth)) return;
    auto saved=vault(false,owner,secret);
    if(saved.rfind("v1\n",0)==0){
        auto data=parse(saved.substr(3));
        if(req.key.empty()) req.key=field(data,"key",4096);
        if(reuseAuth && data.at("proxy")==req.proxy) req.proxyAuth=field(data,"auth",512,true);
    }else if(req.key.empty()) req.key=saved;
}

inline void storeApiKey(Db& d,const Text& id,const Text& key,const Text& proxy,const Text& auth,const Vault& vault){
    Json bundle={{"key",key},{"proxy",proxy},{"auth",auth}};
    Query update(d,"UPDATE profiles SET secret=?2 WHERE id=?1",{id});
    update.blob(2,vault(true,id,"v1\n"+bundle.dump()));
    update.next();
}

inline void validateProxyAuth(Request&,const Json&);
// Preview and save must resolve exactly the same inputs. Only reuse a proxy
// password when the entire saved address, including its protocol, matches.
inline Request editedConnection(Db& d,const Text& owner,const Json& j,const Text& proxy,const Vault& vault){
    Request req;
    req.proxy=proxy;
    req.key=trim(field(j,"key",4096,true));
    req.proxyAuth=j.value("auth","");
    validateProxyAuth(req,j);
    const bool clear=j.value("clearAuth",false);
    if(!owner.empty()){
        Query row(d,"SELECT proxy,secret FROM profiles WHERE id=?",{owner});
        require(row.next(),"账号不存在");
        bool reuse=!clear && req.proxyAuth.empty() && !proxy.empty() && row.get(0)==proxy;
        fillSavedCredentials(req,owner,row.get(1),reuse,vault);
    }
    return req;
}

inline void validateProxyAuth(Request& req,const Json& j){
    const auto& proxy=req.proxy;
    auto& auth=req.proxyAuth;
    const bool clear=j.value("clearAuth",false);
    require(auth.size()<=512 && std::all_of(auth.begin(),auth.end(),[](unsigned char c){
        return c>=32 && c!=127;
    }),"代理认证格式无效");
    if(!auth.empty()){
        auto sep=auth.find(':');
        require(!clear && !proxy.empty() && sep>0 && sep!=Text::npos && sep+1<auth.size(),
                "请填写代理地址及 用户名:密码");
    }

}

inline Json fetchModels(Request& req,const Transport& send,const std::atomic_bool& cancel){
    if(cancel) throw Error{"已停止"};
    req.models=true;
    Text body;
    using namespace std::chrono;
    auto start=steady_clock::now();
    send(req,[&](const Text& s){require(body.size()+s.size()<=2*1024*1024);body+=s;},cancel);
    auto ms=duration_cast<milliseconds>(steady_clock::now()-start).count();
    if(cancel) throw Error{"已停止"};
    auto response=parse(body);
    require(response.contains("data") && response.at("data").is_array(),"模型列表格式无效");
    std::set<Text> ids;
    for(auto& item:response.at("data")){
        auto id=field(item,"id",128);
        if(id.find_first_not_of(Text(alphabet)+"-_.:")==Text::npos) ids.insert(id);
    }
    require(!ids.empty(),req.local?"没有可用模型，请检查 llama-server 的 --alias":"没有可用模型，请核对 API 权限");
    return {{"models",ids},{"route",req.local?"本机":routeName(req.proxy)},{"elapsedMs",ms}};
}
}
