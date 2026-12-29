#pragma once
#include <windows.h>
#include <richedit.h>
#include "engine.hpp"
#include <string>
#include <cstring>

namespace conversation {
struct Appearance {
    bool dark=false,loose=false,contrast=false;
    int scale=100;

    static Appearance read(const native::Json& prefs){
        Appearance result;
        auto theme=prefs.value("theme","system");
        result.loose=prefs.value("loose",false);
        result.scale=prefs.value("size",100);
        HIGHCONTRASTW hc{sizeof(hc)};
        result.contrast=SystemParametersInfoW(SPI_GETHIGHCONTRAST,sizeof(hc),&hc,0) && (hc.dwFlags&HCF_HIGHCONTRASTON);
        DWORD light=1,bytes=sizeof(light);
        if(theme=="system")
            RegGetValueW(HKEY_CURRENT_USER,L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                         L"AppsUseLightTheme",RRF_RT_REG_DWORD,nullptr,&light,&bytes);
        result.dark=!result.contrast && (theme=="dark" || (theme=="system" && !light));
        return result;
    }
    void prepare(HWND log) const {
        SendMessageW(log,EM_SETBKGNDCOLOR,contrast, dark?RGB(26,29,35):RGB(255,255,255));
        PARAFORMAT2 paragraph{};
        paragraph.cbSize=sizeof(paragraph);
        paragraph.dwMask=PFM_LINESPACING;
        paragraph.bLineSpacingRule=loose?1:0;
        SendMessageW(log,EM_SETPARAFORMAT,0,reinterpret_cast<LPARAM>(&paragraph));
    }
};

inline void format(HWND log,const std::string& style,const Appearance& view){
    CHARFORMAT2W fmt{};
    fmt.cbSize=sizeof(fmt);
    fmt.dwMask=CFM_BOLD|CFM_ITALIC|CFM_STRIKEOUT|CFM_UNDERLINE|CFM_FACE|CFM_COLOR|CFM_SIZE|CFM_BACKCOLOR;
    fmt.dwEffects=CFE_AUTOCOLOR|CFE_AUTOBACKCOLOR;
    fmt.yHeight=MulDiv(style=="heading"?300:230,view.scale,100);
    fmt.dwEffects&=~CFE_AUTOCOLOR;
    fmt.crTextColor=view.dark?RGB(232,235,241):RGB(28,32,38);
    bool code=style=="keyword" || style=="code";
    lstrcpynW(fmt.szFaceName,code?L"Consolas":L"Microsoft YaHei UI",LF_FACESIZE);
    if(style=="heading" || style=="bold" || style=="boldItalic" || style=="keyword") fmt.dwEffects|=CFE_BOLD;
    if(style=="italic" || style=="boldItalic") fmt.dwEffects|=CFE_ITALIC;
    if(style=="link") fmt.dwEffects|=CFE_UNDERLINE;
    if(style=="strike") fmt.dwEffects|=CFE_STRIKEOUT;
    if(style=="link" || style=="quote" || style=="label" || style=="keyword"){
        fmt.dwEffects&=~CFE_AUTOCOLOR;
        fmt.crTextColor=style=="keyword"?(view.dark?RGB(220,175,255):RGB(110,43,149)):
                                         (view.dark?RGB(130,217,235):RGB(12,93,114));
    }
    if(code){
        fmt.dwEffects&=~CFE_AUTOBACKCOLOR;
        fmt.crBackColor=view.dark?RGB(42,49,63):RGB(235,241,248);
        if(style=="code"){
            fmt.dwEffects&=~CFE_AUTOCOLOR;
            fmt.crTextColor=view.dark?RGB(227,237,255):RGB(23,44,64);
        }
    }
    if(view.contrast) fmt.dwEffects|=CFE_AUTOCOLOR|CFE_AUTOBACKCOLOR;
    SendMessageW(log,EM_SETCHARFORMAT,SCF_SELECTION,reinterpret_cast<LPARAM>(&fmt));
}

inline bool copy(HWND owner,const std::wstring& text,bool sensitive=false){
    size_t bytes=(text.size()+1)*sizeof(wchar_t);
    HGLOBAL data=GlobalAlloc(GMEM_MOVEABLE,bytes);
    if(!data) return false;
    void* ptr=GlobalLock(data);
    if(!ptr){GlobalFree(data);return false;}
    std::memcpy(ptr,text.c_str(),bytes);
    GlobalUnlock(data);
    bool ok=false;
    if(OpenClipboard(owner)){
        ok=EmptyClipboard()!=FALSE;
        if(ok && sensitive){
            const auto exclude=RegisterClipboardFormatW(L"ExcludeClipboardContentFromMonitorProcessing");
            auto marker=GlobalAlloc(GHND,sizeof(DWORD));
            ok=exclude && marker && SetClipboardData(exclude,marker)!=nullptr;
            if(!ok && marker) GlobalFree(marker);
        }
        if(ok) ok=SetClipboardData(CF_UNICODETEXT,data)!=nullptr;
        CloseClipboard();
    }
    if(!ok) GlobalFree(data);
    return ok;
}
}
