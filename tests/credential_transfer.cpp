#include "engine.hpp"
#include <cstdio>
#include <stdexcept>

using namespace native;
#define CHECK(x) do { if(!(x)) throw std::runtime_error("credential transfer failed at line "+std::to_string(__LINE__)); } while(false)

namespace {
Vault deviceVault(const Text& device){
    return [device](bool seal,const Text& owner,const Text& data){
        auto marker=device+"/"+owner+"\n";
        if(seal) return marker+data;
        CHECK(data.rfind(marker,0)==0);
        return data.substr(marker.size());
    };
}
}

int main(){
    const char* desktopDb="credential_desktop.db";
    const char* androidDb="credential_android.db";
    const char* invalidDb="credential_invalid.db";
    for(auto path:{desktopDb,androidDb,invalidDb}) std::remove(path);
    std::atomic_bool cancel{false};
    auto desktop=deviceVault("windows");
    auto android=deviceVault("android");
    auto noOutput=[](const Text&){};
    auto save=run(desktopDb,
        Json{{"op","save"},{"name","Desktop Grok"},{"model","grok-4.7"},
             {"proxy","http://localhost:9000"},{"auth","proxy-user:proxy-password"},
             {"key","xai-test-key"}}.dump(),desktop,noOutput,cancel);
    CHECK(!save.contains("error"));
    auto owner=save.at("owner").get<Text>();

    const Text password="transfer-password-2026";
    auto exported=run(desktopDb,
        Json{{"op","export"},{"owner",owner},{"credential","grok_api"},{"password",password}}.dump(),
        desktop,noOutput,cancel);
    CHECK(!exported.contains("error") && exported.at("backup").at("format")=="my-grok-encrypted");
    CHECK(exported.dump().find("xai-test-key")==Text::npos);
    CHECK(exported.dump().find("proxy-user")==Text::npos);

    auto payload="LOCKED\n"+password+"\n"+exported.at("backup").dump();
    auto imported=run(androidDb,payload,android,noOutput,cancel);
    CHECK(!imported.contains("error") && imported.at("summary").get<Text>().find("Grok API Key")!=Text::npos);
    CHECK(imported.at("accounts").size()==1);
    CHECK(imported.at("accounts")[0].at("name")=="Desktop Grok");
    CHECK(imported.at("accounts")[0].at("model")=="grok-4.7");
    CHECK(imported.at("accounts")[0].at("route")=="直连");

    Text usedKey,usedProxy,usedAuth;
    Transport transport=[&](const Request& request,const Sink& emit,const std::atomic_bool&){
        usedKey=request.key;usedProxy=request.proxy;usedAuth=request.proxyAuth;
        CHECK(request.models);
        emit(R"({"data":[{"id":"grok-4.7"}]})");
    };
    auto importedOwner=imported.at("owner").get<Text>();
    auto models=run(androidDb,Json{{"op","models"},{"owner",importedOwner}}.dump(),
                    android,noOutput,cancel,transport);
    CHECK(!models.contains("error") && models.at("models").size()==1);
    CHECK(usedKey=="xai-test-key" && usedProxy.empty() && usedAuth.empty());

    auto rejected=run(invalidDb,"LOCKED\nwrong-transfer-password\n"+exported.at("backup").dump(),
                      android,noOutput,cancel);
    CHECK(rejected.contains("error"));
    auto invalidState=run(invalidDb,Json{{"op","view"}}.dump(),android,noOutput,cancel);
    CHECK(invalidState.at("accounts").empty());

    // --- Multi-account credential bundle (Grok API accounts) ---------------
    const char* bundleDb="credential_bundle.db";
    const char* bundleTargetDb="credential_bundle_target.db";
    for(auto path:{bundleDb,bundleTargetDb}) std::remove(path);
    auto addKey=[&](const char* path,const char* name,const char* key,const char* model){
        auto r=run(path,Json{{"op","save"},{"name",name},{"model",model},
                             {"proxy",""},{"key",key}}.dump(),desktop,noOutput,cancel);
        CHECK(!r.contains("error"));
        return r.at("owner").get<Text>();
    };
    addKey(bundleDb,"Work API","xai-bundle-key-1","grok-4.7");
    addKey(bundleDb,"Personal API","xai-bundle-key-2","grok-4.7");
    // A web account has no portable credential and must be skipped.
    run(bundleDb,Json{{"op","saveWeb"},{"name","Web record"}}.dump(),desktop,noOutput,cancel);
    auto bundle=run(bundleDb,Json{{"op","export"},{"credentials",true},{"password",password}}.dump(),
                    desktop,noOutput,cancel);
    CHECK(!bundle.contains("error") && bundle.at("backup").at("format")=="my-grok-encrypted");
    CHECK(bundle.dump().find("xai-bundle-key")==Text::npos);
    auto bundlePayload="LOCKED\n"+password+"\n"+bundle.at("backup").dump();
    auto bundleImported=run(bundleTargetDb,bundlePayload,android,noOutput,cancel);
    CHECK(!bundleImported.contains("error"));
    CHECK(bundleImported.at("summary").get<Text>().find("新增 2 个账号")!=Text::npos);
    CHECK(bundleImported.at("accounts").size()==2);
    bool sawFirst=false,sawSecond=false;
    for(auto& a:bundleImported.at("accounts")){
        if(a.at("name")=="Work API") sawFirst=true;
        if(a.at("name")=="Personal API") sawSecond=true;
    }
    CHECK(sawFirst && sawSecond);

    // Re-importing the same bundle must overwrite by identity, not duplicate.
    auto reimported=run(bundleTargetDb,bundlePayload,android,noOutput,cancel);
    CHECK(!reimported.contains("error"));
    CHECK(reimported.at("summary").get<Text>().find("新增 0 个账号")!=Text::npos);
    CHECK(reimported.at("summary").get<Text>().find("更新 2 个账号")!=Text::npos);
    CHECK(reimported.at("accounts").size()==2);

    // A new account in a second bundle is added while the matched one updates.
    auto mixed=run(bundleDb,Json{{"op","save"},{"name","Extra API"},{"model","grok-4.7"},
                                 {"proxy",""},{"key","xai-bundle-key-3"}}.dump(),desktop,noOutput,cancel);
    CHECK(!mixed.contains("error"));
    auto bundle2=run(bundleDb,Json{{"op","export"},{"credentials",true},{"password",password}}.dump(),
                     desktop,noOutput,cancel);
    auto bundle2Imported=run(bundleTargetDb,"LOCKED\n"+password+"\n"+bundle2.at("backup").dump(),
                             android,noOutput,cancel);
    CHECK(!bundle2Imported.contains("error"));
    CHECK(bundle2Imported.at("summary").get<Text>().find("新增 1 个账号")!=Text::npos);
    CHECK(bundle2Imported.at("summary").get<Text>().find("更新 2 个账号")!=Text::npos);
    CHECK(bundle2Imported.at("accounts").size()==3);

    // Credentials export must be encrypted and cannot be requested unencrypted.
    auto unencrypted=run(bundleDb,Json{{"op","export"},{"credentials",true}}.dump(),
                         desktop,noOutput,cancel);
    CHECK(unencrypted.contains("error"));
    for(auto path:{bundleDb,bundleTargetDb}) std::remove(path);
    for(auto path:{desktopDb,androidDb,invalidDb}) std::remove(path);
}
