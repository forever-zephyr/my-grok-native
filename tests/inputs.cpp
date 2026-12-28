#include "engine.hpp"
#include "preview.hpp"
#include <cstdio>
#include <iostream>
#include <stdexcept>
using namespace native;
#define CHECK(x) do{if(!(x)) throw std::runtime_error("failed on line "+std::to_string(__LINE__));}while(false)

int main(){
    CHECK(previewSample(1,1)==1 && previewSample(1280,10)==1 && previewSample(1281,1)==2);
    CHECK(previewSample(4000,6000)==8 && previewSample(6001,4000)==0);
    CHECK(previewSample(16384,1)==16 && previewSample(16385,1)==0);
    CHECK(previewSample(0,1)==0 && previewSample(-1,1)==0 && previewSample(INT64_MAX,INT64_MAX)==0);
    CHECK(pictureFormat("bad.png").empty() && pictureFormat("RIFF").empty());
    CHECK(pictureFormat("RIFF1234WEBPabcdef")=="image/webp");
    CHECK(pictureFormat("\xff\xd8\xff" "123456789")=="image/jpeg");
    const char* db="inputs.db";
    std::remove(db);
    std::atomic_bool stop{false};
    int uploads=0,deletes=0,requests=0;
    bool fail=false,failDelete=false,cancel=false,expired=false,incomplete=false;
    Text deleteBody;
    Json sent;
    Vault vault=[](bool,const Text&,const Text& bytes){return bytes;};
    Transport fake=[&](const Request& req,const Sink& write,const std::atomic_bool& flag){
        CHECK(req.key=="fixture" && req.proxy=="http://proxy:3128" && req.proxyAuth=="name:password");
        if(req.file){
            CHECK(req.filename=="document3.pdf" && req.mime=="application/pdf" && *req.file=="%PDF-sample");
            ++uploads;
            write(expired?R"({"id":"file_sample","created_at":1799996400,"expires_at":null})":
                          R"({"id":"file_sample","created_at":1799996400,"expires_at":1800000000})");
        }else if(!req.removeId.empty()){
            CHECK(req.removeId=="file_sample" && !flag); ++deletes;
            if(failDelete) throw Error{"delete failed"};
            write(deleteBody);
        }else{
            ++requests;
            sent=Json::parse(req.body);
            if(fail) throw Error{"offline"};
            if(cancel) stop=true;
            write("data: {\"type\":\"response.output_text.delta\",\"delta\":\"Summary\"}\n\n");
            if(incomplete) return;
            write(R"(data: {"type":"response.completed","response":{"citations":["https://example.org/test","https://example.org/third",null],"usage":{"input_tokens":12,"output_tokens":3,"total_tokens":15,"num_server_side_tools_used":1},"output":[{"content":[{"annotations":[{"type":"url_citation","url":"https://example.org/test","title":"Reference"},{"type":"url_citation","url":"file:///ignored"},{"type":"url_citation","url":null},{"type":null},{"type":"url_citation","url":"https://example.org/other","title":null}]}]}]}})");
        }
    };
    auto execute=[&](Json cmd,std::vector<Text> files={}){
        return run(db,cmd.dump(),vault,[](const Text&){},stop,fake,files);
    };
    auto profile=execute({{"op","save"},{"model","grok-4.7"},{"key","fixture"},{"name","sample"},
        {"proxy","http://proxy:3128"},{"auth","name:password"}});
    Json q={{"op","send"},{"owner",profile.at("owner")},{"text","help"},{"files",{"a.txt","b.png","private.pdf"}},
            {"tools",{"web_search","x_search","code_interpreter"}}};
    std::vector<Text> files={"confidential-body",Text("\x89PNG\r\n\x1a\n")+Text(25,'x'),"%PDF-sample"};
    auto result=execute(q,files);
    CHECK(!result.contains("error") && requests==1 && uploads==1 && deletes==1);
    CHECK(sent["tools"].size()==3 && sent["store"]==false);
    auto& parts=sent["input"][0]["content"];
    CHECK(parts[0]["type"]=="input_text" && parts[1]["image_url"].get<Text>().find("data:image/png;base64,")==0);
    CHECK(parts[2]["file_id"]=="file_sample" && parts[3]["text"]=="help");
    auto info=result.at("turns")[0]["info"];
    CHECK(info["usage"]["total_tokens"]==15 && info["sources"].size()==3 && info["sources"][1]["title"]=="" && info["files"].size()==3);
    Json file=execute({{"op","export"}}).at("backup");
    CHECK(file.dump().find("confidential-body")==Text::npos && file.dump().find("file_sample")==Text::npos);
    auto imported=execute({{"op","import"},{"backup",file}});
    CHECK(imported.at("accounts").size()==2);
    auto next=execute({{"op","send"},{"owner",profile["owner"]},{"chat",result["chat"]},{"text","again"}});
    CHECK(!next.contains("error") && !sent.contains("tools") && sent.dump().find("confidential-body")==Text::npos);
    auto invalid=q;
    invalid["tools"]={"unregistered"};
    CHECK(execute(invalid,files).contains("error") && uploads==1);
    CHECK(execute(q,{"bad","fake","%PDF-sample"}).contains("error") && uploads==1);
    fail=true;
    CHECK(execute(q,files).contains("error") && deletes==2);
    fail=false;cancel=true;
    CHECK(execute(q,files).contains("error") && deletes==3);
    cancel=false;stop=false;failDelete=true;
    CHECK(execute(q,files).contains("warning") && deletes==4);
    failDelete=false;
    deleteBody=R"({"deleted":false})";
    CHECK(execute(q,files).contains("warning") && deletes==5);
    deleteBody=R"({"deleted":true,"id":"file_sample"})";
    auto confirmed=execute(q,files);
    CHECK(!confirmed.contains("warning") && !confirmed.contains("error") && deletes==6);
    expired=true;
    int previous=requests;
    CHECK(execute(q,files).contains("error") && requests==previous && deletes==7);
    expired=false;
    incomplete=true;
    deleteBody=R"({"deleted":false})";
    auto interrupted=execute(q,files);
    CHECK(interrupted.at("error").get<Text>().find("删除失败")!=Text::npos && deletes==8);
    std::remove(db);
    std::cout<<"Multimodal input, hosted tools, citations, privacy and file cleanup passed\n";
}
