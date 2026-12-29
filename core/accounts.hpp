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

inline Json exportApiCredential(Db& d,const Text& owner,const Vault& vault){
    require(!owner.empty() && !chatGPT(d,owner) && !webProfile(d,owner) && !localProfile(d,owner),
            "仅支持导出 Grok API 账号");
    Query profile(d,"SELECT name,model,secret FROM profiles WHERE id=?",{owner});
    require(profile.next(),"账号不存在");
    auto secret=profile.get(2);
    require(!secret.empty(),"此账号没有已保存的 API Key");
    auto saved=vault(false,owner,secret);
    auto key=saved.rfind("v1\n",0)==0?field(parse(saved.substr(3)),"key",4096):saved;
    checkKey(key);
    return {{"format","my-grok-native-api-key"},{"version",1},{"name",profile.get(0)},
            {"model",profile.get(1)},{"apiKey",std::move(key)}};
}

inline Text importApiCredential(Db& d,const Json& transfer,const Vault& vault){
    require(transfer.is_object() && transfer.size()==5 &&
            transfer.value("format","")=="my-grok-native-api-key" && transfer.value("version",0)==1,
            "无法识别 Grok API Key 文件");
    Profile profile(Json{{"name",field(transfer,"name",96)},
                         {"model",field(transfer,"model",128)},
                         {"proxy",""}});
    auto key=field(transfer,"apiKey",4096);
    checkKey(key);
    auto original=profile.name;
    int suffix=1;
    while(Query(d,"SELECT 1 FROM profiles WHERE name=?",{profile.name}).next()){
        auto tail=" ("+std::to_string(++suffix)+")";
        while(original.size()+tail.size()>96){
            do {original.pop_back();} while(!original.empty() && (static_cast<unsigned char>(original.back())&0xc0)==0x80);
            if(!original.empty() && static_cast<unsigned char>(original.back())>=0xc0) original.pop_back();
        }
        profile.name=original+tail;
    }
    auto owner=Query(d,"INSERT INTO profiles(name,model,proxy) VALUES(?,?,?) RETURNING id",
                     {profile.name,profile.model,profile.proxy}).one();
    storeApiKey(d,owner,key,"","",vault);
    return owner;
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
