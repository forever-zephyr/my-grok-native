#pragma once
#include <windows.h>
#include <richedit.h>
#include "engine.hpp"
#include <string>
#include <cstring>

namespace conversation {
inline void format(HWND log,const std::string& style){
    CHARFORMAT2W fmt{};
    fmt.cbSize=sizeof(fmt);
    fmt.dwMask=CFM_BOLD|CFM_ITALIC|CFM_STRIKEOUT|CFM_UNDERLINE|CFM_FACE|CFM_COLOR|CFM_SIZE|CFM_BACKCOLOR;
    fmt.dwEffects=CFE_AUTOCOLOR|CFE_AUTOBACKCOLOR;
    fmt.yHeight=style=="heading"?300:230;
    bool code=style=="keyword" || style=="code";
    lstrcpynW(fmt.szFaceName,code?L"Consolas":L"Microsoft YaHei UI",LF_FACESIZE);
    if(style=="heading" || style=="bold" || style=="boldItalic" || style=="keyword") fmt.dwEffects|=CFE_BOLD;
    if(style=="italic" || style=="boldItalic") fmt.dwEffects|=CFE_ITALIC;
    if(style=="link") fmt.dwEffects|=CFE_UNDERLINE;
    if(style=="strike") fmt.dwEffects|=CFE_STRIKEOUT;
    if(style=="link" || style=="quote" || style=="label" || style=="keyword"){
        fmt.dwEffects&=~CFE_AUTOCOLOR;
        fmt.crTextColor=style=="keyword"?RGB(110,43,149):RGB(12,93,114);
    }
    if(code){
        fmt.dwEffects&=~CFE_AUTOBACKCOLOR;
        fmt.crBackColor=RGB(235,241,248);
        if(style=="code"){
            fmt.dwEffects&=~CFE_AUTOCOLOR;
            fmt.crTextColor=RGB(23,44,64);
        }
    }
    SendMessageW(log,EM_SETCHARFORMAT,SCF_SELECTION,reinterpret_cast<LPARAM>(&fmt));
}

inline bool copy(HWND owner,const std::wstring& text){
    size_t bytes=(text.size()+1)*sizeof(wchar_t);
    HGLOBAL data=GlobalAlloc(GMEM_MOVEABLE,bytes);
    if(!data) return false;
    void* ptr=GlobalLock(data);
    if(!ptr){GlobalFree(data);return false;}
    std::memcpy(ptr,text.c_str(),bytes);
    GlobalUnlock(data);
    bool ok=false;
    if(OpenClipboard(owner)){
        ok=EmptyClipboard() && SetClipboardData(CF_UNICODETEXT,data)!=nullptr;
        CloseClipboard();
    }
    if(!ok) GlobalFree(data);
    return ok;
}
}
