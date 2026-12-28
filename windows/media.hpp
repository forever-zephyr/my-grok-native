#pragma once
#include <windows.h>
#include <sapi.h>
#include <wrl/client.h>
#include <filesystem>
#include <fstream>
#include <set>
#include "engine.hpp"

namespace media {
using Microsoft::WRL::ComPtr;
using namespace native;
using Wide = std::wstring;
using Path = std::filesystem::path;
constexpr UINT Recognized=WM_APP+9;

class Speech {
    ComPtr<ISpVoice> voice;
    ComPtr<ISpRecognizer> recognizer;
    ComPtr<ISpRecoContext> context;
    ComPtr<ISpRecoGrammar> grammar;
public:
    bool listening() const { return grammar.Get()!=nullptr; }
    bool speaking() const {
        SPVOICESTATUS status{};
        return voice && SUCCEEDED(voice->GetStatus(&status,nullptr)) && status.dwRunningState!=SPRS_DONE;
    }
    void stop(){
        if(grammar) grammar->SetDictationState(SPRS_INACTIVE);
        grammar.Reset();context.Reset();recognizer.Reset();
        if(voice) voice->Speak(nullptr,SPF_PURGEBEFORESPEAK,nullptr);
        voice.Reset();
    }
    bool speak(const Wide& text){
        stop();
        if(FAILED(CoCreateInstance(__uuidof(SpVoice),nullptr,CLSCTX_ALL,IID_PPV_ARGS(voice.GetAddressOf())))) return false;
        return SUCCEEDED(voice->Speak(text.c_str(),SPF_ASYNC|SPF_IS_NOT_XML,nullptr));
    }
    bool dictate(HWND target){
        stop();
        if(FAILED(CoCreateInstance(__uuidof(SpSharedRecognizer),nullptr,CLSCTX_ALL,IID_PPV_ARGS(recognizer.GetAddressOf()))) ||
           FAILED(recognizer->CreateRecoContext(context.GetAddressOf())) ||
           FAILED(context->SetNotifyWindowMessage(target,Recognized,0,0)) ||
           FAILED(context->SetInterest(SPFEI(SPEI_RECOGNITION),SPFEI(SPEI_RECOGNITION))) ||
           FAILED(context->CreateGrammar(1,grammar.GetAddressOf())) ||
           FAILED(grammar->LoadDictation(nullptr,SPLO_STATIC)) ||
           FAILED(grammar->SetDictationState(SPRS_ACTIVE))){
            stop();return false;
        }
        return true;
    }
    Wide consume(){
        Wide text;
        SPEVENT event{};
        ULONG count=0;
        while(context && context->GetEvents(1,&event,&count)==S_OK && count){
            if(event.elParamType==SPET_LPARAM_IS_OBJECT && event.lParam){
                auto unknown=reinterpret_cast<IUnknown*>(event.lParam);
                ComPtr<ISpRecoResult> result;
                if(event.eEventId==SPEI_RECOGNITION && SUCCEEDED(unknown->QueryInterface(IID_PPV_ARGS(result.GetAddressOf())))){
                    LPWSTR words=nullptr;
                    if(SUCCEEDED(result->GetText(SP_GETWHOLEPHRASE,SP_GETWHOLEPHRASE,TRUE,&words,nullptr)) && words)
                        text+=words;
                    CoTaskMemFree(words);
                }
                unknown->Release();
            }
        }
        return text;
    }
};
inline std::vector<Text> read(const std::vector<Path>& paths,size_t remaining=MaxAttachments){
    std::vector<Text> files;
    for(auto& path:paths){
        auto n=std::filesystem::file_size(path);
        if(n==0 || n>remaining) throw Error{"附件不能为空，合计最多 8 MiB"};
        std::ifstream in(path,std::ios::binary);
        Text data(size_t(n),'\0');
        if(!in.read(data.data(),std::streamsize(n)) || in.peek()!=std::char_traits<char>::eof() || in.bad())
            throw Error{"附件已变更或无法读取，请重新选择"};
        files.push_back(std::move(data));
        remaining-=size_t(n);
    }
    return files;
}
inline int menu(HWND parent,HWND button,HMENU popup){
    RECT r{};GetWindowRect(button,&r);
    const int result=TrackPopupMenu(popup,TPM_RETURNCMD|TPM_NONOTIFY,r.left,r.bottom,0,parent,nullptr);
    DestroyMenu(popup);return result;
}
// Keep exactly the bytes selected by the user. Never reopen a path on preview or retry.
struct Batch {
    std::vector<Path> names;
    std::vector<Text> bytes;
    bool empty() const {return bytes.empty();}
    size_t size() const {return bytes.size();}
    void clear(){names.clear();bytes.clear();}
    void remove(size_t i){
        names.erase(names.begin()+i);
        bytes.erase(bytes.begin()+i);
    }
    void append(const std::vector<Path>& paths){
        if(paths.size()+size()>4) throw Error{"每次最多四个附件"};
        size_t left=MaxAttachments;
        for(const auto& part:bytes) left-=part.size();
        auto data=read(paths,left);
        std::vector<Path> added;
        for(auto& path:paths) added.push_back(path.filename());
        names.reserve(4);bytes.reserve(4);
        for(size_t i=0;i<data.size();++i){
            names.push_back(std::move(added[i]));
            bytes.push_back(std::move(data[i]));
        }
    }
};
inline bool canPreview(const Path& name){
    auto ext=name.extension().wstring();
    return !_wcsicmp(ext.c_str(),L".jpg") || !_wcsicmp(ext.c_str(),L".jpeg") || !_wcsicmp(ext.c_str(),L".png");
}
struct Selection {
    std::vector<Path> paths;
    int preview=-1;
};
inline Selection pick(HWND parent,HWND button,Batch& batch){
    if(!batch.empty()){
        auto popup=CreatePopupMenu();
        AppendMenuW(popup,MF_STRING|(batch.size()==4?MF_GRAYED:0),1,L"继续添加");
        for(size_t i=0;i<batch.size();++i){
            auto name=batch.names[i].wstring();
            for(auto& c:name) if(c==L'&') c=L'＆';
            AppendMenuW(popup,MF_SEPARATOR,0,nullptr);
            if(canPreview(batch.names[i])) AppendMenuW(popup,MF_STRING,20+i,(L"预览 · "+name).c_str());
            AppendMenuW(popup,MF_STRING,10+i,(L"移除 · "+name).c_str());
        }
        AppendMenuW(popup,MF_SEPARATOR,0,nullptr);
        AppendMenuW(popup,MF_STRING,2,L"清空附件");
        auto choice=menu(parent,button,popup);
        if(choice>=20 && size_t(choice-20)<batch.size()) return {{},choice-20};
        if(choice==2) batch.clear();
        if(choice>=10 && size_t(choice-10)<batch.size()) batch.remove(size_t(choice-10));
        if(choice!=1) return {};
    }
    wchar_t file[32768]{};
    OPENFILENAMEW dialog{sizeof(dialog)};
    dialog.hwndOwner=parent;
    dialog.lpstrFilter=L"图片、文档与文本\0*.png;*.jpg;*.jpeg;*.webp;*.pdf;*.docx;*.xlsx;*.pptx;*.txt;*.md;*.csv;*.json;*.log;*.xml;*.html;*.yaml;*.yml;*.py;*.cpp;*.h;*.c;*.js;*.ts;*.kt;*.java\0\0";
    dialog.lpstrFile=file;dialog.nMaxFile=32768;
    dialog.Flags=OFN_NOCHANGEDIR|OFN_PATHMUSTEXIST|OFN_FILEMUSTEXIST|OFN_ALLOWMULTISELECT|OFN_EXPLORER;
    if(!GetOpenFileNameW(&dialog)) return {};
    Path first(file);
    auto ptr=file+wcslen(file)+1;
    std::vector<Path> next;
    if(!*ptr) next.push_back(first);
    else while(*ptr){next.emplace_back(first/ptr);ptr+=wcslen(ptr)+1;}
    if(batch.size()+next.size()>4){MessageBoxW(parent,L"每次最多选择四个附件。",L"My Grok",MB_ICONINFORMATION);return {};}
    return {std::move(next),-1};
}
inline void toolMenu(HWND parent,HWND button,std::set<Text>& enabled){
    static const Text ids[]={"web_search","x_search","code_interpreter"};
    static const wchar_t* labels[]={L"网页搜索",L"X 搜索",L"代码解释器"};
    auto popup=CreatePopupMenu();
    AppendMenuW(popup,MF_GRAYED,0,L"本次使用云端工具，可能额外计费");
    for(int i=0;i<3;++i) AppendMenuW(popup,MF_STRING|(enabled.count(ids[i])?MF_CHECKED:0),i+1,labels[i]);
    AppendMenuW(popup,MF_STRING,4,L"全部关闭");
    auto choice=menu(parent,button,popup);
    if(choice>=1 && choice<=3){
        auto id=ids[choice-1];
        if(!enabled.erase(id)) enabled.insert(id);
    }else if(choice==4) enabled.clear();
}
}
