#include "engine.hpp"
#include "preview.hpp"
#include <jni.h>
#include <mutex>
#include <memory>
#include <unistd.h>

namespace {
using namespace native;
std::atomic_bool cancelled{false};
std::mutex serial;
void check(JNIEnv* e) {
    if(e->ExceptionCheck()){
        e->ExceptionClear();
        throw Error{"系统密钥服务不可用，请检查设备安全设置"};
    }
}
Text read(JNIEnv* e,jbyteArray bytes) {
    check(e);
    if(!bytes) throw Error{"无法读取数据"};
    Text s(e->GetArrayLength(bytes),'\0');
    e->GetByteArrayRegion(bytes,0,jsize(s.size()),reinterpret_cast<jbyte*>(s.data()));
    check(e);
    return s;
}
jbyteArray array(JNIEnv* e,const Text& s){
    auto a=e->NewByteArray(jsize(s.size()));
    check(e);
    e->SetByteArrayRegion(a,0,jsize(s.size()),reinterpret_cast<const jbyte*>(s.data()));
    check(e);
    return a;
}
}
extern "C" JNIEXPORT void JNICALL
Java_dev_mygrok_nativeapp_Bridge_cancel(JNIEnv*,jobject) {cancelled=true;}

extern "C" JNIEXPORT jbyteArray JNICALL
Java_dev_mygrok_nativeapp_Bridge_dispatch(JNIEnv* e,jobject self,jbyteArray path,jbyteArray command,jobjectArray payload) {
    try {
        std::lock_guard<std::mutex> lock(serial);
        cancelled=false;
        auto cls=e->GetObjectClass(self);
        auto vault=e->GetMethodID(cls,"vault","(Z[B[B)[B");
        auto browser=e->GetMethodID(cls,"browser","([B)V");
        auto delta=e->GetMethodID(cls,"delta","([B)V");
        check(e);
        auto raw=read(e,command);
        const bool exporting=raw.rfind("FILE\n",0)==0;
        size_t selectedCount=0;
        if(exporting) {
            raw.erase(0,5);
            const auto request=native::Json::parse(raw);
            const auto op=request.value("op","");
            if(op!="export" && op!="transcript" && op!="attachment") return nullptr;
            if(request.contains("ids")){
                const auto& ids=request.at("ids");
                if(op=="attachment" || !ids.is_array() || ids.empty() || ids.size()>50) return nullptr;
                selectedCount=ids.size();
            }
        }
        std::vector<Text> files;
        auto count=e->GetArrayLength(payload);
        if(count>4) return nullptr;
        size_t total=0;
        for(jsize i=0;i<count;++i){
            auto part=static_cast<jbyteArray>(e->GetObjectArrayElement(payload,i));
            check(e);
            if(!part || size_t(e->GetArrayLength(part))>MaxAttachments-total) return nullptr;
            files.push_back(read(e,part));
            total+=files.back().size();
            e->DeleteLocalRef(part);
        }
        auto result=run(read(e,path),raw,[&](bool seal,const Text& owner,const Text& value){
            auto id=array(e,owner), input=array(e,value);
            auto output=static_cast<jbyteArray>(e->CallObjectMethod(self,vault,jboolean(seal),id,input));
            Text data=read(e,output);
            e->DeleteLocalRef(id);e->DeleteLocalRef(input);e->DeleteLocalRef(output);
            return data;
        },[&](const Text& chunk){
            auto bytes=array(e,chunk);
            e->CallVoidMethod(self,delta,bytes);
            e->DeleteLocalRef(bytes);
            check(e);
        },cancelled,https,files,[&](const Text& url){
            auto bytes=array(e,url);
            e->CallVoidMethod(self,browser,bytes);
            e->DeleteLocalRef(bytes);
            if(e->ExceptionCheck()){
                e->ExceptionClear();
                throw Error{"无法打开系统浏览器，请检查默认浏览器设置"};
            }
        });
        if(selectedCount && !result.contains("error") && result.value("exportedChats",size_t(0))!=selectedCount)
            return array(e,R"({"error":"导出范围与选择不一致，请重新选择对话"})");
        // The file path returns the original serialized bytes with a success marker.
        // Avoid rebuilding large backup trees on the managed heap.
        if(exporting && result.contains("bytes")){
            const auto& binary=result.at("bytes").get_binary();
            auto output=e->NewByteArray(jsize(binary.size()+1));
            check(e);
            e->SetByteArrayRegion(output,1,jsize(binary.size()),reinterpret_cast<const jbyte*>(binary.data()));
            check(e);
            return output;
        }
        if(exporting && result.contains("markdown")) return array(e,Text(1,'\0')+result.at("markdown").get_ref<const Text&>());
        if(exporting && result.contains("backup")) return array(e,Text(1,'\0')+result.at("backup").dump());
        return array(e,result.dump());
    } catch(...) {
        if(e->ExceptionCheck()) e->ExceptionClear();
        return nullptr;
    }
}

extern "C" JNIEXPORT jbyteArray JNICALL
Java_dev_mygrok_nativeapp_Bridge_syncHistory(JNIEnv* e,jobject,jbyteArray path,jbyteArray owner,jbyteArray chat,jint fd){
    try{
        std::lock_guard<std::mutex> lock(serial);
        cancelled=false;
        int copy=dup(fd);
        std::unique_ptr<FILE,decltype(&std::fclose)> input(copy<0?nullptr:fdopen(copy,"rb"),std::fclose);
        if(!input && copy>=0) close(copy);
        auto result=syncChatGPT(read(e,path),read(e,owner),read(e,chat),input.get(),cancelled);
        return array(e,result.dump());
    }catch(...){
        if(e->ExceptionCheck()) e->ExceptionClear();
        return nullptr;
    }
}

extern "C" JNIEXPORT jint JNICALL
Java_dev_mygrok_nativeapp_Bridge_previewSample(JNIEnv*,jobject,jint width,jint height){
    return native::previewSample(width,height);
}
