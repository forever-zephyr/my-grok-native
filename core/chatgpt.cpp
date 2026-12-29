#include "chatgpt.hpp"
#include "accounts.hpp"
#include <mbedtls/base64.h>
#include <mbedtls/entropy.h>
#include <mbedtls/rsa.h>
#include <mbedtls/sha256.h>
#include <ctime>
#include <thread>

namespace native::detail {
namespace {
using Byte=unsigned char;
constexpr char resource[]="https://api.openai.com/v1";
constexpr char dynamic[]="dynamic_agent_client";
constexpr char invalid[]="ChatGPT 身份校验失败，请重新登录";
const Byte* bytes(const Text& t){return reinterpret_cast<const Byte*>(t.data());}
Text randomBytes(size_t count){
    Text buf(count,0);
    mbedtls_entropy_context entropy;
    mbedtls_entropy_init(&entropy);
    int rc=mbedtls_entropy_func(&entropy,reinterpret_cast<Byte*>(buf.data()),count);
    mbedtls_entropy_free(&entropy);
    require(rc==0,"系统随机数不可用");
    return buf;
}
Text encode(const Text& raw){
    Text result(4*((raw.size()+2)/3)+1,0);
    size_t n=0;
    require(mbedtls_base64_encode(reinterpret_cast<Byte*>(result.data()),result.size(),&n,bytes(raw),raw.size())==0);
    result.resize(n);
    while(!result.empty() && result.back()=='=') result.pop_back();
    std::replace(result.begin(),result.end(),'+','-');
    std::replace(result.begin(),result.end(),'/','_');
    return result;
}
Text decode(Text raw){
    require(!raw.empty() && raw.find_first_not_of(Text(alphabet)+"-_")==Text::npos && raw.size()%4!=1,invalid);
    std::replace(raw.begin(),raw.end(),'-','+');
    std::replace(raw.begin(),raw.end(),'_','/');
    while(raw.size()%4) raw+='=';
    Text result(raw.size(),0);
    size_t n=0;
    require(mbedtls_base64_decode(reinterpret_cast<Byte*>(result.data()),result.size(),&n,bytes(raw),raw.size())==0,invalid);
    result.resize(n);
    return result;
}
Text sha256(const Text& data){
    Text digest(32,0);
    require(mbedtls_sha256(bytes(data),data.size(),reinterpret_cast<Byte*>(digest.data()),0)==0);
    return digest;
}
Text hostId(Db& d){
    Query old(d,"SELECT uri FROM oauth_host WHERE slot=1");
    if(old.next()) return old.get(0);
    auto data=randomBytes(16);
    data[6]=char((data[6]&15)|64);
    data[8]=char((data[8]&63)|128);
    Text id="urn:uuid:";
    constexpr char hex[]="0123456789abcdef";
    for(size_t i=0;i<data.size();++i){
        if(i==4 || i==6 || i==8 || i==10) id+='-';
        auto c=(Byte)data[i];
        id+=hex[c>>4];id+=hex[c&15];
    }
    Query(d,"INSERT OR IGNORE INTO oauth_host VALUES(1,?)",{id}).next();
    return Query(d,"SELECT uri FROM oauth_host WHERE slot=1").one();
}
Text form(const Json& params){
    Text body;
    for(auto& item:params.items()){
        if(!body.empty()) body+='&';
        body+=item.key()+"="+formEncode(item.value().get_ref<const Text&>());
    }
    return body;
}
Json call(Request req,Service service,const Json& params,const Transport& send,const std::atomic_bool& cancel){
    if(cancel) throw Error{"已取消操作"};
    req.service=service;
    req.body=form(params);
    Text raw;
    send(req,[&](const Text& chunk){require(raw.size()+chunk.size()<=2*1024*1024);raw+=chunk;},cancel);
    if(service==Service::Revoke) return {};
    return parse(raw);
}
struct RSA {
    mbedtls_rsa_context ctx;
    RSA(){mbedtls_rsa_init(&ctx);}
    ~RSA(){mbedtls_rsa_free(&ctx);}
};
Text verify(const Text& jwt,const Json& jwks,const Text& client,const Text& nonce){
    auto a=jwt.find('.'),b=jwt.rfind('.');
    require(a<b && b!=Text::npos,invalid);
    auto header=parse(decode(jwt.substr(0,a)));
    require(header.at("alg")=="RS256" && !header.contains("crit"),invalid);
    auto kid=field(header,"kid",256);
    auto hash=sha256(jwt.substr(0,b)),sig=decode(jwt.substr(b+1));
    bool valid=false;
    for(const auto& key:jwks.at("keys")){
        if(key.value("kid","")!=kid || key.value("kty","")!="RSA" ||
           key.value("alg","RS256")!="RS256" || key.value("use","sig")!="sig") continue;
        auto n=decode(field(key,"n",1400)),e=decode(field(key,"e",12));
        RSA rsa;
        auto p=&rsa.ctx;
        require(n.size()>=256 && n.size()<=1024 && sig.size()==n.size() &&
                mbedtls_rsa_import_raw(p,bytes(n),n.size(),nullptr,0,nullptr,0,nullptr,0,bytes(e),e.size())==0 &&
                mbedtls_rsa_complete(p)==0 && mbedtls_rsa_check_pubkey(p)==0 &&
                mbedtls_rsa_get_len(p)==sig.size(),invalid);
        valid=mbedtls_rsa_rsassa_pkcs1_v15_verify(p,MBEDTLS_MD_SHA256,32,bytes(hash),bytes(sig))==0;
        break;
    }
    require(valid,invalid);
    auto claims=parse(decode(jwt.substr(a+1,b-a-1)));
    const auto& aud=claims.at("aud");
    bool audience=aud==client || (aud.is_array() && std::find(aud.begin(),aud.end(),client)!=aud.end() &&
                                  (aud.size()==1 || claims.contains("azp")));
    auto now=std::time(nullptr);
    require(claims.at("iss")=="https://auth.openai.com" && audience && claims.value("azp",client)==client &&
            claims.at("exp").is_number_integer() && claims.at("exp").get<int64_t>()>now &&
            claims.value("nbf",int64_t(0))<=now && claims.at("nonce")==nonce,invalid);
    return field(claims,"sub",512);
}
bool granted(const Json& tokens){
    auto scopes=" "+tokens.value("scope","")+" ";
    return scopes.find(" chatgpt.tokens.use.direct ")!=Text::npos && scopes.find(" resource.invoke ")!=Text::npos;
}
Json session(const Json& token,const Json& old,const Request& req){
    auto ttl=token.at("expires_in").get<int64_t>();
    auto access=field(token,"access_token",32768);
    require(ttl>0 && ttl<=86400*31 && (token.at("token_type")=="Bearer" || token.at("token_type")=="bearer") &&
            access.find_first_not_of(Text(alphabet)+"-._~+/=")==Text::npos,invalid);
    return {{"access",access},{"expires",std::time(nullptr)+ttl},{"scope",token.value("scope",old.value("scope",""))},
            {"refresh",token.contains("refresh_token")?field(token,"refresh_token",32768):old.value("refresh","")},
            {"auth",req.proxyAuth},{"proxy",req.proxy}};
}
Json readSecret(Db& d,const Text& owner,const Vault& vault,bool binding){
    auto blob=Query(d,binding?"SELECT binding FROM chatgpt_profiles WHERE owner=?":
                              "SELECT session FROM chatgpt_profiles WHERE owner=?",{owner}).one();
    if(blob.empty()) return Json::object();
    return parse(vault(false,owner+(binding?"/binding":"/session"),blob));
}
void storeSecret(Db& d,const Text& owner,const Vault& vault,const Json& data,bool binding){
    Query q(d,binding?"UPDATE chatgpt_profiles SET binding=?2 WHERE owner=?1":
            "UPDATE chatgpt_profiles SET session=?2,enabled=?3 WHERE owner=?1",
            {owner});
    q.blob(2,vault(true,owner+(binding?"/binding":"/session"),data.dump()));
    if(!binding) require(sqlite3_bind_int(q.stmt.get(),3,granted(data))==SQLITE_OK);
    q.next();
}
void clearSession(Db& d,const Text& owner){
    Query(d,"UPDATE chatgpt_profiles SET session=NULL,enabled=0 WHERE owner=?",{owner}).next();
}
}
Json modelsGPT(Request req,const Transport& send,const std::atomic_bool& cancel){
    req.models=true;
    auto body=call(req,Service::ChatGPT,{},send,cancel);
    Json names=Json::object(),ids=Json::array();
    require(body.at("models").is_array());
    for(auto& m:body.at("models")){
        if(m.value("visibility","")!="list") continue;
        auto slug=modelId({{"model",m.at("slug")}});
        if(names.contains(slug)) continue;
        names[slug]=field(m,"display_name",256);
        ids.push_back(slug);
    }
    require(!ids.empty(),"ChatGPT 未返回可用模型，请检查套餐和工作区权限");
    return {{"models",ids},{"names",names}};
}
Text loginGPT(Db& d,const Text& owner,const Json& j,const Vault& vault,const Transport& send,
              const Sink& browser,const std::atomic_bool& cancel,Text& warning){
    require(j.at("consent")==true,"请确认使用 ChatGPT 套餐额度");
    Profile profile({{"name",j.at("name")},{"model","choose-model"},{"proxy",j.at("proxy")}});
    require(!Query(d,"SELECT 1 FROM profiles WHERE name=? AND id<>?",{profile.name,owner}).next(),"账号名称已使用，请换个名称");
    Request req;
    req.proxy=profile.proxy;
    req.proxyAuth=j.value("auth","");
    validateProxyAuth(req,j);
    Json binding=Json::object(),old=Json::object();
    if(!owner.empty()){
        require(chatGPT(d,owner),"请选择 ChatGPT 账号");
        binding=readSecret(d,owner,vault,true);
        old=readSecret(d,owner,vault,false);
        profile.model=Query(d,"SELECT model FROM profiles WHERE id=?",{owner}).one();
        if(!j.value("clearAuth",false) && req.proxyAuth.empty() && req.proxy==old.value("proxy",""))
            req.proxyAuth=old.value("auth","");
    }
    auto client=binding.value("client",dynamic);
    auto state=encode(randomBytes(32)),nonce=encode(randomBytes(32)),verifier=encode(randomBytes(32));
    Json params={{"response_type","code"},{"client_id",client},{"ext_agent_host_id",hostId(d)},
                 {"scope","openid profile email offline_access resource.invoke chatgpt.tokens.use.direct"},
                 {"resource",resource},{"state",state},{"nonce",nonce},{"code_challenge_method","S256"},
                 {"code_challenge",encode(sha256(verifier))}};
    if(client==dynamic) params["agent_name_hint"]="My Grok Native";
    else if(!old.empty() && !granted(old)) params["prompt"]="consent";
    auto result=loopback("https://auth.openai.com/api/accounts/authorize?"+form(params),state,browser,cancel);
    require(!result.contains("error"),"ChatGPT 未完成授权，原账号保持不变");
    auto issued=result.value("client_id",client);
    require(!issued.empty() && issued.size()<=256 && issued!=dynamic && (client==dynamic || client==issued) &&
            issued.find_first_not_of(Text(alphabet)+"-_.:")==Text::npos,"ChatGPT 注册信息不匹配");
    auto token=call(req,Service::Token,{{"grant_type","authorization_code"},{"client_id",issued},
                    {"code",field(result,"code",8192)},{"code_verifier",verifier},
                    {"redirect_uri",result.at("redirect_uri")},{"resource",resource}},send,cancel);
    auto keys=call(req,Service::Keys,{},send,cancel);
    auto sub=verify(field(token,"id_token",32768),keys,issued,nonce);
    require(binding.empty() || binding.at("sub")==sub,"登录身份与原账号不同，请另行添加账号");
    auto data=session(token,Json::object(),req);
    if(granted(data)){
        req.key=data.at("access");
        try{
            auto ids=modelsGPT(req,send,cancel).at("models");
            if(std::find(ids.begin(),ids.end(),profile.model)==ids.end()) profile.model=ids.front();
        }catch(const Error& e){warning="已登录，请刷新并选择可用模型。"+e.message;}
        catch(const Json::exception&){warning="已登录，但模型目录格式异常，请稍后刷新。";}
    }else warning="已登录，但未获套餐使用权限。请编辑账号重新授权。";
    require(!cancel,"已取消登录");
    d.exec("BEGIN IMMEDIATE");
    auto id=owner;
    if(id.empty()){
        id=Query(d,"INSERT INTO profiles(name,model,proxy) VALUES(?,?,?) RETURNING id",
                 {profile.name,profile.model,profile.proxy}).one();
        Query(d,"INSERT INTO chatgpt_profiles(owner) VALUES(?)",{id}).next();
    }else Query(d,"UPDATE profiles SET name=?,model=?,proxy=? WHERE id=?",{profile.name,profile.model,profile.proxy,id}).next();
    const bool welcomed=binding.value("welcomed",false);
    if(granted(data) && !welcomed){
        if(!warning.empty()) warning+="\n\n";
        warning+="正在使用 ChatGPT 套餐。发送消息会使用套餐额度或点数，可在用量页面管理限额。";
    }
    storeSecret(d,id,vault,{{"client",issued},{"sub",sub},{"welcomed",welcomed || granted(data)}},true);
    storeSecret(d,id,vault,data,false);
    return id;
}
void connectGPT(Db& d,const Text& owner,Request& req,const Vault& vault,const Transport& send,const std::atomic_bool& cancel){
    auto data=readSecret(d,owner,vault,false);
    require(!data.empty(),"请先登录 ChatGPT");
    require(granted(data),"请编辑账号，授权使用 ChatGPT 套餐");
    require(data.at("proxy")==req.proxy,"代理设置已变化，请重新登录");
    req.proxyAuth=data.at("auth");
    if(data.at("expires").get<int64_t>()<=std::time(nullptr)+60){
        auto binding=readSecret(d,owner,vault,true);
        if(data.value("refresh","").empty()){
            clearSession(d,owner);
            throw Error{"请重新登录 ChatGPT",false,true};
        }
        try{
            auto token=call(req,Service::Token,{{"grant_type","refresh_token"},{"client_id",binding.at("client")},
                            {"refresh_token",data.at("refresh")},{"resource",resource}},send,cancel);
            data=session(token,data,req);
            storeSecret(d,owner,vault,data,false);
        }catch(const Error& e){
            if(e.expired) clearSession(d,owner);
            throw;
        }
        require(granted(data),"请重新授权使用 ChatGPT 套餐");
    }
    req.key=data.at("access");
    req.service=Service::ChatGPT;
}
void logoutGPT(Db& d,const Text& owner,const Vault& vault,const Transport& send,const std::atomic_bool& cancel,Text& warning){
    try{
        auto data=readSecret(d,owner,vault,false);
        if(!data.value("refresh","").empty()){
            auto binding=readSecret(d,owner,vault,true);
            Request req;
            req.proxy=data.at("proxy");
            req.proxyAuth=data.at("auth");
            for(int attempt=0;;++attempt){
                try{
                    call(req,Service::Revoke,{{"token",data.at("refresh")},{"token_type_hint","refresh_token"},
                         {"client_id",binding.at("client")}},send,cancel);
                    break;
                }catch(const Error& e){
                    if(cancel || attempt || !e.retryable) throw;
                    std::this_thread::sleep_for(std::chrono::milliseconds(500));
                }
            }
        }
    }catch(...){warning="本机已退出，未确认远程撤销。请在 ChatGPT 设置中断开此应用。";}
    clearSession(d,owner);
}
namespace {
// Extract the portable pieces of a signed-in ChatGPT account. Proxy material is
// local-only and must never leave this device.
Json portableGPT(Db& d,const Text& owner,const Vault& vault,Text& client,Text& sub){
    auto binding=readSecret(d,owner,vault,true);
    auto current=readSecret(d,owner,vault,false);
    require(!binding.empty() && !current.empty() && granted(current),"请先完成 ChatGPT 套餐授权");
    client=field(binding,"client",256);sub=field(binding,"sub",512);
    auto access=field(current,"access",32768),refresh=field(current,"refresh",32768);
    require(access.find_first_not_of(Text(alphabet)+"-._~+/=")==Text::npos &&
            refresh.find_first_not_of(Text(alphabet)+"-._~+/=")==Text::npos &&
            current.at("expires").is_number_integer() && current.at("expires").get<int64_t>()>0,
            "ChatGPT 登录凭据无效，请重新登录");
    Json portableBinding={{"client",client},{"sub",sub},{"welcomed",binding.value("welcomed",false)}};
    Json portableSession={{"access",access},{"refresh",refresh},{"expires",current.at("expires")},
                          {"scope",field(current,"scope",1024,true)}};
    return {{"binding",std::move(portableBinding)},{"session",std::move(portableSession)}};
}
void validateGPT(const Json& exportedBinding,const Json& exportedSession,Text& client,Text& sub,
                 Json& binding,Json& current){
    require(exportedBinding.is_object() && exportedBinding.size()==3 &&
            exportedSession.is_object() && exportedSession.size()==4,"登录凭据格式无效");
    client=field(exportedBinding,"client",256);sub=field(exportedBinding,"sub",512);
    require(client!=dynamic && client.find_first_not_of(Text(alphabet)+"-_.:")==Text::npos,
            "ChatGPT 注册信息无效");
    auto access=field(exportedSession,"access",32768),refresh=field(exportedSession,"refresh",32768);
    require(access.find_first_not_of(Text(alphabet)+"-._~+/=")==Text::npos &&
            refresh.find_first_not_of(Text(alphabet)+"-._~+/=")==Text::npos,
            "ChatGPT 登录令牌格式无效");
    require(exportedSession.at("expires").is_number_integer(),"ChatGPT 登录有效期无效");
    auto expires=exportedSession.at("expires").get<int64_t>();
    require(expires>0,"ChatGPT 登录有效期无效");
    auto scope=field(exportedSession,"scope",1024,true);
    current={{"access",access},{"refresh",refresh},{"expires",expires},{"scope",scope},
             {"auth",""},{"proxy",""}};
    require(granted(current),"凭据没有 ChatGPT 套餐权限");
    binding={{"client",client},{"sub",sub},{"welcomed",exportedBinding.at("welcomed").get<bool>()}};
}
Text importGPTAccount(Db& d,const Text& name,const Json& binding,const Json& session,const Vault& vault,
                      bool match,bool& created){
    require(binding.is_object() && session.is_object(),"登录凭据格式无效");
    auto client=binding.at("client").get<Text>(),sub=binding.at("sub").get<Text>();
    Text owner;
    Query existing(d,match?"SELECT owner,binding FROM chatgpt_profiles WHERE binding IS NOT NULL":
                           "SELECT owner,binding FROM chatgpt_profiles WHERE 0");
    while(existing.next()){
        auto saved=vault(false,existing.get(0)+"/binding",existing.get(1));
        auto previous=parse(saved);
        if(previous.value("sub","")==sub && previous.value("client","")==client){
            owner=existing.get(0);break;
        }
    }
    if(!owner.empty()){
        storeSecret(d,owner,vault,binding,true);
        storeSecret(d,owner,vault,session,false);
        created=false;
        return owner;
    }
    Profile profile(Json{{"name",name},{"model","choose-model"},{"proxy",""}});
    owner=Query(d,"INSERT INTO profiles(name,model,proxy) VALUES(?,?,?) RETURNING id",
                {uniqueAccountName(d,profile.name),profile.model,profile.proxy}).one();
    Query(d,"INSERT INTO chatgpt_profiles(owner) VALUES(?)",{owner}).next();
    storeSecret(d,owner,vault,binding,true);
    storeSecret(d,owner,vault,session,false);
    created=true;
    return owner;
}
}
Json exportChatGPTCredential(Db& d,const Text& owner,const Vault& vault){
    require(!owner.empty() && chatGPT(d,owner),"仅支持导出 ChatGPT 登录凭据");
    Query profile(d,"SELECT name FROM profiles WHERE id=?",{owner});
    require(profile.next(),"账号不存在");
    Text client,sub;
    auto portable=portableGPT(d,owner,vault,client,sub);
    return {{"format","my-grok-native-session"},{"version",1},{"name",profile.get(0)},
            {"binding",std::move(portable.at("binding"))},{"session",std::move(portable.at("session"))}};
}
Json bundleGPTItem(Db& d,const Text& owner,const Vault& vault){
    require(!owner.empty() && chatGPT(d,owner),"仅支持导出 ChatGPT 登录凭据");
    Query profile(d,"SELECT name FROM profiles WHERE id=?",{owner});
    require(profile.next(),"账号不存在");
    Text client,sub;
    auto portable=portableGPT(d,owner,vault,client,sub);
    return {{"type","chatgpt"},{"name",profile.get(0)},
            {"identity",digestHex("chatgpt:"+sub)},{"binding",std::move(portable.at("binding"))},
            {"session",std::move(portable.at("session"))}};
}
Text importChatGPTCredential(Db& d,const Json& transfer,const Vault& vault){
    require(transfer.is_object() && transfer.size()==5 &&
            transfer.value("format","")=="my-grok-native-session" && transfer.value("version",0)==1,
            "无法识别 ChatGPT 登录凭据文件");
    Profile profile(Json{{"name",field(transfer,"name",96)},{"model","choose-model"},{"proxy",""}});
    const auto& exportedBinding=transfer.at("binding");
    const auto& exportedSession=transfer.at("session");
    Text client,sub;Json binding,current;
    validateGPT(exportedBinding,exportedSession,client,sub,binding,current);
    bool created=false;
    return importGPTAccount(d,profile.name,binding,current,vault,false,created);
}
Text importBundleGPTItem(Db& d,const Json& item,const Vault& vault,bool& created){
    require(item.is_object() && item.size()==5 && item.value("type","")=="chatgpt",
            "ChatGPT 凭据项无效");
    Profile profile(Json{{"name",field(item,"name",96)},{"model","choose-model"},{"proxy",""}});
    const auto& exportedBinding=item.at("binding");
    const auto& exportedSession=item.at("session");
    Text client,sub;Json binding,current;
    validateGPT(exportedBinding,exportedSession,client,sub,binding,current);
    require(field(item,"identity",64)==digestHex("chatgpt:"+sub),"ChatGPT 凭据指纹不匹配");
    return importGPTAccount(d,profile.name,binding,current,vault,true,created);
}
}
