#include "engine.hpp"
#include <jni.h>
#include <mutex>

namespace {
using namespace native;
std::atomic_bool cancelled{false};
std::mutex serial;
void check(JNIEnv* e) {
    if(e->ExceptionCheck()){
        e->ExceptionClear();
        throw Error{"系统密钥服务不可用，请重新填写 API Key"};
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
Java_dev_mygrok_nativeapp_Bridge_invoke(JNIEnv* e,jobject self,jbyteArray path,jbyteArray command) {
    try {
        std::lock_guard<std::mutex> lock(serial);
        cancelled=false;
        auto cls=e->GetObjectClass(self);
        auto vault=e->GetMethodID(cls,"vault","(Z[B[B)[B");
        auto delta=e->GetMethodID(cls,"delta","([B)V");
        check(e);
        auto raw=read(e,command);
        const bool exporting=raw.rfind("FILE\n",0)==0;
        if(exporting) {
            raw.erase(0,5);
            if(native::Json::parse(raw).value("op","")!="export") return nullptr;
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
        },cancelled);
        // The file path returns the original serialized bytes with a success marker.
        // Avoid rebuilding large backup trees on the managed heap.
        if(exporting && result.contains("backup")) return array(e,Text(1,'\0')+result.at("backup").dump());
        return array(e,result.dump());
    } catch(...) {
        if(e->ExceptionCheck()) e->ExceptionClear();
        return nullptr;
    }
}
