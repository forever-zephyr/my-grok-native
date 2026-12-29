#include "chatgpt.hpp"
#include <curl/curl.h>
#include <mbedtls/base64.h>
#include <mbedtls/ctr_drbg.h>
#include <mbedtls/entropy.h>
#include <mbedtls/rsa.h>
#include <mbedtls/sha256.h>
#include <ctime>
#include <cstdio>
#include <stdexcept>
#include <thread>
using namespace native;
#define CHECK(x) do {if(!(x)) throw std::runtime_error("ChatGPT check failed at line "+std::to_string(__LINE__));} while(false)

namespace {
using Byte=unsigned char;
Text encode(const Text& input){
    Text out(input.size()*2+8,0);
    size_t len=0;
    CHECK(!mbedtls_base64_encode((Byte*)out.data(),out.size(),&len,(const Byte*)input.data(),input.size()));
    out.resize(len);
    while(out.back()=='=') out.pop_back();
    std::replace(out.begin(),out.end(),'+','-');
    std::replace(out.begin(),out.end(),'/','_');
    return out;
}
Text digest(const Text& input){
    Text hash(32,0);
    CHECK(!mbedtls_sha256((const Byte*)input.data(),input.size(),(Byte*)hash.data(),0));
    return hash;
}
struct Signer {
    mbedtls_entropy_context entropy;
    mbedtls_ctr_drbg_context rng;
    mbedtls_rsa_context rsa;
    Json keys;
    Signer(){
        mbedtls_entropy_init(&entropy);
        mbedtls_ctr_drbg_init(&rng);
        mbedtls_rsa_init(&rsa);
        CHECK(!mbedtls_ctr_drbg_seed(&rng,mbedtls_entropy_func,&entropy,nullptr,0));
        CHECK(!mbedtls_rsa_gen_key(&rsa,mbedtls_ctr_drbg_random,&rng,2048,65537));
        Text n(256,0);
        CHECK(!mbedtls_rsa_export_raw(&rsa,(Byte*)n.data(),n.size(),nullptr,0,nullptr,0,nullptr,0,nullptr,0));
        keys["keys"].push_back({{"kid","test"},{"n",encode(n)},{"e","AQAB"},{"kty","RSA"}});
    }
    Text sign(Json claims,bool bad){
        auto payload=encode(R"({"kid":"test","alg":"RS256"})")+"."+encode(claims.dump());
        Text sig(256,0);
        auto hash=digest(payload);
        CHECK(!mbedtls_rsa_rsassa_pkcs1_v15_sign(&rsa,mbedtls_ctr_drbg_random,&rng,MBEDTLS_MD_SHA256,32,
                                                 (const Byte*)hash.data(),(Byte*)sig.data()));
        if(bad) sig[0]^=1;
        return payload+"."+encode(sig);
    }
    ~Signer(){mbedtls_rsa_free(&rsa);mbedtls_ctr_drbg_free(&rng);mbedtls_entropy_free(&entropy);}
};
Text parameter(const Text& url,const Text& key){
    auto start=url.find(key+"=");
    CHECK(start!=Text::npos);
    start+=key.size()+1;
    auto value=url.substr(start,url.find('&',start)-start);
    auto unescaped=curl_easy_unescape(nullptr,value.c_str(),int(value.size()),nullptr);
    CHECK(unescaped);
    Text result(unescaped);
    curl_free(unescaped);
    return result;
}
void visit(const Text& url){
    CURL* h=curl_easy_init();
    if(!h) return;
    curl_easy_setopt(h,CURLOPT_URL,url.c_str());
    curl_easy_setopt(h,CURLOPT_PROXY,"");
    curl_easy_setopt(h,CURLOPT_TIMEOUT,3L);
    curl_easy_setopt(h,CURLOPT_WRITEFUNCTION,+[](char*,size_t a,size_t b,void*)->size_t{return a*b;});
    curl_easy_perform(h);
    curl_easy_cleanup(h);
}
}
int main(){
    CHECK(curl_global_init(CURL_GLOBAL_DEFAULT)==CURLE_OK);
    Signer signer;
    const char* path="chatgpt.db";
    std::remove(path);
    std::atomic_bool cancel{false};
    Text mode,redirect,nonce,challenge,host,output,client,previousState;
    std::thread callback;
    int refresh=0,revokes=0,calls=0;
    bool portableRequests=false;
    Sink browser=[&](const Text& url){
        CHECK(url.rfind("https://auth.openai.com/api/accounts/authorize?",0)==0);
        CHECK(parameter(url,"code_challenge_method")=="S256");
        auto thisHost=parameter(url,"ext_agent_host_id");
        CHECK(thisHost.rfind("urn:uuid:",0)==0 && (host.empty() || host==thisHost));
        host=thisHost;
        redirect=parameter(url,"redirect_uri");
        CHECK(redirect.rfind("http://127.0.0.1:",0)==0 && redirect.find("/auth/callback")!=Text::npos);
        challenge=parameter(url,"code_challenge");
        nonce=parameter(url,"nonce");
        auto state=parameter(url,"state");
        CHECK(state.size()>=43 && state!=previousState);
        previousState=state;
        auto id=parameter(url,"client_id");
        if(id=="dynamic_agent_client"){
            CHECK(parameter(url,"agent_name_hint")=="My Grok Native");
            client=mode=="limited"?"second":"issued";
        }else CHECK(id=="issued" && url.find("agent_name_hint")==Text::npos);
        auto target=redirect+"?state="+state+(mode=="denied"?"&error=access_denied":"&code=abc%2B123");
        if(id=="dynamic_agent_client") target+="&client_id="+client;
        else if(mode=="wrong-id") target+="&client_id=other";
        if(mode=="cancel"){cancel=true;return;}
        callback=std::thread([=]{
            visit(redirect+"?state=wrong&error=access_denied");
            visit(target+"&state="+state);
            visit(target);
        });
    };
    Transport mock=[&](const Request& r,const Sink& sink,const std::atomic_bool&){
        ++calls;
        CHECK(!r.local && !r.file);
        if(portableRequests) CHECK(r.proxy.empty() && r.proxyAuth.empty());
        else CHECK(r.proxy=="http://localhost:9000" && r.proxyAuth=="user:fixture");
        if(r.service!=Service::ChatGPT) CHECK(r.key.empty());
        if(r.service==Service::Keys){sink(signer.keys.dump());return;}
        if(r.service==Service::Revoke){
            ++revokes;
            CHECK(parameter(r.body,"token_type_hint")=="refresh_token");
            if(mode=="offline") throw Error{"offline",true};
            CHECK(parameter(r.body,"token")=="rotated");
            return;
        }
        if(r.service==Service::Token){
            CHECK(parameter(r.body,"client_id")==client && parameter(r.body,"resource")=="https://api.openai.com/v1");
            if(parameter(r.body,"grant_type")=="refresh_token"){
                CHECK(r.body.find("scope=")==Text::npos && parameter(r.body,"refresh_token")=="fresh");
                ++refresh;
                if(mode=="network") throw Error{"temporarily offline",true};
                if(mode=="invalid-grant") throw Error{"sign in again",false,true};
                sink(R"({"token_type":"Bearer","access_token":"renewed","refresh_token":"rotated","expires_in":3600})");
                return;
            }
            CHECK(parameter(r.body,"redirect_uri")==redirect && parameter(r.body,"code")=="abc+123");
            CHECK(encode(digest(parameter(r.body,"code_verifier")))==challenge);
            Json claims={{"nonce",mode=="nonce"?"bad":nonce},{"aud",mode=="aud"?"bad":client},
                         {"sub",mode=="other"?"wrong":"subject"},{"iss","https://auth.openai.com"},
                         {"exp",std::time(nullptr)+(mode=="expired"?-30:600)}};
            Json token={{"token_type","Bearer"},{"access_token","fixture-access"},{"expires_in",15},{"refresh_token","fresh"},
                        {"id_token",signer.sign(claims,mode=="signature")},
                        {"scope",mode=="limited"?"openid":"openid resource.invoke chatgpt.tokens.use.direct"}};
            sink(token.dump());return;
        }
        CHECK(r.service==Service::ChatGPT);
        if(r.models){
            CHECK(r.key=="fixture-access" || r.key=="renewed");
            sink(R"({"models":[{"slug":"x","visibility":"hidden"},{"slug":"z","visibility":"list","display_name":"First"},{"slug":"a","visibility":"list","display_name":"Second"}]})");
            return;
        }
        auto body=Json::parse(r.body);
        CHECK(r.key=="renewed" && body.at("store")==false && body.at("stream")==true &&
              body.at("input").is_array() && body.at("model")=="z" && !body.contains("tools"));
        sink("data: {\"type\":\"response.output_text.delta\",\"delta\":\"hello\"}\n\n");
        if(mode!="incomplete") sink("data: {\"type\":\"response.completed\"}\n\n");
    };
    auto execute=[&](Json cmd){
        auto result=run(path,cmd.dump(),[](bool seal,const Text& owner,const Text& data){
            if(seal) return owner+data;
            CHECK(data.rfind(owner,0)==0);
            return data.substr(owner.size());
        },[&](const Text& text){output+=text;},cancel,mock,{},browser);
        if(callback.joinable()) callback.join();
        cancel=false;
        return result;
    };
    Json login={{"op","loginGPT"},{"name","one"},{"proxy","http://localhost:9000"},{"auth","user:fixture"},{"consent",true}};
    auto local=execute({{"op","saveLocal"},{"name","local"},{"model","local"}}).at("owner");
    for(auto scenario:{"denied","cancel","signature","nonce","aud","expired"}){
        mode=scenario;
        CHECK(execute(login).contains("error"));
        CHECK(execute({{"op","view"}}).at("owner")==local);
    }
    mode.clear();
    auto result=execute(login);
    auto id=result.at("owner");
    CHECK(result.at("accounts")[1].at("ready")==true && result.at("accounts")[1].at("model")=="z");
    CHECK(result.contains("warning") && result.dump().find("fixture")==Text::npos);
    login["owner"]=id;login["auth"]="";
    for(auto scenario:{"wrong-id","other"}){mode=scenario;CHECK(execute(login).contains("error"));}
    mode.clear();
    auto models=execute({{"op","models"},{"owner",id}});
    CHECK(models.at("models")==Json::array({"z","a"}) && models.at("names").at("z")=="First");
    Json send={{"op","send"},{"owner",id},{"text","hi"}};
    CHECK(execute(send).contains("chat") && output=="hello" && refresh==1);
    const char* portablePath="chatgpt_portable.db";
    std::remove(portablePath);
    auto credential=execute({{"op","export"},{"owner",id},{"credential","chatgpt"},
                             {"password","chatgpt-transfer-password"}});
    CHECK(!credential.contains("error") && credential.at("backup").at("format")=="my-grok-encrypted");
    CHECK(credential.dump().find("renewed")==Text::npos && credential.dump().find("rotated")==Text::npos);
    auto portableVault=[](bool seal,const Text& owner,const Text& data){
        auto marker="android/"+owner+"\n";
        if(seal) return marker+data;
        CHECK(data.rfind(marker,0)==0);
        return data.substr(marker.size());
    };
    portableRequests=true;
    auto transferred=run(portablePath,
        "LOCKED\nchatgpt-transfer-password\n"+credential.at("backup").dump(),
        portableVault,[](const Text&){},cancel,mock);
    CHECK(!transferred.contains("error") && transferred.at("summary").get<Text>().find("ChatGPT")!=Text::npos);
    CHECK(transferred.at("accounts").size()==1 && transferred.at("accounts")[0].at("signedIn")==true);
    auto portableModels=run(portablePath,
        Json{{"op","models"},{"owner",transferred.at("owner")}}.dump(),
        portableVault,[](const Text&){},cancel,mock);
    portableRequests=false;
    CHECK(!portableModels.contains("error") && portableModels.at("models")==Json::array({"z","a"}));
    std::remove(portablePath);

    // --- Multi-account credential bundle (ChatGPT) --------------------------
    const char* bundlePath="chatgpt_bundle.db";
    std::remove(bundlePath);
    auto bundleCredential=execute({{"op","export"},{"credentials",true},
                                   {"password","chatgpt-transfer-password"}});
    CHECK(!bundleCredential.contains("error") && bundleCredential.at("backup").at("format")=="my-grok-encrypted");
    CHECK(bundleCredential.dump().find("renewed")==Text::npos && bundleCredential.dump().find("rotated")==Text::npos);
    portableRequests=true;
    auto bundleImported=run(bundlePath,
        "LOCKED\nchatgpt-transfer-password\n"+bundleCredential.at("backup").dump(),
        portableVault,[](const Text&){},cancel,mock);
    CHECK(!bundleImported.contains("error"));
    CHECK(bundleImported.at("summary").get<Text>().find("新增 1 个账号")!=Text::npos);
    CHECK(bundleImported.at("accounts").size()==1 && bundleImported.at("accounts")[0].at("signedIn")==true);
    auto bundleModels=run(bundlePath,
        Json{{"op","models"},{"owner",bundleImported.at("owner")}}.dump(),
        portableVault,[](const Text&){},cancel,mock);
    CHECK(!bundleModels.contains("error") && bundleModels.at("models")==Json::array({"z","a"}));
    // Re-import overwrites the same ChatGPT account by subject instead of adding one.
    auto bundleAgain=run(bundlePath,
        "LOCKED\nchatgpt-transfer-password\n"+bundleCredential.at("backup").dump(),
        portableVault,[](const Text&){},cancel,mock);
    CHECK(!bundleAgain.contains("error") && bundleAgain.at("accounts").size()==1);
    CHECK(bundleAgain.at("summary").get<Text>().find("更新 1 个账号")!=Text::npos);
    portableRequests=false;
    std::remove(bundlePath);
    mode="incomplete";CHECK(execute(send).contains("error"));
    int before=calls;
    send["tools"]=Json::array({"web_search"});
    CHECK(execute(send).contains("error"));
    CHECK(execute({{"op","probe"},{"owner",id}}).contains("error"));
    CHECK(execute({{"op","save"},{"owner",id}}).contains("error") && before==calls);
    auto backup=execute({{"op","export"},{"owner",id}}).at("backup");
    for(auto s:{"fixture","issued","subject","rotated","renewed","urn:uuid:"}) CHECK(backup.dump().find(s)==Text::npos);
    auto restored=execute({{"op","import"},{"backup",backup}});
    CHECK(restored.at("accounts").back().at("chatgpt")==true && restored.at("accounts").back().at("ready")==false);
    CHECK(execute({{"op","models"},{"owner",restored.at("owner")}}).contains("error") && before==calls);
    auto loggedOut=execute({{"op","logout"},{"owner",id}});
    CHECK(revokes==1 && !loggedOut.contains("warning") && loggedOut.at("accounts")[1].at("signedIn")==false);
    mode.clear();login["auth"]="user:fixture";auto again=execute(login);
    CHECK(again.at("owner")==id && !again.contains("warning"));
    mode="network";
    CHECK(execute({{"op","models"},{"owner",id}}).contains("retryable"));
    CHECK(execute({{"op","view"}}).at("accounts")[1].at("signedIn")==true);
    mode="invalid-grant";
    CHECK(execute({{"op","models"},{"owner",id}}).at("signedOut")==true);
    CHECK(execute({{"op","view"}}).at("accounts")[1].at("signedIn")==false);
    login.erase("owner");login["name"]="two";mode="limited";
    auto limited=execute(login);
    CHECK(limited.contains("warning") && limited.at("accounts").back().at("signedIn")==true);
    before=calls;
    CHECK(execute({{"op","models"},{"owner",limited.at("owner")}}).contains("error") && calls==before);
    mode="offline";
    CHECK(execute({{"op","deleteAccount"},{"owner",limited.at("owner")}}).contains("warning") && revokes==3);
    std::remove(path);
    curl_global_cleanup();
}
