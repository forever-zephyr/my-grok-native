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
    for(auto path:{desktopDb,androidDb,invalidDb}) std::remove(path);
}
