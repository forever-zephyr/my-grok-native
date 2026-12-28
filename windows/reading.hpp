#pragma once
#include "conversation.hpp"
#include <commctrl.h>
#include <algorithm>

namespace conversation {
using native::Json;
using native::Text;

inline std::wstring wide(const Text& value){
    int n=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,value.data(),int(value.size()),nullptr,0);
    std::wstring out(n,0);
    if(n) MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,value.data(),int(value.size()),out.data(),n);
    return out;
}

struct Reader {
    const Json& block;
    const Appearance& view;
    bool table,smoke;

    void details(HWND dialog,int index) const {
        const auto& rows=block.at("rows");
        if(index<0 || size_t(index+1)>=rows.size()) return;
        Text text;
        for(size_t col=0;col<rows[0].size();++col){
            if(col) text+="\r\n";
            text+=rows[0][col].get<Text>()+"  ·  "+rows[size_t(index+1)][col].get<Text>();
        }
        SetDlgItemTextW(dialog,792,wide(text).c_str());
    }

    void grid(HWND dialog) const {
        HWND list=GetDlgItem(dialog,791);
        ListView_SetExtendedListViewStyle(list,LVS_EX_FULLROWSELECT|LVS_EX_GRIDLINES|LVS_EX_DOUBLEBUFFER);
        const auto& rows=block.at("rows");
        const auto& align=block.at("align");
        SendMessageW(list,WM_SETREDRAW,FALSE,0);
        for(size_t col=0;col<align.size();++col){
            auto title=wide(rows[0][col].get_ref<const Text&>());
            LVCOLUMNW column{};
            column.mask=LVCF_TEXT|LVCF_WIDTH|LVCF_FMT;
            column.pszText=title.data();
            column.cx=MulDiv(145,GetDpiForWindow(dialog),96);
            column.fmt=align[col]=="right"?LVCFMT_RIGHT:align[col]=="center"?LVCFMT_CENTER:LVCFMT_LEFT;
            SendMessageW(list,LVM_INSERTCOLUMNW,col,(LPARAM)&column);
        }
        for(size_t row=1;row<rows.size();++row){
            for(size_t col=0;col<align.size();++col){
                auto text=wide(rows[row][col].get_ref<const Text&>());
                LVITEMW item{};
                item.mask=LVIF_TEXT;item.pszText=text.data();
                item.iItem=int(row-1);item.iSubItem=int(col);
                SendMessageW(list,col?LVM_SETITEMW:LVM_INSERTITEMW,0,(LPARAM)&item);
            }
        }
        if(rows.size()>1){
            ListView_SetItemState(list,0,LVIS_SELECTED|LVIS_FOCUSED,LVIS_SELECTED|LVIS_FOCUSED);
            details(dialog,0);
        }
        SendMessageW(list,WM_SETREDRAW,TRUE,0);
        InvalidateRect(list,nullptr,TRUE);
    }

    void code(HWND dialog) const {
        auto lang=wide(block.at("lang").get_ref<const Text&>());
        if(!lang.empty()) SetWindowTextW(dialog,(L"阅读代码 · "+lang).c_str());
        HWND edit=GetDlgItem(dialog,801);
        SendMessageW(edit,WM_SETREDRAW,FALSE,0);
        SendMessageW(edit,EM_EXLIMITTEXT,0,512*1024);
        SendMessageW(edit,EM_SETTARGETDEVICE,0,1);
        view.prepare(edit);
        auto add=[&](const Text& style,const Text& body){
            format(edit,style,view);
            auto value=wide(body);
            std::replace(value.begin(),value.end(),L'\n',L'\r');
            SendMessageW(edit,EM_REPLACESEL,FALSE,(LPARAM)value.c_str());
        };
        if(block.at("spans").empty()) add("code",block.at("text").get_ref<const Text&>());
        else for(const auto& run:block.at("spans")) add(run[0].get<Text>(),run[1].get_ref<const Text&>());
        SendMessageW(edit,EM_SETSEL,0,0);
        SendMessageW(edit,WM_SETREDRAW,TRUE,0);
        SendMessageW(edit,EM_SCROLLCARET,0,0);
        InvalidateRect(edit,nullptr,TRUE);
    }

    static INT_PTR CALLBACK procedure(HWND dialog,UINT message,WPARAM wp,LPARAM lp){
        if(message==WM_INITDIALOG){
            auto reader=reinterpret_cast<const Reader*>(lp);
            SetWindowLongPtrW(dialog,DWLP_USER,lp);
            if(reader->table) reader->grid(dialog);
            else reader->code(dialog);
            if(reader->smoke){
                if(!reader->table) SendDlgItemMessageW(dialog,802,BM_CLICK,0,0);
                bool ok=reader->table?ListView_GetItemCount(GetDlgItem(dialog,791))==1 &&
                        GetWindowTextLengthW(GetDlgItem(dialog,792))>0:
                        IsDlgButtonChecked(dialog,802)==BST_CHECKED && GetWindowTextLengthW(GetDlgItem(dialog,801))>0;
                PostMessageW(dialog,WM_COMMAND,ok?IDOK:IDCANCEL,0);
            }
            return TRUE;
        }
        auto reader=reinterpret_cast<const Reader*>(GetWindowLongPtrW(dialog,DWLP_USER));
        if(!reader) return FALSE;
        if(message==WM_NOTIFY && wp==791 && reinterpret_cast<NMHDR*>(lp)->code==LVN_ITEMCHANGED){
            auto change=reinterpret_cast<NMLISTVIEW*>(lp);
            if(change->uNewState&LVIS_SELECTED) reader->details(dialog,change->iItem);
        }
        if(message!=WM_COMMAND) return FALSE;
        switch(LOWORD(wp)){
        case IDOK:case IDCANCEL:EndDialog(dialog,LOWORD(wp));return TRUE;
        case 802:
            SendDlgItemMessageW(dialog,801,EM_SETTARGETDEVICE,0,IsDlgButtonChecked(dialog,802)==BST_CHECKED?0:1);
            return TRUE;
        case 793:{
            auto& data=reader->block.at(reader->table?"tsv":"text");
            bool copied=copy(dialog,wide(data.get_ref<const Text&>()));
            SetDlgItemTextW(dialog,793,copied?L"已复制":L"复制失败");
            return TRUE;
        }
        }
        return FALSE;
    }
    bool open(HWND owner) const {
        if(table){
            INITCOMMONCONTROLSEX init{sizeof(init),ICC_LISTVIEW_CLASSES};
            if(!InitCommonControlsEx(&init)) return false;
        }
        auto result=DialogBoxParamW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(table?790:800),owner,procedure,(LPARAM)this);
        return result==IDOK || (!smoke && result==IDCANCEL);
    }
};
}
