#define _WIN32_WINNT 0x0A00
#include <windows.h>
#include <commctrl.h>
#include <commdlg.h>
#include <shlobj.h>
#include <shellapi.h>
#include <wincrypt.h>
#include "engine.hpp"
#include "reading.hpp"
#include "picture.hpp"
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <future>
#include <iterator>
#include <chrono>
#include <mutex>
#include <memory>
#include <thread>
#include <vector>

namespace {
using namespace native;
using Wide = std::wstring;
namespace fs = std::filesystem;
enum Control {
    Accounts=100, FindAccount, Add, Edit, Preferences, UsageButton, FolderList, Organize, HistoryFilter, ClearHistoryFilter, HistorySummary, History, Prev, Next, NewChat, ChatSettings, DeleteChat, PinChat, Import, Export, Dav,
    SyncHistory, Header, Log, Draft, Send, WebOpen, CopyLink, SearchText, SearchButton, ChatTitle, RenameTitle, ActiveModel, ModelList,
    SwitchModel, Favorite, Earlier, Latest, FindMessage, CloseFind, Bookmarks, Outline, Follow, MoreTurn, TurnList, EditTurn, Regenerate, CopyTurn, CancelFork, Attach, ToolsButton, Dictate, ReadAloud, Versions, Explain, Polish, Plan, Status, NameLabel, Name, KeyLabel, Key, ProxyLabel, Proxy,
    ModelLabel, Model, Fetch, Save, Back, Remove, Hint, AuthLabel, Auth, ClearAuth, Logout, Route, End
};
constexpr UINT Finished=WM_APP+1;
struct HistoryScope {const char* key;const wchar_t* label;};
constexpr HistoryScope historyScopes[]={
    {"",L"全部对话"},{"draft",L"含草稿"},{"pinned",L"已置顶"},{"marked",L"含收藏消息"}
};
HWND win,controls[End]{};
HFONT font;
Json state={{"accounts",Json::array()},{"chats",Json::array()},{"turns",Json::array()},
            {"owner",""},{"chat",""},{"page",0},{"more",false}};
Text path,editing,operation,anchor,beforeEdit,manualAnswer;
Text historyFeedback;
Json catalog=Json::array(),modelNames=Json::object();
bool refreshing=false;
bool settings=false,busy=false,closing=false,smoke=false;
std::thread worker;
std::atomic_bool stop{false};
std::mutex gate;
media::Speech speech;
media::Batch attachments;
media::Picture picture;
bool smokePicture=false;
std::set<Text> enabledTools;
void stopSpeech();
const Json& current();
bool isWeb(){return current().value("web",false);}
bool isGPT(){return current().value("chatgpt",false);}
bool isLocal(){return current().value("local",false);}
Text pending, selectedVersionTurn;
// The worker only writes queuedLoginLink under gate. Clipboard operations run on the UI thread.
Text queuedLoginLink, loginLink;
bool copyLogin=false;
Json completed;
int dpi=96;
int px(int n){return MulDiv(n,dpi,96);}
using conversation::wide;
Wide previewText(const Text& text,size_t limit){
    auto end=std::min(text.size(),limit*4);
    while(end<text.size() && (static_cast<unsigned char>(text[end])&0xc0)==0x80) --end;
    auto result=wide(text.substr(0,end));
    if(result.size()>limit){
        result.resize(limit);
        if(!result.empty() && result.back()>=0xd800 && result.back()<=0xdbff) result.pop_back();
        result+=L"…";
    }
    return result;
}
Text utf8(const Wide& value){
    int n=WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,value.data(),int(value.size()),nullptr,0,nullptr,nullptr);
    Text out(n,0);
    if(n) WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,value.data(),int(value.size()),out.data(),n,nullptr,nullptr);
    return out;
}
Text from(const Json& obj,const char* key){return obj.value(key,"");}
Text value(int id){
    Wide buf(GetWindowTextLengthW(controls[id])+1,0);
    buf.resize(GetWindowTextW(controls[id],buf.data(),int(buf.size())));
    return utf8(buf);
}
void set(int id,const Text& s){SetWindowTextW(controls[id],wide(s).c_str());}
LRESULT msg(int id,UINT m,WPARAM a=0,LPARAM b=0){return SendMessageW(controls[id],m,a,b);}
constexpr int MaxLogChars=5000000;
conversation::Appearance appearance;
bool following=true;
void followStream(bool enabled){
    following=enabled;
    set(Follow,enabled?"暂停跟随":"继续跟随");
    if(enabled){
        msg(Log,EM_SETSEL,MaxLogChars,MaxLogChars);
        msg(Log,EM_SCROLLCARET);
    }
}
LRESULT CALLBACK logEvents(HWND h,UINT m,WPARAM wp,LPARAM lp,UINT_PTR,DWORD_PTR){
    if(busy && operation=="send" && following &&
       ((m==WM_MOUSEWHEEL && GET_WHEEL_DELTA_WPARAM(wp)>0) || m==WM_LBUTTONDOWN ||
        (m==WM_VSCROLL && LOWORD(wp)!=SB_ENDSCROLL) ||
        (m==WM_KEYDOWN && (wp==VK_PRIOR || wp==VK_UP || wp==VK_HOME))))
        followStream(false);
    return DefSubclassProc(h,m,wp,lp);
}
void append(const Text& s,const Text& style="plain"){
    Wide text;
    for(auto c:wide(s)){
        if(c==L'\n' && (text.empty() || text.back()!=L'\r')) text+=L'\r';
        text+=c;
    }
    const bool paused=busy && operation=="send" && !following;
    CHARRANGE selection{};
    POINT scroll{};
    if(paused){
        msg(Log,EM_EXGETSEL,0,(LPARAM)&selection);
        msg(Log,EM_GETSCROLLPOS,0,(LPARAM)&scroll);
        msg(Log,WM_SETREDRAW,FALSE);
    }
    msg(Log,EM_SETSEL,MaxLogChars,MaxLogChars);
    conversation::format(controls[Log],style,appearance);
    msg(Log,EM_REPLACESEL,FALSE,reinterpret_cast<LPARAM>(text.c_str()));
    if(paused){
        msg(Log,EM_EXSETSEL,0,(LPARAM)&selection);
        msg(Log,EM_SETSCROLLPOS,0,(LPARAM)&scroll);
        msg(Log,WM_SETREDRAW,TRUE);
        InvalidateRect(controls[Log],nullptr,FALSE);
    }else if(busy) msg(Log,EM_SCROLLCARET);
}
Text protect(bool seal,const Text& id,const Text& input){
    DATA_BLOB data{DWORD(input.size()),(BYTE*)input.data()},extra{DWORD(id.size()),(BYTE*)id.data()},out{};
    BOOL success=seal?CryptProtectData(&data,L"My Grok",&extra,nullptr,nullptr,CRYPTPROTECT_UI_FORBIDDEN,&out):
                      CryptUnprotectData(&data,nullptr,&extra,nullptr,nullptr,CRYPTPROTECT_UI_FORBIDDEN,&out);
    if(!success) throw Error{"Windows 无法保护或读取密钥，请重新填写"};
    Text result((char*)out.pbData,out.cbData);
    SecureZeroMemory(out.pbData,out.cbData);
    LocalFree(out.pbData);
    return result;
}
void create(int id,const wchar_t* cls,const wchar_t* label,DWORD flags=0,bool edge=false) {
    controls[id]=CreateWindowExW(edge?WS_EX_CLIENTEDGE:0,cls,label,
        WS_CHILD|WS_VISIBLE|flags,0,0,0,0,win,(HMENU)(INT_PTR)id,GetModuleHandleW(nullptr),nullptr);
    if(!controls[id]) throw Error{"控件创建失败"};
}
void button(int id,const wchar_t* label){create(id,L"BUTTON",label,WS_TABSTOP|BS_PUSHBUTTON);}
void setFont(){
    HFONT old=font;
    font=CreateFontW(-px(15),0,0,0,FW_NORMAL,FALSE,FALSE,FALSE,DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,
        CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,DEFAULT_PITCH,L"Microsoft YaHei UI");
    for(int i=Accounts;i<End;++i) msg(i,WM_SETFONT,(WPARAM)font,TRUE);
    if(old) DeleteObject(old);
}
void stopSpeech(){
    speech.stop();
    KillTimer(win,2);KillTimer(win,3);
    set(Dictate,"听写");set(ReadAloud,"朗读");
}
// Debounce on the window thread. At most one SQLite draft write is in flight.
// Navigation takes ownership of that write and waits off the UI thread.
bool draftDirty=false,restoring=false;
std::future<bool> draftWrite;

Json captureDraft(){
    if(!draftDirty || from(state,"owner").empty()) return nullptr;
    return {{"op","draft"},{"owner",state.at("owner")},{"chat",state.at("chat")},
            {"text",value(Draft)},{"fork",anchor},{"previous",beforeEdit},{"reply",manualAnswer}};
}
bool persistDraft(const Json& task){
    try {
        return run(path,task.dump(),{},{},stop).value("saved",false);
    }catch(...){return false;}
}
void showStarters(){
    bool available=!busy && current().value("ready",false) && attachments.empty() &&
                   GetWindowTextLengthW(controls[Draft])==0;
    for(int id:{Explain,Polish,Plan}) EnableWindow(controls[id],available);
}
void webButton(){
    bool linked=!from(state,"webLink").empty();
    bool copy=GetWindowTextLengthW(controls[Draft])!=0;
    set(WebOpen,linked?(copy?"复制并继续官网对话":"继续官网对话"):(copy?"复制提问并打开官网":"打开 Grok 官网"));
}
void draftChanged(){
    if(restoring || busy || from(state,"owner").empty()) return;
    draftDirty=true;
    if(isWeb()) webButton();
    SetTimer(win,4,500,nullptr);
    showStarters();
}
void saveWhenIdle(){
    KillTimer(win,4);
    if(busy) return;
    if(draftWrite.valid()){
        if(draftWrite.wait_for(std::chrono::seconds(0))!=std::future_status::ready){
            SetTimer(win,4,100,nullptr);
            return;
        }
        if(!draftWrite.get() && !draftDirty){
            draftDirty=true;
            set(Status,"草稿保存失败，输入已保留。请检查存储空间。");
            return;
        }
    }
    if(draftDirty){
        auto task=captureDraft();
        if(task.is_null()) return;
        try {
            draftWrite=std::async(std::launch::async,persistDraft,std::move(task));
            draftDirty=false;
            SetTimer(win,4,150,nullptr);
        }catch(...){set(Status,"草稿保存失败，输入已保留。");}
    }
}
void restoreDraft(const Json& saved){
    restoring=true;
    anchor=from(saved,"fork");
    beforeEdit=from(saved,"previous");
    manualAnswer=from(saved,"reply");
    set(Draft,from(saved,"text"));
    msg(Draft,EM_SETSEL,-1,-1);
    set(Send,anchor.empty()?"发送":"发分支");
    restoring=false;
    draftDirty=false;
}
void mediaLabels(){
    showStarters();
    set(Attach,attachments.empty()?"＋ 附件":"附件 ("+std::to_string(attachments.size())+")");
    set(ToolsButton,enabledTools.empty()?"联网与工具":"工具已选 "+std::to_string(enabledTools.size()));
}
void updateConnectionButtons(){
    EnableWindow(controls[Fetch],operation=="probe" && busy ? TRUE :
        !busy && (GetWindowTextLengthW(controls[Key]) || (!editing.empty() && current().value("ready",false))));
    EnableWindow(controls[Auth],!busy && GetWindowTextLengthW(controls[Proxy]));
    EnableWindow(controls[ClearAuth],!busy && !editing.empty() && current().value("ready",false) &&
        !value(Proxy).empty() && value(Proxy)==from(current(),"proxy"));
}
void layout(){
    RECT r{};GetClientRect(win,&r);
    int w=MulDiv(r.right,96,dpi),h=MulDiv(r.bottom,96,dpi);
    auto place=[](int id,int x,int y,int width,int height){
        MoveWindow(controls[id],px(x),px(y),px(width),px(height),TRUE);
    };
    for(int i=Accounts;i<End;++i) {
        bool show=i==Status || (settings?i>=NameLabel:i<Status);
        ShowWindow(controls[i],show?SW_SHOW:SW_HIDE);
        bool canStop=(i==Send && operation=="send") || (i==Fetch && operation=="probe") || (i==ModelList && operation=="models");
        EnableWindow(controls[i],!busy || canStop || i==Log || i==Status);
    }
    place(Status,16,h-32,w-32,26);
    if(settings){
        int x=std::max(24,(w-620)/2), width=std::min(w-48,620);
        for(int i=0;i<4;++i){
            place(NameLabel+2*i,x,24+76*i,width,24);
            place(Name+2*i,x,51+76*i,width-(i==3?156:0),i==3?280:32);
        }
        place(Route,x,203,109,160);
        place(Proxy,x+117,203,width-117,32);
        place(Fetch,x+width-148,278,148,34);
        place(AuthLabel,x,320,width,24);
        place(Auth,x,346,width-156,32);place(ClearAuth,x+width-148,346,148,32);
        place(Hint,x,391,width,68);
        place(Save,x,465,128,38);place(Back,x+138,465,100,38);
        place(Logout,x+width-266,465,128,38);place(Remove,x+width-128,465,128,38);
        EnableWindow(controls[Logout],!editing.empty() && !busy && current().value("ready",false));
        EnableWindow(controls[Remove],!editing.empty() && !busy);
        updateConnectionButtons();
    } else {
        int side=248,x=side+26;
        place(Accounts,14,16,173,320);place(UsageButton,193,14,69,32);
        place(Add,14,55,54,34);place(Edit,74,55,54,34);place(FindAccount,134,55,61,34);place(Preferences,201,55,61,34);
        msg(Accounts,CB_SETDROPPEDWIDTH,px(425));
        EnableWindow(controls[FindAccount],!busy);
        EnableWindow(controls[Preferences],!busy && state.contains("preferences") && !from(state,"owner").empty());
        place(NewChat,14,101,120,36);place(ChatSettings,142,101,120,36);
        place(SearchText,14,147,182,30);place(SearchButton,202,146,60,32);
        place(FolderList,14,185,164,310);place(Organize,184,184,78,32);
        place(HistoryFilter,14,223,149,160);place(ClearHistoryFilter,169,222,93,32);
        place(HistorySummary,14,260,side,22);
        place(History,14,284,side,h-458);
        place(Prev,14,h-166,71,32);place(Next,91,h-166,71,32);place(Bookmarks,168,h-166,94,32);
        EnableWindow(controls[Bookmarks],!busy && !from(state,"owner").empty());
        place(PinChat,14,h-128,120,32);place(DeleteChat,142,h-128,120,32);
        place(Import,14,h-82,68,34);place(Export,88,h-82,68,34);place(Dav,162,h-82,100,34);
        set(Dav,busy && operation=="dav"?"取消同步":"WebDAV…");
        EnableWindow(controls[Dav],!busy || operation=="dav");
        int right=w-x-16;
        place(ChatTitle,x,15,right-303,30);place(RenameTitle,w-313,14,78,32);
        place(Outline,w-229,14,59,32);place(FindMessage,w-164,14,64,32);place(Header,w-93,19,77,24);
        EnableWindow(controls[Outline],!busy && !state.at("turns").empty());
        EnableWindow(controls[FindMessage],!busy && !state.at("turns").empty());
        place(ActiveModel,x,56,right-245,300);place(SwitchModel,w-254,54,68,32);
        place(Favorite,w-180,54,82,32);place(ModelList,w-92,54,76,32);
        const bool streaming=busy && operation=="send";
        ShowWindow(controls[Follow],streaming?SW_SHOW:SW_HIDE);
        EnableWindow(controls[Follow],streaming);
        place(Follow,x,94,116,30);
        const bool finding=state.contains("match") && !streaming;
        const bool paging=!streaming && (finding || state.value("older",false) || !from(state,"before").empty());
        ShowWindow(controls[Earlier],paging?SW_SHOW:SW_HIDE);
        ShowWindow(controls[Latest],paging?SW_SHOW:SW_HIDE);
        place(Earlier,x,94,148,30);place(Latest,x+156,94,125,30);
        set(Earlier,finding?"更早结果 (F3)":"查看更早消息");
        set(Latest,finding?"较新结果":"回到最新");
        ShowWindow(controls[CloseFind],finding?SW_SHOW:SW_HIDE);
        place(CloseFind,x+289,94,110,30);
        EnableWindow(controls[Earlier],!busy && (finding?state.at("match").value("older",false):state.value("older",false)));
        EnableWindow(controls[Latest],!busy && (finding?state.at("match").value("newer",false):!from(state,"before").empty()));
        place(Log,x,(paging || streaming)?132:96,right,h-((paging || streaming)?371:335));
        place(Attach,x,h-231,80,32);place(ToolsButton,x+86,h-231,99,32);
        place(Dictate,x+191,h-231,61,32);place(ReadAloud,x+258,h-231,62,32);
        place(Versions,x+326,h-231,96,32);
        auto selected=msg(TurnList,CB_GETCURSEL);
        EnableWindow(controls[Versions],!busy && anchor.empty() && selected>=0 && size_t(selected)<state.at("turns").size()
                     && state["turns"][size_t(selected)].contains("versions"));
        place(TurnList,x,h-189,right-315,250);
        place(EditTurn,w-324,h-191,67,34);place(Regenerate,w-251,h-191,89,34);
        place(CopyTurn,w-156,h-191,60,34);place(CancelFork,w-90,h-191,74,34);
        const bool starters=from(state,"chat").empty() && current().value("ready",false) &&
                            state.contains("starters") && state.at("starters").size()==3;
        for(int id:{TurnList,EditTurn,Regenerate,CopyTurn,CancelFork})
            ShowWindow(controls[id],starters?SW_HIDE:SW_SHOW);
        place(MoreTurn,w-90,h-191,74,34);
        ShowWindow(controls[MoreTurn],!starters && anchor.empty()?SW_SHOW:SW_HIDE);
        ShowWindow(controls[CancelFork],!starters && !anchor.empty()?SW_SHOW:SW_HIDE);
        EnableWindow(controls[MoreTurn],!busy && selected>=0);
        int width=(right-12)/3;
        for(int id:{Explain,Polish,Plan}){
            ShowWindow(controls[id],starters?SW_SHOW:SW_HIDE);
            if(starters){
                auto title=wide(from(state.at("starters")[id-Explain],"title"));
                Wide escaped;
                for(auto c:title){if(c==L'&') escaped+=L'&';escaped+=c;}
                SetWindowTextW(controls[id],escaped.c_str());
                place(id,x+(id-Explain)*(width+6),h-191,width,34);
            }
        }
        showStarters();
        place(Draft,x,h-138,w-x-120,90);place(Send,w-108,h-138,92,90);
        bool any=!from(state,"owner").empty();
        for(int id:{TurnList,EditTurn,Regenerate,CopyTurn,ReadAloud})
            EnableWindow(controls[id],!busy && !state.at("turns").empty());
        for(int id:{PinChat,ChatTitle,RenameTitle})
            EnableWindow(controls[id],!busy && !from(state,"chat").empty());
        EnableWindow(controls[CancelFork],!busy && !anchor.empty());
        EnableWindow(controls[ModelList],any && (!busy || operation=="models"));
        for(int id:{Edit,UsageButton,FolderList,HistoryFilter,ClearHistoryFilter,Organize,NewChat,ChatSettings,Export,Draft,SearchText,SearchButton,ActiveModel,SwitchModel,Favorite,Attach,ToolsButton,Dictate}) EnableWindow(controls[id],!busy && any);
        EnableWindow(controls[Send],any && (!busy || operation=="send"));
        EnableWindow(controls[DeleteChat],!busy && !from(state,"chat").empty());
        const bool searching=busy && operation=="globalSearch";
        set(SearchButton,searching?"停止":"搜索");
        if(searching) EnableWindow(controls[SearchButton],TRUE);
        EnableWindow(controls[Prev],!busy && state.at("page").get<int>()>0);
        EnableWindow(controls[Next],!busy && state.at("more").get<bool>());
        bool web=isWeb();
        const bool signingIn=busy && operation=="loginGPT";
        ShowWindow(controls[WebOpen],!signingIn && (web || !any)?SW_SHOW:SW_HIDE);
        ShowWindow(controls[CopyLink],signingIn || web?SW_SHOW:SW_HIDE);
        if(signingIn || web){
            set(CopyLink,signingIn?"复制授权链接":"复制官网链接");
            place(CopyLink,signingIn?x:w-148,54,signingIn?right:132,34);
            EnableWindow(controls[CopyLink],signingIn?!loginLink.empty() && !stop:!busy);
        }
        if(signingIn || web || !any){
            place(WebOpen,x,54,web?right-140:right,34);
            for(int id:{ActiveModel,SwitchModel,Favorite,ModelList}) ShowWindow(controls[id],SW_HIDE);
        }
        if(web){
            set(Send,manualAnswer.empty()?"记回复":"续写回复");
            webButton();
            set(ChatSettings,"官网链接…");
            EnableWindow(controls[ChatSettings],!busy && !from(state,"chat").empty());
            for(int id:{Attach,ToolsButton,Versions,EditTurn,Regenerate,UsageButton})
                ShowWindow(controls[id],SW_HIDE);
            place(Accounts,14,16,248,320);
            place(NewChat,14,101,120,36);
            place(Dictate,x,h-231,83,32);place(ReadAloud,x+89,h-231,83,32);
            place(TurnList,x,h-189,right-146,250);
        }
        ShowWindow(controls[SyncHistory],isGPT()?SW_SHOW:SW_HIDE);
        if(isGPT()){
            place(SyncHistory,x+284,h-231,138,32);
            bool syncing=busy && operation=="syncHistory";
            set(SyncHistory,syncing?"取消同步":"同步官网历史…");
            EnableWindow(controls[SyncHistory],!busy || syncing);
            for(int id:{Attach,ToolsButton}) ShowWindow(controls[id],SW_HIDE);
            place(Dictate,x,h-231,83,32);place(ReadAloud,x+89,h-231,83,32);
            place(Versions,x+178,h-231,100,32);
        }
        if(busy && operation=="loginGPT"){
            set(Send,"取消登录");EnableWindow(controls[Send],TRUE);
        }
        if(isLocal()){
            for(int id:{Attach,ToolsButton,UsageButton}) ShowWindow(controls[id],SW_HIDE);
            place(Accounts,14,16,248,320);
            place(Dictate,x,h-231,83,32);place(ReadAloud,x+89,h-231,83,32);
            place(Versions,x+178,h-231,100,32);
        }
    }
}
const Json& current(){
    for(auto& p:state.at("accounts")) if(p.at("id")==state.at("owner")) return p;
    static const Json none=Json::object();
    return none;
}
bool starred(const Text& model) {
    return state.contains("favorites") && std::find(state["favorites"].begin(),state["favorites"].end(),model)!=state["favorites"].end();
}
Text modelLabel(const Text& id){
    return modelNames.contains(id)?from(modelNames,id.c_str())+" · "+id:id;
}
Text modelSlug(const Text& label){
    for(const auto& id:catalog) if(modelLabel(id.get<Text>())==label) return id.get<Text>();
    return label;
}
void populateModels(const Text& model,bool filtering=false){
    if(refreshing) return;
    refreshing=true;
    msg(ActiveModel,CB_RESETCONTENT);
    auto lower=[](Text s){
        for(char& c:s) if(c>='A' && c<='Z') c=char(c+32);
        return s;
    };
    auto add=[&](const Text& id){
        if(filtering && lower(modelLabel(id)).find(lower(model))==Text::npos) return;
        auto text=wide(modelLabel(id));
        if(msg(ActiveModel,CB_FINDSTRINGEXACT,-1,(LPARAM)text.c_str())==CB_ERR)
            msg(ActiveModel,CB_ADDSTRING,0,(LPARAM)text.c_str());
    };
    if(!isGPT()){
        if(state.contains("favorites")) for(auto& id:state["favorites"]) add(id.get<Text>());
        add(from(current(),"model"));
        if(!filtering) add(model);
    }
    for(auto& id:catalog) add(id.get<Text>());
    set(ActiveModel,filtering?model:modelLabel(model));
    set(Favorite,starred(model)?"取消收藏":"收藏");
    refreshing=false;
}
bool accountReady(const Json& p){
    return p.value("local",false) || p.value("web",false) || p.value("ready",false);
}
Text importSetupHint(const Json& result){
    const int remaining=result.value("setupCount",-1);
    if(remaining<0) return {};
    if(remaining==0) return "本次导入没有待设置的账号";
    return "本次有 "+std::to_string(remaining)+" 个账号待设置。按 Ctrl + K，选择「待设置」查看全部待办。";
}
Wide accountLabel(const Json& p){
    if(p.value("web",false)) return wide(from(p,"name")+" · 官网 · 手动记录"+
                (p.value("hasDraft",false)?" · 新对话有草稿":""));
    return wide(from(p,"name")+" · "+from(p,"route")+" · "+from(p,"model")+
                (accountReady(p)?"":p.value("chatgpt",false)?(p.value("signedIn",false)?" · 待授权":" · 待登录"):" · 待填密钥")+(p.value("hasDraft",false)?" · 新对话有草稿":""));
}
Wide historyLabel(const Json& chat){
    Text flags;
    if(chat.value("pinned",false)) flags+="[置顶] ";
    if(chat.value("hasDraft",false)) flags+="[草稿] ";
    if(chat.value("marked",false)) flags+="[收藏] ";
    return wide(flags+from(chat,"title")+" · "+std::to_string(chat.value("turnCount",0))+" 轮");
}
void fillHistory(HWND list,bool multi){
    SendMessageW(list,WM_SETREDRAW,FALSE,0);
    SendMessageW(list,LB_RESETCONTENT,0,0);
    auto dc=GetDC(list);
    auto prior=dc?SelectObject(dc,(HFONT)SendMessageW(list,WM_GETFONT,0,0)):nullptr;
    LONG width=0;
    const auto& chats=state.at("chats");
    for(size_t i=0;i<chats.size();++i){
        auto title=historyLabel(chats[i]);
        auto row=SendMessageW(list,LB_ADDSTRING,0,(LPARAM)title.c_str());
        if(row!=LRESULT(i)){
            SendMessageW(list,LB_RESETCONTENT,0,0);
            break;
        }
        if(!multi && chats[i].at("id")==state.at("chat")) SendMessageW(list,LB_SETCURSEL,row,0);
        SIZE extent{};
        if(dc && GetTextExtentPoint32W(dc,title.c_str(),int(title.size()),&extent))
            width=std::max(width,extent.cx);
    }
    if(dc){
        if(prior) SelectObject(dc,prior);
        ReleaseDC(list,dc);
    }
    SendMessageW(list,LB_SETHORIZONTALEXTENT,width+px(12),0);
    SendMessageW(list,WM_SETREDRAW,TRUE,0);
    InvalidateRect(list,nullptr,TRUE);
}
void renderHistory(){
    const auto filter=from(state,"historyFilter");
    for(size_t i=0;i<std::size(historyScopes);++i)
        if(filter==historyScopes[i].key) msg(HistoryFilter,CB_SETCURSEL,i);
    const auto count=state.at("chats").size();
    Text summary="第 "+std::to_string(state.value("page",0)+1)+" 页 · ";
    if(count) summary+=std::to_string(count)+" 条"+(state.value("more",false)?" · 还有更多":"");
    else if(!filter.empty() || !from(state,"search").empty() || !from(state,"folder").empty())
        summary+="没有匹配，试试重置";
    else summary+="暂无对话";
    set(HistorySummary,summary);
    fillHistory(controls[History],false);
}
void render(){
    msg(Accounts,CB_RESETCONTENT);
    for(auto& p:state.at("accounts")){
        auto name=accountLabel(p);
        auto idx=msg(Accounts,CB_ADDSTRING,0,(LPARAM)name.c_str());
        if(p.at("id")==state.at("owner")) msg(Accounts,CB_SETCURSEL,idx);
    }
    msg(FolderList,CB_RESETCONTENT);
    msg(FolderList,CB_ADDSTRING,0,(LPARAM)L"全部");
    msg(FolderList,CB_ADDSTRING,0,(LPARAM)L"未分类");
    msg(FolderList,CB_SETCURSEL,from(state,"folder")=="-"?1:0);
    if(state.contains("folders")) for(auto& folder:state.at("folders")){
        auto label=wide(from(folder,"name")+" ("+folder.at("count").dump()+")");
        auto idx=msg(FolderList,CB_ADDSTRING,0,(LPARAM)label.c_str());
        if(folder.at("id")==state.at("folder")) msg(FolderList,CB_SETCURSEL,idx);
    }
    renderHistory();
    set(Log,"");
    if(state.contains("preferences")) appearance=conversation::Appearance::read(state.at("preferences"));
    appearance.prepare(controls[Log]);
    auto& p=current();
    Text model=from(state,"model");
    if(model.empty()) model=from(p,"model");
    set(Header,p.empty()?"My Grok":isGPT()?(p.value("ready",false)?"GPT 套餐":"待授权"):from(p,"route"));
    if(p.empty()) set(WebOpen,"官网模式 · 无需 API Key");
    set(ChatSettings,state.contains("context") && state.at("context").value("review",false)?"提示词待确认":
                     (from(state,"chat").empty()?"默认设置":"上下文设置"));
    set(PinChat,state.value("pinned",false)?"取消置顶":"置顶对话");
    Text destination="新对话";
    if(from(state,"folder").size()==32) destination+=" · "+value(FolderList);
    set(ChatTitle,from(state,"chat").empty()?destination:from(state,"title"));
    set(SearchText,from(state,"search"));
    populateModels(model);
    msg(TurnList,CB_RESETCONTENT);
    msg(Log,WM_SETREDRAW,FALSE);
    if(p.empty()) append("欢迎使用 My Grok\n\n点击上方的官网模式，在浏览器登录并手动记录问答。也可点「添加」登录 ChatGPT、绑定单独计费的 Grok API Key，或导入已有备份。");
    else if(isWeb() && state.at("turns").empty()) append("在下方写好提问，点击上方「复制提问并打开官网」。在 Grok 中粘贴并发送，再回来点「记回复」。\n\n也可直接录入已有问答。内容明文保存在本机，官网账号和网络由浏览器管理。");
    else if(state.at("turns").empty() && !from(state,"chat").empty()) append("此对话暂无消息，可以继续提问。");
    else if(isGPT() && state.at("turns").empty()) append(p.value("ready",false)?"使用 ChatGPT 套餐 · 仅文字。刷新可用模型后选择并点击切换。":"点击编辑，用系统浏览器登录 ChatGPT 并授权使用套餐。");
    else if(state.at("turns").empty()) append(p.value("ready",false)?"新对话将绑定当前账号和模型。":"请编辑账号，核对代理并填写 API Key。");
    int index=0,focusRow=-1;
    CHARRANGE focus{};
    for(auto& t:state.at("turns")){
        bool matched=state.contains("match") && state.at("match").at("id")==t.at("id");
        bool targeted=state.contains("target") && state.at("target").at("id")==t.at("id");
        if(matched || targeted || from(t,"id")==selectedVersionTurn){
            focusRow=index;
            msg(Log,EM_EXGETSEL,0,(LPARAM)&focus);
            if(matched){
                const auto& match=state.at("match");
                const auto& preview=match.at("preview");
                append(Text(match.at("side")=="q"?"查找结果 · 提问 · ":"查找结果 · 回复 · ")+
                       from(preview,"prefix"),"label");
                append(from(preview,"hit"),"bold");
                append(from(preview,"suffix")+"\r\n","label");
            }
        }
        auto title=std::to_wstring(++index)+L" · "+previewText(t.at("q").get_ref<const Text&>(),64);
        msg(TurnList,CB_ADDSTRING,0,(LPARAM)title.c_str());
        auto heading=[&](const char* side,Text label){
            if(targeted && state.at("target").at("side")==side){
                msg(Log,EM_EXGETSEL,0,(LPARAM)&focus);
                label+=" · 已定位";
            }
            if(from(t,"marks").find(side)!=Text::npos) label+=" · ★ 已收藏";
            if(t.contains("versions") && t["versions"].contains(side)){
                const auto& v=t["versions"][side];
                if(v["count"]>1) label+=" · 第 "+std::to_string(v["selected"].get<int>()+1)+" / "+v["count"].dump()+" 版";
                if(v.contains("files")) for(auto& file:v["files"])
                    label+="\r\n"+Text(file.at("available").get<bool>()?"可另存 · ":"仅名称 · ")+from(file,"name");
            }
            append(label+"\r\n","label");
        };
        heading("q","我");append(from(t,"q")+"\r\n\r\n");heading("a",isWeb()?"回复 · 手动记录":isLocal()?"本机模型":isGPT()?"ChatGPT":"Grok");
        if(t.contains("spans")){
            int number=0;
            for(const auto& run:t.at("spans")){
                if(run[0]=="table"){
                    auto& rows=run[1].at("rows");
                    append("表格 "+std::to_string(++number)+" · 在「更多」中查看或复制\n","label");
                    for(size_t row=0;row<rows.size();++row){
                        Text line;
                        for(size_t col=0;col<rows[row].size();++col){
                            if(col) line+="  │  ";
                            line+=rows[row][col].get_ref<const Text&>();
                        }
                        append(line+"\n",row==0?"bold":"plain");
                    }
                }else if(run[0]=="block"){
                    auto index=run[1].get<size_t>();
                    auto& block=t.at("blocks")[index];
                    auto lang=from(block,"lang");
                    append("代码 "+std::to_string(index+1)+(lang.empty()?"":" · "+lang)+"\n","label");
                    if(block.at("spans").empty()) append(from(block,"text"),"code");
                    else for(const auto& part:block.at("spans")) append(part[1].get<Text>(),part[0].get<Text>());
                }else append(run[1].get<Text>(),run[0].get<Text>());
            }
        }else append(from(t,"a"));
        if(t.contains("info")){
            const auto& info=t["info"];
            if(info.contains("files")) for(auto& file:info["files"]) append("\r\n附件 · "+file.get<Text>(),"label");
            if(info.contains("tools")) for(auto& tool:info["tools"])
                append(tool=="web_search"?"\r\n已启用 · 网页搜索":tool=="x_search"?"\r\n已启用 · X 搜索":"\r\n已启用 · 代码解释器","label");
            if(info.contains("usage")){
                auto& usage=info["usage"];
                auto number=[&](const char* key){return usage.contains(key)?usage[key].dump():"–";};
                append("\r\n输入 "+number("input_tokens")+" · 输出 "+number("output_tokens")+" · 工具调用 "+number("num_server_side_tools_used"),"label");
            }
            if(info.contains("sources")) for(auto& source:info["sources"])
                append("\r\n来源 · "+from(source,"title")+"  "+from(source,"url"),"quote");
        }
        append("\r\n\r\n");
    }
    if(index) msg(TurnList,CB_SETCURSEL,focusRow<0?index-1:focusRow);
    if(focusRow>=0) msg(Log,EM_EXSETSEL,0,(LPARAM)&focus);
    selectedVersionTurn.clear();
    msg(Log,WM_SETREDRAW,TRUE);msg(Log,EM_SCROLLCARET);
    InvalidateRect(controls[Log],nullptr,TRUE);
    layout();
}
void clearPreviewModels(){
    if(msg(Model,CB_GETCOUNT)>0){
        auto previous=value(Model);
        msg(Model,CB_RESETCONTENT);
        set(Model,previous);
    }
}
void syncRoute(){
    auto proxy=value(Proxy);
    int route=proxy.empty()?0:proxy.rfind("http://",0)==0?1:proxy.rfind("socks5h://",0)==0?2:-1;
    msg(Route,CB_SETCURSEL,route);
}
void editor(bool existing){
    stopSpeech();settings=true;
    Json p=existing?current():Json::object();
    editing=from(p,"id");
    set(Name,from(p,"name"));set(Key,"");set(Auth,"");msg(ClearAuth,BM_SETCHECK,BST_UNCHECKED);set(Proxy,from(p,"proxy"));
    msg(Model,CB_RESETCONTENT);set(Model,p.value("model","grok-4.7"));
    set(KeyLabel,p.value("ready",false)?"API Key（留空保留已保存的密钥）":"API Key");
    syncRoute();
    set(Status,"测试使用表单中的设置，仅请求模型列表，不发送消息或保存更改。");
    layout();SetFocus(controls[Name]);
}
fs::path choose(bool save,bool markdown=false,bool sync=false,HWND owner=win){
    wchar_t buf[32768]=L"my-grok.json";
    if(markdown) lstrcpyW(buf,L"my-grok.md");
    if(sync) buf[0]=0;
    OPENFILENAMEW dialog{sizeof(dialog)};
    dialog.hwndOwner=owner;dialog.lpstrFilter=markdown?L"Markdown 文件\0*.md\0\0":save?L"JSON 文件\0*.json\0\0":L"备份文件\0*.json;*.zip\0\0";dialog.lpstrFile=buf;
    if(save && owner!=win) lstrcpyW(buf,markdown?L"my-grok-selected.md":L"my-grok-selected.json");
    if(sync){
        dialog.lpstrFilter=L"ChatGPT 导出文件\0*.zip;*.json\0\0";
        dialog.lpstrTitle=L"选择 ChatGPT 导出 ZIP 或 conversations JSON";
    }
    dialog.nMaxFile=32768;dialog.lpstrDefExt=markdown?L"md":L"json";
    dialog.Flags=OFN_NOCHANGEDIR|OFN_PATHMUSTEXIST|(save?OFN_OVERWRITEPROMPT:OFN_FILEMUSTEXIST);
    return (save?GetSaveFileNameW(&dialog):GetOpenFileNameW(&dialog))?fs::path(buf):fs::path{};
}
fs::path chooseAttachment(const Text& name){
    wchar_t buf[32768]{};
    auto suggested=wide("恢复-"+name);
    lstrcpynW(buf,suggested.c_str(),32768);
    OPENFILENAMEW dialog{sizeof(dialog)};
    dialog.hwndOwner=win;dialog.lpstrFile=buf;dialog.nMaxFile=32768;
    dialog.lpstrTitle=L"另存附件 · 请确认来源可信后再打开";
    dialog.Flags=OFN_NOCHANGEDIR|OFN_PATHMUSTEXIST|OFN_OVERWRITEPROMPT;
    return GetSaveFileNameW(&dialog)?fs::path(buf):fs::path{};
}
template<class Buffer>
void writeBackup(const fs::path& file,const Buffer& contents){
    auto temp=file.wstring()+L".tmp";
    HANDLE f=CreateFileW(temp.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(f==INVALID_HANDLE_VALUE) throw Error{"无法创建备份临时文件"};
    DWORD count=0;
    bool ok=WriteFile(f,contents.data(),DWORD(contents.size()),&count,nullptr) && count==contents.size() && FlushFileBuffers(f);
    CloseHandle(f);
    if(!ok || !MoveFileExW(temp.c_str(),file.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)){
        DeleteFileW(temp.c_str());throw Error{"无法保存文件，原文件已保留"};
    }
}
#include "import_review.hpp"

void begin(Json cmd,fs::path file={},std::vector<fs::path> paths={},std::unique_ptr<BackupSource> source={}){
    if(busy) return;
    stopSpeech();
    KillTimer(win,4);
    auto draft=captureDraft();
    draftDirty=false;
    operation=from(cmd,"op");busy=true;stop=false;pending.clear();
    historyFeedback.clear();
    if(cmd.contains("ids")){
        auto total=std::to_string(cmd.at("ids").size())+" 条对话";
        if(operation=="organize" && from(cmd,"action")=="pin")
            historyFeedback=total+(cmd.value("enabled",false)?"已置顶":"已取消置顶");
        if(operation=="export") historyFeedback="已将 "+total+" 保存为一个 JSON 备份，不含草稿和密钥";
        if(operation=="transcript") historyFeedback="已将 "+total+" 保存为一个 Markdown 明文文件，不含草稿";
    }
    if(operation=="loginGPT"){
        copyLogin=cmd.value("copyLogin",false);
        cmd.erase("copyLogin");
    }
    if(operation=="version") selectedVersionTurn=from(cmd,"turn");
    if(operation=="send"){
        set(Send,"停止");
        if(state.at("turns").empty()){set(Log,"");appearance.prepare(controls[Log]);}
        following=true;
        append("我\r\n"+from(cmd,"text")+(isGPT()?"\r\n\r\nChatGPT\r\n":isLocal()?"\r\n\r\n本机模型\r\n":"\r\n\r\nGrok\r\n"));
        followStream(state.value("follow",true));
    }
    if(operation=="models") set(ModelList,"停止");
    if(operation=="probe"){clearPreviewModels();set(Fetch,"停止测试");}
    set(Status,operation=="reviewImport"?"正在预览文件，尚未导入…":operation=="import"?"正在核对文件并导入所选账号…":
        operation=="syncHistory"?"正在读取 ChatGPT 历史…":operation=="loginGPT"?"正在准备 ChatGPT 授权…":"正在处理…");layout();
    SetTimer(win,1,65,nullptr);
    worker=std::thread([cmd=std::move(cmd),file,draft=std::move(draft),prior=std::move(draftWrite),
                        paths=std::move(paths),source=std::move(source)]() mutable {
        try{
            bool saved=!prior.valid() || prior.get();
            if(!draft.is_null()) saved=persistDraft(draft);
            if(!saved){
                completed={{"draftFailed",true},{"error","草稿保存失败，输入已保留。请检查存储空间。"}};
                PostMessageW(win,Finished,0,0);
                return;
            }
            // The UI cannot change the batch while busy. Publish the new selection only after join.
            if(operation=="pick"){
                attachments.append(paths);
                completed=Json::object();
                PostMessageW(win,Finished,0,0);
                return;
            }
            if(operation=="preview"){
                completed=Json::object();
                if(cmd.contains("picked")){
                    int i=cmd.at("picked").get<int>();
                    picture=media::decodePicture(attachments.names.at(i),attachments.bytes.at(i),i);
                }else{
                    cmd["op"]="attachment";
                    auto original=run(path,cmd.dump(),protect,{},stop);
                    if(original.contains("error")) completed=std::move(original);
                    else{
                        const auto& data=original.at("bytes").get_binary();
                        picture=media::decodePicture(wide(from(cmd,"name")),
                            {reinterpret_cast<const char*>(data.data()),data.size()},-1);
                    }
                }
                PostMessageW(win,Finished,0,0);
                return;
            }
            if(operation=="flush"){
                completed=Json::object();
                PostMessageW(win,Finished,0,0);
                return;
            }
            if(operation=="syncHistory"){
                std::unique_ptr<FILE,decltype(&std::fclose)> input(_wfopen(file.c_str(),L"rb"),std::fclose);
                completed=syncChatGPT(path,from(cmd,"owner"),from(cmd,"chat"),input.get(),stop);
                PostMessageW(win,Finished,0,0);
                return;
            }
            if(operation=="previewAccounts" && !file.empty()){
                std::ifstream input(file,std::ios::binary);
                Text bytes(512*1024+1,'\0');
                input.read(bytes.data(),std::streamsize(bytes.size()));
                if(!input.eof() || input.bad()) throw Error{"无法读取清单，请选择不超过 512 KiB 的 UTF-8 文件"};
                bytes.resize(size_t(input.gcount()));
                if(!MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,bytes.data(),int(bytes.size()),nullptr,0))
                    throw Error{"请使用非空 UTF-8 账号清单"};
                cmd["text"]=std::move(bytes);
            }
            if(operation=="reviewImport" || operation=="import"){
                if(!source) throw Error{"请重新选择文件并预览"};
                completed=source->read(operation=="import");
                if(operation=="reviewImport" && !completed.contains("error")) reviewedSource=std::move(source);
                PostMessageW(win,Finished,0,0);
                return;
            }
            Text raw=cmd.dump();
            static const std::vector<Text> empty;
            Transport transport=https;
            if(smoke) transport=[](const Request& req,const Sink& sink,const std::atomic_bool&){
                if(!req.models || req.proxy!="http://127.0.0.1:8888" || req.proxyAuth!="test-user:proxy-fixture")
                    throw Error{"测试参数不匹配"};
                sink(R"({"data":[{"id":"fixture"}]})");
            };
            completed=run(path,raw,protect,[](const Text& s){std::lock_guard<std::mutex> lock(gate);pending+=s;},stop,transport,operation=="send"?attachments.bytes:empty,[](const Text& url){
                if(!copyLogin && (smoke || reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr,L"open",wide(url).c_str(),nullptr,nullptr,SW_SHOWNORMAL))<=32))
                    throw Error{"无法打开默认浏览器，请重新登录并选择「复制授权链接」"};
                std::lock_guard<std::mutex> lock(gate);
                queuedLoginLink=url;
            });
            // Refill a filtered page after a conversation gains or loses its last bookmark.
            // Keep the visible turns, find position, draft and unsent attachments in the original snapshot.
            if(operation=="mark" && !completed.contains("error") && from(cmd,"historyFilter")=="marked"){
                cmd["op"]="view";
                auto list=run(path,cmd.dump(),protect,{},stop);
                if(list.contains("chats") && list.at("chats").empty() && list.value("page",0)>0){
                    cmd["page"]=list.value("page",0)-1;
                    list=run(path,cmd.dump(),protect,{},stop);
                }
                if(list.contains("chats"))
                    for(auto key:{"chats","page","more"}) completed[key]=std::move(list.at(key));
            }
            if(operation=="previewAccounts" && !completed.contains("error")) completed["text"]=std::move(cmd.at("text"));
            if((operation=="export" || operation=="transcript") && cmd.contains("ids") && !completed.contains("error")){
                const auto count=cmd.at("ids").size();
                if(count==0 || count>50 || completed.value("exportedChats",size_t(0))!=count ||
                   !completed.contains(operation=="export"?"backup":"markdown"))
                    throw Error{"导出范围与所选对话不一致，未保存文件。请重新选择。"};
            }
            if(operation=="attachment" && completed.contains("bytes"))
                writeBackup(file,completed.at("bytes").get_binary());
            if(operation=="transcript" && completed.contains("markdown"))
                writeBackup(file,completed.at("markdown").get_ref<const Text&>());
            if(operation=="export" && completed.contains("backup")) writeBackup(file,completed.at("backup").dump());
        }catch(const Error& ex){completed={{"error",ex.message}};}
         catch(...){completed={{"error","无法完成操作，请检查文件和权限"}};}
        PostMessageW(win,Finished,0,0);
    });
}
void confirmImport(Json);
void confirmProxy(Json);
void showUsage(const Json& report);
void showIndex(const Json& index);
void action(int id,int code);
void finish(){
    worker.join();busy=false;KillTimer(win,1);
    auto source=std::move(reviewedSource);
    loginLink.clear();queuedLoginLink.clear();
    POINT scroll{};
    const bool keepScroll=(operation=="send" && !following) || operation=="mark" || operation=="preferences";
    if(keepScroll) msg(Log,EM_GETSCROLLPOS,0,(LPARAM)&scroll);
    if(completed.value("draftFailed",false)){
        draftDirty=true;
        if(closing){
            if(MessageBoxW(win,L"草稿未能保存。仍要退出吗？",L"My Grok",MB_YESNO|MB_ICONWARNING|MB_DEFBUTTON2)!=IDYES){
                closing=false;
                ShowWindow(win,SW_SHOW);
            }
        }
    }
    if(closing){DestroyWindow(win);return;}
    set(Send,anchor.empty()?"发送":"发分支");set(Fetch,"测试连接并获取模型");set(ModelList,"刷新");
    const bool quoted=operation=="quote" && !completed.contains("error");
    const bool retry=completed.value("retryable",false) && !stop && (operation=="send" || operation=="models");
    if(completed.contains("error")){
        if(completed.value("signedOut",false)){
            for(auto& account:state["accounts"]) if(account.at("id")==state.at("owner")){
                account["ready"]=false;
                account["signedIn"]=false;
            }
            catalog=Json::array();
            modelNames=Json::object();
        }
        if(!settings && operation!="preview" && operation!="pick" && operation!="export" && operation!="transcript") render();
        set(Status,from(completed,"error"));
        if(completed.value("managePlan",false) && !smoke &&
           MessageBoxW(win,L"ChatGPT 请求受限。打开用量设置检查套餐和应用限额？",L"ChatGPT",MB_YESNO|MB_ICONINFORMATION)==IDYES)
            ShellExecuteW(win,L"open",L"https://chatgpt.com/settings/usage",nullptr,nullptr,SW_SHOWNORMAL);
    }else if(operation=="pick"){
        mediaLabels();
        set(Status,"已载入本机，点击「附件」可预览或移除。文件更新后请重新选择。");
    }else if(operation=="preview"){
        picture.test=smoke;
        auto choice=DialogBoxParamW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(780),win,media::pictureDialog,(LPARAM)&picture);
        if(smoke) smokePicture=choice==IDOK && picture.width==1 && picture.height==1 && picture.pixels.size()==4;
        if(choice==783 && picture.index>=0 && size_t(picture.index)<attachments.size()){
            attachments.remove(size_t(picture.index));mediaLabels();
        }
        picture={};
        set(Status,choice==-1?"无法打开预览窗口":choice==783?"已移除附件":"已关闭本机预览");
    }else if(operation=="preferences"){
        const auto selected=msg(TurnList,CB_GETCURSEL);
        state["preferences"]=std::move(completed.at("preferences"));
        if(from(state,"chat").empty()) state["starters"]=state.at("preferences").at("starters");
        render();
        msg(TurnList,CB_SETCURSEL,selected);
        set(Status,"已保存当前账号的外观与快捷开场");
    }else if(operation=="usage" || operation=="clearUsage"){
        auto report=std::move(completed);
        completed=Json::object();
        layout();
        set(Status,operation=="clearUsage"?"已清空当前账号的本机统计":"仅统计本机成功保存的回复");
        showUsage(report);
        return;
    }else if(operation=="reviewImport"){
        auto report=std::move(completed);
        completed=Json::object();
        layout();
        if(!source || !report.contains("receipt") || !report.contains("items")){
            set(Status,"预览无效，请重新选择文件");return;
        }
        set(Status,"请核对待导入的账号，取消不会修改账号或对话");
        ImportReview review{report,*source};
        auto result=review.open();
        if(result==IDOK && !review.selection.empty()){
            source->options["selection"]=std::move(review.selection);
            source->options["receipt"]=std::move(report.at("receipt"));
            if(report.at("importKind")=="config" && !from(state,"owner").empty()){
                source->options["returnOwner"]=state.at("owner");
                source->options["returnChat"]=state.at("chat");
            }
            begin({{"op","import"}},{},{},std::move(source));
        }else{
            set(Status,result==IDCANCEL?"已取消导入，账号与对话未更改":"无法显示预览，未导入任何账号");
            SetFocus(controls[Import]);
        }
        return;
    }else if(operation=="previewAccounts" || operation=="previewProxy"){
        auto report=std::move(completed);
        completed=Json::object();
        layout();
        if(operation=="previewProxy") confirmProxy(std::move(report));
        else confirmImport(std::move(report));
        return;
    }else if(operation=="index" || operation=="globalSearch"){
        auto index=std::move(completed);
        completed=Json::object();
        layout();
        set(Status,"选择消息即可定位到原对话");
        showIndex(index);
        return;
    }else if(operation=="mark"){
        const auto selected=msg(TurnList,CB_GETCURSEL);
        for(auto& t:state.at("turns"))
            if(t.at("id")==completed.at("turn")) t["marks"]=completed.at("marks");
        if(completed.contains("chats")){
            for(auto key:{"chats","page","more"}) state[key]=std::move(completed.at(key));
        }else if(completed.contains("marked")){
            for(auto& row:state.at("chats")) if(row.at("id")==state.at("chat")) row["marked"]=completed.at("marked");
        }
        render();
        msg(TurnList,CB_SETCURSEL,selected);
        set(Status,completed.at("enabled").get<bool>()?"已收藏，可在左栏「消息收藏」查看":"已取消消息收藏");
    }else if(operation=="probe"){
        auto previous=value(Model);
        auto& ids=completed.at("models");
        for(auto& id:ids) msg(Model,CB_ADDSTRING,0,(LPARAM)wide(id.get<Text>()).c_str());
        set(Model,previous);
        set(Status,from(completed,"route")+" · 模型列表可访问 · "+completed.at("elapsedMs").dump()+
                   " ms · "+std::to_string(ids.size())+" 个模型 · 表单未保存");
    }else if(operation=="models"){
        auto selected=modelSlug(value(ActiveModel));
        catalog=completed.at("models");
        modelNames=completed.value("names",Json::object());
        populateModels(selected);
        set(Status,"已加载可用模型，可输入关键词筛选");
    }else if(operation=="quote"){
        restoreDraft(completed.at("draft"));
        set(Status,"已将引用追加到草稿，补充内容后再发送");
    }else if(operation=="export") set(Status,historyFeedback.empty()?"备份已保存，不含 API Key":historyFeedback);
    else if(operation=="attachment") set(Status,"附件已另存，请确认来源可信后再打开");
    else if(operation=="transcript") set(Status,historyFeedback.empty()?"已保存 Markdown 明文对话":historyFeedback);
    else{
        bool accountChanged=operation=="logout" || completed.at("owner")!=state.at("owner");
        if(accountChanged || operation=="batchProxy" || operation=="dav" || operation=="import" || operation=="save" || operation=="loginGPT"){catalog=Json::array();modelNames=Json::object();}
        if(operation=="send" || operation=="record" || accountChanged || completed.at("chat")!=state.at("chat")){
            attachments.clear();enabledTools.clear();mediaLabels();
            restoreDraft(completed.at("draft"));
        }
        state=std::move(completed);settings=false;set(Key,"");set(Auth,"");msg(ClearAuth,BM_SETCHECK,BST_UNCHECKED);render();
        if(operation=="import"){
            const auto kind=from(state,"importKind");
            Text status=kind=="config"?"已按账号 ID 合并配置":kind=="backup"?"已追加备份内容":"已完成导入";
            const auto hint=importSetupHint(state);
            set(Status,hint.empty()?status:status+" · "+hint);
            if(state.contains("summary") && !smoke){
                auto summary=from(state,"summary");
                if(!hint.empty()) summary+="\r\n\r\n"+hint;
                MessageBoxW(win,wide(summary).c_str(),L"导入完成",MB_ICONINFORMATION);
            }
        }else if(isGPT()) set(Status,current().value("ready",false)?"使用 ChatGPT 套餐 · 仅文字 · Ctrl + U 管理用量":"请编辑账号，登录并授权使用 ChatGPT 套餐");
        else if(isLocal()) set(Status,"本机模型 · 仅文字 · 127.0.0.1:8080 · 请确认端口由可信服务使用");
        else if(isWeb()) set(Status,"官网模式 · Ctrl + Enter 记录回复 · Ctrl + N 新对话 · 仅本机保存");
        else set(Status,"Ctrl + Enter 发送   ·   Ctrl + N 新对话   ·   普通发送继续最新对话");
        if(operation=="addAccounts") set(Status,from(state,"summary"));
        if(operation=="batchProxy") set(Status,from(state,"summary"));
        if(operation=="labels") set(Status,"已保存账号分组、标签、备注和置顶设置");
        if(operation=="organize" && !historyFeedback.empty()) set(Status,historyFeedback);
        if(operation=="find") set(Status,"F3 查找更早结果   ·   Shift + F3 查找较新结果   ·   Ctrl + F 重新查找");
        if(operation=="deleteTurn") set(Status,"已删除本轮问答，其他轮次保留");
        if(operation=="dav" && state.contains("summary") && !smoke)
            MessageBoxW(win,wide(from(state,"summary")).c_str(),L"WebDAV",MB_ICONINFORMATION);
        if(operation=="syncHistory" && state.contains("summary") && !smoke)
            MessageBoxW(win,wide(from(state,"summary")).c_str(),L"历史同步完成",MB_ICONINFORMATION);
        if(state.contains("warning") && !smoke) MessageBoxW(win,wide(from(state,"warning")).c_str(),L"My Grok",MB_ICONWARNING);
        SetFocus(controls[Draft]);
    }
    completed.clear();layout();
    if(keepScroll) msg(Log,EM_SETSCROLLPOS,0,(LPARAM)&scroll);
    if(quoted){
        SetFocus(controls[Draft]);
        msg(Draft,EM_SETSEL,GetWindowTextLengthW(controls[Draft]),-1);
        msg(Draft,EM_SCROLLCARET);
    }
    if(retry){
        const bool sending=operation=="send";
        auto prompt=wide(value(Status))+(sending && isLocal()?L"\n\n要重新请求本机模型吗？":sending?
            L"\n\n上次请求可能已计费。重新发送会发起新请求，可能再次计费。\n要重新发送吗？":
            L"\n\n是否重新获取模型列表？");
        if(MessageBoxW(win,prompt.c_str(),L"My Grok",MB_YESNO|MB_DEFBUTTON2|MB_ICONWARNING)==IDYES)
            action(sending?Send:ModelList,BN_CLICKED);
        return;
    }
    if(!smoke && operation=="probe" && msg(Model,CB_GETCOUNT)>0) msg(Model,CB_SHOWDROPDOWN,TRUE);
    if(operation=="models" && !catalog.empty()) msg(ActiveModel,CB_SHOWDROPDOWN,TRUE);
}
bool confirm(const wchar_t* text){
    return MessageBoxW(win,text,L"My Grok",MB_ICONWARNING|MB_YESNO|MB_DEFBUTTON2)==IDYES;
}
bool confirmSwitch(const Text& name){
    return (attachments.empty() && enabledTools.empty()) ||
        confirm(wide("切换到「"+name+"」？文字草稿会保留，未发送的附件和本次选择的工具会清空。").c_str());
}
void switchAccount(size_t index){
    const auto& accounts=state.at("accounts");
    for(size_t i=0;i<accounts.size();++i)
        if(accounts[i].at("id")==state.at("owner")) msg(Accounts,CB_SETCURSEL,i);
    if(index>=accounts.size() || accounts[index].at("id")==state.at("owner")) return;
    if(confirmSwitch(from(accounts[index],"name"))) begin({{"op","activate"},{"owner",accounts[index].at("id")}});
}
Json directoryCommand(const Text&);
enum AccountFilter { AllAccounts=920, PendingAccounts, ReadyAccounts, ResetAccounts, EmptyAccounts };
INT_PTR CALLBACK accountDialog(HWND h,UINT m,WPARAM wp,LPARAM lp){
    auto list=GetDlgItem(h,812);
    const auto id=LOWORD(wp);
    if(m==WM_INITDIALOG){
        SetWindowLongPtrW(h,DWLP_USER,lp);
        SendDlgItemMessageW(h,811,EM_SETLIMITTEXT,128,0);
        SendDlgItemMessageW(h,811,EM_SETCUEBANNER,TRUE,(LPARAM)L"名称、模型、分组、标签或备注");
        CheckRadioButton(h,AllAccounts,ReadyAccounts,AllAccounts);
    }
    const bool filterClick=m==WM_COMMAND && id>=AllAccounts && id<=ResetAccounts && HIWORD(wp)==BN_CLICKED;
    if(filterClick){
        CheckRadioButton(h,AllAccounts,ReadyAccounts,id==ResetAccounts?AllAccounts:id);
        if(id==ResetAccounts){
            SendMessageW(h,WM_NEXTDLGCTL,(WPARAM)GetDlgItem(h,811),TRUE);
            if(GetWindowTextLengthW(GetDlgItem(h,811))){
                SetDlgItemTextW(h,811,L""); // EN_CHANGE rebuilds the list with both filters cleared.
                return TRUE;
            }
        }
    }
    if(m==WM_INITDIALOG || filterClick || (m==WM_COMMAND && id==811 && HIWORD(wp)==EN_CHANGE)){
        wchar_t term[129]{};
        GetDlgItemTextW(h,811,term,129);
        const bool pendingOnly=IsDlgButtonChecked(h,PendingAccounts)==BST_CHECKED;
        const bool readyOnly=IsDlgButtonChecked(h,ReadyAccounts)==BST_CHECKED;
        size_t pendingCount=0,readyCount=0;
        SendMessageW(list,WM_SETREDRAW,FALSE,0);
        SendMessageW(list,LB_RESETCONTENT,0,0);
        const auto& accounts=state.at("accounts");
        int selected=0;
        std::vector<size_t> order;
        for(size_t i=0;i<accounts.size();++i) order.push_back(i);
        std::stable_sort(order.begin(),order.end(),[&](size_t a,size_t b){
            if(accounts[a].at("pinned")!=accounts[b].at("pinned")) return accounts[a].at("pinned")==true;
            return accounts[a].at("recent")>accounts[b].at("recent");
        });
        auto dc=GetDC(list);
        auto oldFont=dc?SelectObject(dc,(HFONT)SendMessageW(list,WM_GETFONT,0,0)):nullptr;
        LONG width=0;
        for(auto i:order){
            const auto& p=accounts[i];
            auto label=accountLabel(p);
            if(p.at("pinned")==true) label=L"★ "+label;
            for(auto key:{"group","tags","note"}) if(!from(p,key).empty()) label+=L" · "+wide(from(p,key));
            if(*term && FindStringOrdinal(FIND_FROMSTART,label.c_str(),-1,term,-1,TRUE)<0) continue;
            const bool ready=accountReady(p);
            if(ready) ++readyCount;
            else ++pendingCount;
            if((pendingOnly && ready) || (readyOnly && !ready)) continue;
            bool active=p.at("id")==state.at("owner");
            if(active) label=L"当前 · "+label;
            auto row=SendMessageW(list,LB_ADDSTRING,0,(LPARAM)label.c_str());
            if(row<0) continue;
            SendMessageW(list,LB_SETITEMDATA,row,i);
            if(active) selected=int(row);
            SIZE extent{};
            if(dc && GetTextExtentPoint32W(dc,label.c_str(),int(label.size()),&extent))
                width=std::max(width,extent.cx);
        }
        if(dc){
            if(oldFont) SelectObject(dc,oldFont);
            ReleaseDC(list,dc);
        }
        auto count=SendMessageW(list,LB_GETCOUNT,0,0);
        if(count>0) SendMessageW(list,LB_SETCURSEL,selected,0);
        SendMessageW(list,LB_SETHORIZONTALEXTENT,width+px(12),0);
        SendMessageW(list,WM_SETREDRAW,TRUE,0);
        ShowWindow(list,count>0?SW_SHOWNA:SW_HIDE);
        InvalidateRect(list,nullptr,TRUE);
        EnableWindow(GetDlgItem(h,IDOK),count>0);
        EnableWindow(GetDlgItem(h,814),count>0);
        EnableWindow(GetDlgItem(h,817),*term!=0);
        EnableWindow(GetDlgItem(h,ResetAccounts),*term || pendingOnly || readyOnly);
        auto caption=[&](int control,const wchar_t* label,size_t total){
            SetDlgItemTextW(h,control,(Wide(label)+L" "+std::to_wstring(total)).c_str());
        };
        caption(AllAccounts,L"全部(&1)",pendingCount+readyCount);
        caption(PendingAccounts,L"待设置(&2)",pendingCount);
        caption(ReadyAccounts,L"可用(&3)",readyCount);
        auto summary=L"显示 "+std::to_wstring(count)+L" / "+std::to_wstring(accounts.size())+L" 个账号\r\n置顶优先 · 最近使用在前";
        SetDlgItemTextW(h,813,summary.c_str());
        if(!count){
            const wchar_t* empty=accounts.empty()?L"还没有账号，可在下方批量导入。":
                *term?L"没有匹配的账号。可重置筛选，或全局搜索对话。":
                pendingOnly?L"没有待设置的账号。重置可查看全部账号。":
                L"暂时没有可用账号。选择「待设置」查看详情。";
            SetDlgItemTextW(h,EmptyAccounts,empty);
        }
        ShowWindow(GetDlgItem(h,EmptyAccounts),count?SW_HIDE:SW_SHOWNA);
        if(m==WM_INITDIALOG && smoke){
            // Exercise both an imported API name and the pinned local model's group.
            const bool groupSearch=isLocal();
            const auto query=groupSearch?L"tEAm":L"lEGaCy";
            SetDlgItemTextW(h,811,query);
            SendMessageW(h,WM_COMMAND,groupSearch?PendingAccounts:ReadyAccounts,0);
            bool ok=SendMessageW(list,LB_GETCOUNT,0,0)==0 && !IsWindowEnabled(GetDlgItem(h,IDOK)) &&
                    !IsWindowEnabled(GetDlgItem(h,814)) && IsWindowEnabled(GetDlgItem(h,817));
            SendMessageW(h,WM_COMMAND,ResetAccounts,0);
            ok=ok && GetWindowTextLengthW(GetDlgItem(h,811))==0 && IsDlgButtonChecked(h,AllAccounts)==BST_CHECKED &&
               SendMessageW(list,LB_GETCOUNT,0,0)==LRESULT(accounts.size());
            SendMessageW(h,WM_COMMAND,groupSearch?ReadyAccounts:PendingAccounts,0);
            SetDlgItemTextW(h,811,query);
            ok=ok && SendMessageW(list,LB_GETCOUNT,0,0)==1 && IsWindowEnabled(GetDlgItem(h,IDOK));
            PostMessageW(h,WM_COMMAND,ok?IDOK:IDCANCEL,0);
        }
        return TRUE;
    }
    if(m!=WM_COMMAND) return FALSE;
    if(LOWORD(wp)==IDCANCEL){EndDialog(h,0);return TRUE;}
    if(LOWORD(wp)>=814 && LOWORD(wp)<=817){
        auto& cmd=*reinterpret_cast<Json*>(GetWindowLongPtrW(h,DWLP_USER));
        if(LOWORD(wp)==814){
            auto row=SendMessageW(list,LB_GETCURSEL,0,0);
            if(row<0) return TRUE;
            cmd=state.at("accounts").at(size_t(SendMessageW(list,LB_GETITEMDATA,row,0)));
            cmd["op"]="labels";cmd["owner"]=state.at("owner");cmd["chat"]=state.at("chat");cmd["before"]=from(state,"before");
        }else if(LOWORD(wp)==817){
            wchar_t text[129]{};
            GetDlgItemTextW(h,811,text,129);
            cmd={{"op","globalSearch"},{"query",utf8(text)}};
        }else cmd=directoryCommand(LOWORD(wp)==815?"batchProxy":"previewAccounts");
        EndDialog(h,0);
        return TRUE;
    }
    if(LOWORD(wp)==IDOK || (LOWORD(wp)==812 && HIWORD(wp)==LBN_DBLCLK)){
        auto row=SendMessageW(list,LB_GETCURSEL,0,0);
        if(row>=0) EndDialog(h,1+SendMessageW(list,LB_GETITEMDATA,row,0));
        else if(smoke) EndDialog(h,0);
        return TRUE;
    }
    return FALSE;
}
#include "directory.hpp"

#include "webdav.hpp"
struct BackupPrompt {
    bool save;
    Text password;
    bool originals=false;
    bool config=false;
    size_t chats=0;
    ~BackupPrompt(){wipeImportText(password);}
};
INT_PTR CALLBACK passwordDialog(HWND dialog,UINT message,WPARAM wp,LPARAM lp){
    if(message==WM_INITDIALOG){
        SetWindowLongPtrW(dialog,DWLP_USER,lp);
        auto& request=*reinterpret_cast<BackupPrompt*>(lp);
        SetDlgItemTextW(dialog,501,request.save?
            L"备份含对话、提示词和代理地址。密码至少 12 字节，遗忘无法找回。留空将导出明文。":
            L"加密备份请填写密码。普通 JSON 或旧版 ZIP 请留空。");
        for(int id:{502,504}) SendDlgItemMessageW(dialog,id,EM_SETLIMITTEXT,256,0);
        if(request.config){
            SetDlgItemTextW(dialog,501,L"仅导出账号配置、代理地址和提示词，不含对话与密钥。密码至少 12 字节，留空导出明文。");
            ShowWindow(GetDlgItem(dialog,505),SW_HIDE);
        }
        if(request.chats){
            SetWindowTextW(dialog,(L"备份所选 "+std::to_wstring(request.chats)+L" 条对话").c_str());
            SetDlgItemTextW(dialog,501,L"含所选对话、代理和提示词，不含草稿或密钥。密码至少 12 字节，留空为明文。");
            SetDlgItemTextW(dialog,IDOK,L"选择位置");
            if(smoke) PostMessageW(dialog,WM_COMMAND,IDOK,0);
        }
        if(!request.save){
            for(int id:{503,504}) ShowWindow(GetDlgItem(dialog,id),SW_HIDE);
            SetWindowTextW(dialog,L"预览备份或配置");
            SetDlgItemTextW(dialog,501,L"加密文件请填写密码，普通 JSON 或旧版 ZIP 请留空。预览后可选择要导入的账号。");
            SetDlgItemTextW(dialog,IDOK,L"预览");
            SetDlgItemTextW(dialog,505,L"恢复附件原件（最多 8 MiB，明文存于本机）");
        }
        return TRUE;
    }
    if(message!=WM_COMMAND) return FALSE;
    if(LOWORD(wp)==IDCANCEL){EndDialog(dialog,IDCANCEL);return TRUE;}
    if(LOWORD(wp)!=IDOK) return FALSE;
    auto& request=*reinterpret_cast<BackupPrompt*>(GetWindowLongPtrW(dialog,DWLP_USER));
    wchar_t first[257]{},second[257]{};
    GetDlgItemTextW(dialog,502,first,257);GetDlgItemTextW(dialog,504,second,257);
    request.originals=IsDlgButtonChecked(dialog,505)==BST_CHECKED;
    wipeImportText(request.password);
    request.password=utf8(first);
    bool mismatch=request.save && wcscmp(first,second)!=0;
    bool invalid=first[0] && (request.password.size()<12 || request.password.size()>256);
    SecureZeroMemory(first,sizeof(first));SecureZeroMemory(second,sizeof(second));
    if(request.save && request.originals && request.password.empty()){
        MessageBoxW(dialog,L"包含原件时必须设置备份密码。",L"My Grok",MB_ICONWARNING);
        return TRUE;
    }
    if(mismatch || invalid){
        MessageBoxW(dialog,mismatch?L"两次密码输入不一致":L"密码须为 12 至 256 个 UTF-8 字节",L"My Grok",MB_ICONWARNING);
        return TRUE;
    }
    EndDialog(dialog,IDOK);return TRUE;
}
INT_PTR CALLBACK contextDialog(HWND dialog,UINT message,WPARAM wp,LPARAM lp){
    if(message==WM_INITDIALOG){
        SetWindowLongPtrW(dialog,DWLP_USER,lp);
        const auto& value=*reinterpret_cast<Json*>(lp);
        SetWindowTextW(dialog,from(state,"chat").empty()?L"此账号 · 新对话默认设置":L"仅当前对话 · 上下文设置");
        ShowWindow(GetDlgItem(dialog,608),from(state,"chat").empty()?SW_SHOW:SW_HIDE);
        CheckDlgButton(dialog,608,state.value("follow",true)?BST_CHECKED:BST_UNCHECKED);
        if(value.at("review").get<bool>()){
            SetDlgItemTextW(dialog,603,L"导入的提示词尚未启用。请核对全文，或清空后保存。启用后随每条消息发送。");
            SetDlgItemTextW(dialog,IDOK,L"确认并保存");
        }
        Wide lines;
        for(auto c:wide(from(value,"prompt"))){
            if(c==L'\n') lines+=L'\r';
            lines+=c;
        }
        SendDlgItemMessageW(dialog,602,EM_SETLIMITTEXT,16384,0);
        SetDlgItemTextW(dialog,602,lines.c_str());
        for(int i=0;i<=20;++i){
            auto label=i?std::to_wstring(i)+L" 轮":Wide(L"0 · 不发送历史");
            SendDlgItemMessageW(dialog,605,CB_ADDSTRING,0,(LPARAM)label.c_str());
        }
        SendDlgItemMessageW(dialog,605,CB_SETCURSEL,value.at("rounds").get<int>(),0);
        if(smoke){
            CheckDlgButton(dialog,608,BST_UNCHECKED);
            SetDlgItemTextW(dialog,602,L"简洁\r\n回答");
            SendDlgItemMessageW(dialog,605,CB_SETCURSEL,3,0);
            PostMessageW(dialog,WM_COMMAND,IDOK,0);
        }
        return TRUE;
    }
    if(message!=WM_COMMAND) return FALSE;
    if(LOWORD(wp)==IDCANCEL){EndDialog(dialog,IDCANCEL);return TRUE;}
    if(LOWORD(wp)==607){
        CheckDlgButton(dialog,608,BST_CHECKED);
        SetDlgItemTextW(dialog,602,L"");
        SendDlgItemMessageW(dialog,605,CB_SETCURSEL,20,0);
        return TRUE;
    }
    if(LOWORD(wp)!=IDOK) return FALSE;
    Wide lines(GetWindowTextLengthW(GetDlgItem(dialog,602))+1,0);
    lines.resize(GetDlgItemTextW(dialog,602,lines.data(),int(lines.size())));
    lines.erase(std::remove(lines.begin(),lines.end(),L'\r'),lines.end());
    auto prompt=utf8(lines);
    int rounds=int(SendDlgItemMessageW(dialog,605,CB_GETCURSEL,0,0));
    if((!lines.empty() && prompt.empty()) || prompt.size()>8192 || rounds<0 || rounds>20){
        MessageBoxW(dialog,L"请填写有效文本（最多 8192 个 UTF-8 字节），并选择历史轮数。",L"My Grok",MB_ICONWARNING);
        return TRUE;
    }
    auto& value=*reinterpret_cast<Json*>(GetWindowLongPtrW(dialog,DWLP_USER));
    value={{"context",{{"prompt",prompt},{"rounds",rounds}}}};
    if(from(state,"chat").empty()) value["follow"]=IsDlgButtonChecked(dialog,608)==BST_CHECKED;
    EndDialog(dialog,IDOK);
    return TRUE;
}
INT_PTR CALLBACK folderNameDialog(HWND dialog,UINT message,WPARAM wp,LPARAM lp){
    if(message==WM_INITDIALOG){
        SetWindowLongPtrW(dialog,DWLP_USER,lp);
        auto& name=*reinterpret_cast<Text*>(lp);
        SendDlgItemMessageW(dialog,722,EM_SETLIMITTEXT,96,0);
        if(!name.empty()){
            SetWindowTextW(dialog,L"重命名文件夹");
            SetDlgItemTextW(dialog,722,wide(name).c_str());
        }
        if(smoke){
            SetDlgItemTextW(dialog,722,L"工作笔记");
            PostMessageW(dialog,WM_COMMAND,IDOK,0);
        }
        return TRUE;
    }
    if(message!=WM_COMMAND) return FALSE;
    if(LOWORD(wp)==IDCANCEL){EndDialog(dialog,IDCANCEL);return TRUE;}
    if(LOWORD(wp)!=IDOK) return FALSE;
    wchar_t buf[97]{};
    GetDlgItemTextW(dialog,722,buf,97);
    auto text=utf8(buf);
    if(text.find_first_not_of(" \t\r\n")==Text::npos || text.size()>96){
        MessageBoxW(dialog,L"请填写有效的文件夹名称，最多 96 个 UTF-8 字节。",L"My Grok",MB_ICONWARNING);
        return TRUE;
    }
    *reinterpret_cast<Text*>(GetWindowLongPtrW(dialog,DWLP_USER))=text;
    EndDialog(dialog,IDOK);
    return TRUE;
}
struct HistoryOrganizer {
    Json command;
    fs::path destination;
    int probeAction=710;
};
struct HistorySelection {
    Json ids=Json::array();
    bool pinned=false,unpinned=false;
    explicit HistorySelection(HWND dialog){
        const auto& chats=state.at("chats");
        for(size_t i=0;i<chats.size();++i){
            if(SendDlgItemMessageW(dialog,706,LB_GETSEL,i,0)<=0) continue;
            ids.push_back(chats[i].at("id"));
            if(chats[i].value("pinned",false)) pinned=true;
            else unpinned=true;
        }
    }
    bool valid() const {return !ids.empty() && ids.size()<=50;}
};
void updateSelection(HWND dialog){
    const HistorySelection selected(dialog);
    const auto count=selected.ids.size(),total=state.at("chats").size();
    for(int id:{IDOK,713,714}) EnableWindow(GetDlgItem(dialog,id),selected.valid());
    EnableWindow(GetDlgItem(dialog,711),selected.valid() && selected.unpinned);
    EnableWindow(GetDlgItem(dialog,712),selected.valid() && selected.pinned);
    auto info=L"第 "+std::to_wstring(state.value("page",0)+1)+L" 页 · 已选 "+std::to_wstring(count)+
              L" / "+std::to_wstring(total)+L" · 单击或空格多选";
    SetDlgItemTextW(dialog,704,total?info.c_str():L"本页没有对话，请在历史栏更改筛选。");
    SetDlgItemTextW(dialog,705,count>0 && count==total?L"清空选择(&A)":L"全选本页(&A)");
    SetDlgItemTextW(dialog,710,count>0?L"新建并移入":L"新建文件夹");
}
bool prepareSelectedExport(HWND dialog,HistoryOrganizer& form,const HistorySelection& selected,bool markdown){
    if(!selected.valid() || from(state,"owner").empty()) return false;
    BackupPrompt prompt{true,{},false,false,selected.ids.size()};
    if(markdown){
        auto warning=L"将所选 "+std::to_wstring(selected.ids.size())+
            L" 条对话的标题和问答写入同一个 Markdown 明文文件？\n\n不含草稿，不能用于恢复备份。";
        if(!smoke && MessageBoxW(dialog,warning.c_str(),L"导出 Markdown",
            MB_YESNO|MB_ICONWARNING|MB_DEFBUTTON2)!=IDYES) return false;
    }else if(DialogBoxParamW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(500),dialog,passwordDialog,(LPARAM)&prompt)!=IDOK)
        return false;
    if(!smoke) form.destination=choose(true,markdown,false,dialog);
    if(form.destination.empty()) return false;
    form.command={{"op",markdown?"transcript":"export"},{"owner",state.at("owner")},{"chat",""},{"ids",selected.ids}};
    if(!markdown){
        form.command["password"]=std::move(prompt.password);
        form.command["originals"]=prompt.originals;
    }
    return true;
}
INT_PTR CALLBACK organizeDialog(HWND dialog,UINT message,WPARAM wp,LPARAM lp){
    if(message==WM_INITDIALOG){
        SetWindowLongPtrW(dialog,DWLP_USER,lp);
        auto scope=value(HistoryFilter)+" · "+value(FolderList);
        if(!from(state,"search").empty()) scope+=" · "+from(state,"search");
        SetDlgItemTextW(dialog,701,wide(scope).c_str());
        bool editable=from(state,"folder").size()==32;
        for(int id:{702,703}) EnableWindow(GetDlgItem(dialog,id),editable);
        EnableWindow(GetDlgItem(dialog,705),!state.at("chats").empty());
        fillHistory(GetDlgItem(dialog,706),true);
        SendDlgItemMessageW(dialog,708,CB_ADDSTRING,0,(LPARAM)L"未分类");
        for(const auto& item:state.at("folders"))
            SendDlgItemMessageW(dialog,708,CB_ADDSTRING,0,(LPARAM)wide(from(item,"name")).c_str());
        SendDlgItemMessageW(dialog,708,CB_SETCURSEL,0,0);
        updateSelection(dialog);
        if(smoke){
            auto& form=*reinterpret_cast<HistoryOrganizer*>(lp);
            if(IsWindowEnabled(GetDlgItem(dialog,713)) || IsWindowEnabled(GetDlgItem(dialog,714))){
                EndDialog(dialog,-1);return TRUE;
            }
            SendMessageW(dialog,WM_COMMAND,705,0);
            if(!IsWindowEnabled(GetDlgItem(dialog,form.probeAction))){EndDialog(dialog,-1);return TRUE;}
            PostMessageW(dialog,WM_COMMAND,form.probeAction,0);
        }
        return TRUE;
    }
    if(message!=WM_COMMAND) return FALSE;
    auto id=LOWORD(wp);
    if(id==IDCANCEL){EndDialog(dialog,IDCANCEL);return TRUE;}
    if(id==705 || (id==706 && HIWORD(wp)==LBN_SELCHANGE)){
        if(id==705){
            auto count=SendDlgItemMessageW(dialog,706,LB_GETSELCOUNT,0,0);
            SendDlgItemMessageW(dialog,706,LB_SETSEL,count!=int(state.at("chats").size()),-1);
        }
        updateSelection(dialog);
        return TRUE;
    }
    if(id!=IDOK && id!=702 && id!=703 && (id<710 || id>714)) return FALSE;
    auto& form=*reinterpret_cast<HistoryOrganizer*>(GetWindowLongPtrW(dialog,DWLP_USER));
    auto& cmd=form.command;
    const HistorySelection selected(dialog);
    if(id>=711 && id<=714){
        if(!selected.valid() || !IsWindowEnabled(GetDlgItem(dialog,id))) return TRUE;
        if(id==711 || id==712){
            cmd["action"]="pin";cmd["enabled"]=id==711;cmd["ids"]=selected.ids;
        }else if(!prepareSelectedExport(dialog,form,selected,id==714)){
            if(smoke) EndDialog(dialog,IDCANCEL);
            return TRUE;
        }
    }else if(id==703){
        if(MessageBoxW(dialog,L"删除此文件夹？对话和草稿都会保留，对话将移回未分类。",
                       L"My Grok",MB_ICONWARNING|MB_YESNO|MB_DEFBUTTON2)!=IDYES) return TRUE;
        cmd["action"]="delete";
    }else if(id==702 || id==710){
        Text name;
        if(id==702) for(auto& item:state.at("folders")) if(item.at("id")==state.at("folder")) name=from(item,"name");
        if(DialogBoxParamW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(720),dialog,folderNameDialog,(LPARAM)&name)!=IDOK)
            return TRUE;
        cmd["name"]=name;
        cmd["action"]=id==702?"rename":"create";
        if(id==710) cmd["folder"]="";
    }else{
        auto idx=SendDlgItemMessageW(dialog,708,CB_GETCURSEL,0,0);
        if(idx<0 || size_t(idx)>state.at("folders").size()) return TRUE;
        cmd["action"]="move";
        cmd["folder"]=idx==0?"-":from(state.at("folders")[size_t(idx-1)],"id");
    }
    if(id==IDOK || id==710){
        if(id==IDOK && !selected.valid()) return TRUE;
        if(selected.valid()) cmd["ids"]=selected.ids;
    }
    EndDialog(dialog,IDOK);
    return TRUE;
}
INT_PTR CALLBACK findDialog(HWND dialog,UINT message,WPARAM wp,LPARAM lp){
    if(message==WM_INITDIALOG){
        SetWindowLongPtrW(dialog,DWLP_USER,lp);
        SendDlgItemMessageW(dialog,732,EM_SETLIMITTEXT,256,0);
        auto& query=*reinterpret_cast<Text*>(lp);
        SetDlgItemTextW(dialog,732,wide(query).c_str());
        if(smoke){
            SetDlgItemTextW(dialog,732,L"Earlier");
            PostMessageW(dialog,WM_COMMAND,IDOK,0);
        }
        return TRUE;
    }
    if(message!=WM_COMMAND) return FALSE;
    if(LOWORD(wp)==IDCANCEL){EndDialog(dialog,IDCANCEL);return TRUE;}
    if(LOWORD(wp)!=IDOK) return FALSE;
    wchar_t buf[257]{};
    GetDlgItemTextW(dialog,732,buf,257);
    auto text=utf8(buf);
    if(text.find_first_not_of(" \t\r\n")==Text::npos || text.size()>256){
        MessageBoxW(dialog,L"请填写查找内容，最多 256 个 UTF-8 字节。",L"My Grok",MB_ICONWARNING);
        return TRUE;
    }
    *reinterpret_cast<Text*>(GetWindowLongPtrW(dialog,DWLP_USER))=text;
    EndDialog(dialog,IDOK);
    return TRUE;
}
Json pageCommand(const Text& op){
    return {{"op",op},{"owner",state.at("owner")},{"chat",state.at("chat")},{"page",state.at("page")},
            {"before",from(state,"before")},{"search",from(state,"search")},{"historyFilter",from(state,"historyFilter")}};
}
Json organizeCommand(){
    auto cmd=pageCommand("organize");
    cmd["folder"]=from(state,"folder");
    return cmd;
}
bool organizeHistory(int probeAction=710,fs::path destination={}){
    HistoryOrganizer form{organizeCommand(),std::move(destination),probeAction};
    auto result=DialogBoxParamW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(700),win,organizeDialog,(LPARAM)&form);
    if(result!=IDOK){
        if(result==-1) set(Status,"无法打开整理对话窗口");
        return false;
    }
    begin(std::move(form.command),std::move(form.destination));
    return true;
}
void findMessage(int control){
    if(state.at("turns").empty()) return;
    Json cmd=pageCommand("find");
    Text query=state.contains("match")?from(state.at("match"),"query"):"";
    if(control==FindMessage || query.empty()){
        if(DialogBoxParamW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(730),win,findDialog,(LPARAM)&query)!=IDOK) return;
    }else{
        auto direction=control==Earlier?"older":"newer";
        if(!state.at("match").value(direction,false)) return;
        cmd["direction"]=direction;
        cmd["turn"]=state.at("match").at("id");
    }
    cmd["query"]=query;
    begin(cmd);
}
Wide usageLine(const Json& row){
    auto replies=row.at("replies").get<int64_t>();
    auto metric=[&](const char* key,const char* count)->Wide{
        const auto known=row.at(count).get<int64_t>();
        if(!known) return L"—";
        auto number=std::to_wstring(row.at(key).get<int64_t>());
        for(int pos=int(number.size())-3;pos>0;pos-=3) number.insert(pos,L",");
        return number+(known==replies?L"":L"（部分）");
    };
    return metric("tokens","totals")+L" tokens   ·   输入 "+metric("prompt","inputs")+
           L"   ·   输出 "+metric("completion","outputs")+L"\r\n共 "+std::to_wstring(replies)+
           L" 条回复，"+std::to_wstring(row.at("totals").get<int64_t>())+L" 条有总量";
}
constexpr int usageDays[]={1,7,30,0};
bool smokeUsage=false;
INT_PTR CALLBACK usageDialog(HWND dialog,UINT m,WPARAM wp,LPARAM lp){
    if(m==WM_INITDIALOG){
        const auto& report=*reinterpret_cast<const Json*>(lp);
        SetWindowTextW(dialog,wide("本机用量 · "+from(report,"name")).c_str());
        for(auto label:{L"今天",L"近 7 天",L"近 30 天",L"全部"})
            SendDlgItemMessageW(dialog,771,CB_ADDSTRING,0,(LPARAM)label);
        for(int i=0;i<4;++i) if(report.at("days")==usageDays[i])
            SendDlgItemMessageW(dialog,771,CB_SETCURSEL,i,0);
        for(auto label:{L"按模型",L"按日期"}) SendDlgItemMessageW(dialog,772,CB_ADDSTRING,0,(LPARAM)label);
        SendDlgItemMessageW(dialog,772,CB_SETCURSEL,report.at("daily").get<bool>(),0);
        const int page=report.at("page").get<int>();
        SetDlgItemTextW(dialog,773,(L"第 "+std::to_wstring(page+1)+L" 页").c_str());
        const auto& summary=report.at("summary");
        Wide text=summary.at("replies")==0?L"这个时段还没有记录":L"合计    "+usageLine(summary);
        for(const auto& row:report.at("items"))
            text+=L"\r\n\r\n"+wide(from(row,"label"))+L"\r\n"+usageLine(row);
        SetDlgItemTextW(dialog,774,text.c_str());
        EnableWindow(GetDlgItem(dialog,775),page>0);
        EnableWindow(GetDlgItem(dialog,776),report.at("more").get<bool>());
        ShowWindow(GetDlgItem(dialog,778),isGPT()?SW_SHOW:SW_HIDE);
        EnableWindow(GetDlgItem(dialog,777),summary.at("replies")!=0);
        if(smoke){
            wchar_t buffer[512]{};
            GetDlgItemTextW(dialog,774,buffer,512);
            smokeUsage=Wide(buffer).find(L"15 tokens")!=Wide::npos && Wide(buffer).find(L"another-model")!=Wide::npos;
            PostMessageW(dialog,WM_COMMAND,IDOK,0);
        }
        return TRUE;
    }
    if(m!=WM_COMMAND) return FALSE;
    int id=LOWORD(wp);
    if(id==771 || id==772){
        if(HIWORD(wp)!=CBN_SELENDOK) return FALSE;
        auto selected=SendDlgItemMessageW(dialog,id,CB_GETCURSEL,0,0);
        if(selected>=0 && selected<(id==771?4:2)) EndDialog(dialog,(id==771?800:810)+selected);
        return TRUE;
    }
    if(id==778 && isGPT() && !smoke){
        if(reinterpret_cast<INT_PTR>(ShellExecuteW(dialog,L"open",L"https://chatgpt.com/settings/usage",nullptr,nullptr,SW_SHOWNORMAL))<=32)
            MessageBoxW(dialog,L"无法打开系统浏览器",L"ChatGPT",MB_ICONWARNING);
        return TRUE;
    }
    if(id==777 && MessageBoxW(dialog,L"永久清空此账号全部时段的本机统计？对话、单条回复的用量和官方账单不受影响。",
                              L"清空全部时段的统计",MB_YESNO|MB_ICONWARNING|MB_DEFBUTTON2)!=IDYES) return TRUE;
    if(id==IDCANCEL || id==IDOK || (id>=775 && id<=777)){EndDialog(dialog,id);return TRUE;}
    return FALSE;
}
void showUsage(const Json& report){
    auto choice=DialogBoxParamW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(770),win,usageDialog,(LPARAM)&report);
    int days=report.at("days").get<int>(),page=0;
    bool daily=report.at("daily").get<bool>();
    if(choice>=800 && choice<804) days=usageDays[choice-800];
    else if(choice==810 || choice==811) daily=choice==811;
    else if(choice==775 || choice==776) page=report.at("page").get<int>()+(choice==775?-1:1);
    else if(choice!=777) return;
    begin({{"op",choice==777?"clearUsage":"usage"},{"owner",state.at("owner")},{"days",days},
           {"daily",daily},{"page",page},{"confirmed",choice==777}});
}

void loadIndex(bool saved,int page=0){
    if(from(state,"owner").empty() || (!saved && state.at("turns").empty())) return;
    begin({{"op","index"},{"owner",state.at("owner")},{"chat",state.at("chat")},{"saved",saved},{"page",page}});
}
INT_PTR CALLBACK indexDialog(HWND dialog,UINT m,WPARAM wp,LPARAM lp){
    if(m==WM_INITDIALOG){
        const auto& index=*reinterpret_cast<const Json*>(lp);
        const bool saved=index.at("saved").get<bool>();
        const auto& items=index.at("items");
        const int page=index.at("page").get<int>();
        const bool global=index.contains("query");
        SetWindowTextW(dialog,global?L"全局搜索 · 所有本地账号":saved?L"消息收藏 · 当前账号":L"对话目录");
        Wide hint=items.empty()?L"暂无收藏。请在「更多…」中收藏提问或回复。":
            (saved?L"全部文件夹 · 最近收藏在前":L"按提问定位 · 最新在前");
        if(global) hint=(items.empty()?L"没有匹配的对话 · ":L"每个对话最近的匹配 · ")+previewText(from(index,"query"),24);
        hint+=L"    第 "+std::to_wstring(page+1)+L" 页";
        SetDlgItemTextW(dialog,741,hint.c_str());
        for(const auto& row:items){
            Wide label;
            if(global) label=wide(from(row,"name"))+L" · "+previewText(from(row,"title"),28)+
                (row.at("side")=="title"?L" · 标题匹配":row.at("side")=="a"?L" · 回复  ":L" · 提问  ");
            if(saved) label=(row.at("side")=="q"?L"提问 · ":L"回复 · ")+
                previewText(row.at("title").get_ref<const Text&>(),24)+L"   ";
            label+=wide(from(row,"preview"));
            SendDlgItemMessageW(dialog,742,LB_ADDSTRING,0,(LPARAM)label.c_str());
        }
        SendDlgItemMessageW(dialog,742,LB_SETHORIZONTALEXTENT,px(2200),0);
        if(!items.empty()) SendDlgItemMessageW(dialog,742,LB_SETCURSEL,0,0);
        EnableWindow(GetDlgItem(dialog,743),page>0);
        EnableWindow(GetDlgItem(dialog,744),index.at("more").get<bool>());
        EnableWindow(GetDlgItem(dialog,IDOK),!items.empty());
        if(smoke) PostMessageW(dialog,WM_COMMAND,items.empty()?IDCANCEL:IDOK,0);
        return TRUE;
    }
    if(m!=WM_COMMAND) return FALSE;
    int id=LOWORD(wp);
    if(id==IDCANCEL || id==743 || id==744){EndDialog(dialog,id);return TRUE;}
    if(id!=IDOK && !(id==742 && HIWORD(wp)==LBN_DBLCLK)) return FALSE;
    auto i=SendDlgItemMessageW(dialog,742,LB_GETCURSEL,0,0);
    if(i>=0) EndDialog(dialog,100+i);
    return TRUE;
}
void showIndex(const Json& index){
    auto choice=DialogBoxParamW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(740),win,indexDialog,(LPARAM)&index);
    if(choice==743 || choice==744){
        int page=index.at("page").get<int>()+(choice==743?-1:1);
        if(index.contains("query")) begin({{"op","globalSearch"},{"query",index.at("query")},{"page",page}});
        else loadIndex(index.at("saved").get<bool>(),page);
    }else if(choice>=100 && size_t(choice-100)<index.at("items").size()){
        const auto& row=index.at("items")[size_t(choice-100)];
        bool global=index.contains("query");
        if(global && (row.at("owner")!=state.at("owner") || row.at("chat")!=state.at("chat")) &&
           !confirmSwitch(from(row,"name"))) return;
        begin({{"op",global?"openResult":"jump"},{"owner",global?row.at("owner"):state.at("owner")},{"chat",row.at("chat")},
               {"turn",row.at("turn")},{"side",row.at("side")}});
    }
}
void turnMenu(){
    auto idx=msg(TurnList,CB_GETCURSEL);
    if(idx<0 || size_t(idx)>=state.at("turns").size()) return;
    const auto& turn=state.at("turns")[size_t(idx)];
    auto popup=CreatePopupMenu();
    AppendMenuW(popup,MF_STRING,1,L"引用回复");
    AppendMenuW(popup,MF_STRING,2,L"引用提问");
    AppendMenuW(popup,MF_STRING,3,L"复制提问");
    auto marks=from(turn,"marks");
    AppendMenuW(popup,MF_STRING,5,marks.find('a')==Text::npos?L"收藏回复":L"取消收藏回复");
    AppendMenuW(popup,MF_STRING,6,marks.find('q')==Text::npos?L"收藏提问":L"取消收藏提问");
    std::vector<const Json*> tables;
    if(turn.contains("spans")) for(const auto& run:turn.at("spans")){
        if(run[0]!="table") continue;
        auto& table=run[1];
        auto label=L"查看表格 "+std::to_wstring(tables.size()+1)+L" · "+
            std::to_wstring(table.at("rows").size()-1)+L" 行 × "+std::to_wstring(table.at("align").size())+L" 列…";
        AppendMenuW(popup,MF_STRING,200+tables.size(),label.c_str());
        tables.push_back(&table);
    }
    if(turn.contains("blocks")){
        AppendMenuW(popup,MF_SEPARATOR,0,nullptr);
        size_t i=0;
        for(auto& block:turn.at("blocks")){
            auto lang=wide(from(block,"lang"));
            auto sample=previewText(block.at("text").get_ref<const Text&>(),36);
            auto label=L"复制代码 "+std::to_wstring(i+1)+L" · "+(lang.empty()?Wide(L"代码块"):lang)+L"   "+sample;
            for(auto& ch:label) if(ch<32 || ch==L'&') ch=L' ';
            AppendMenuW(popup,MF_STRING,100+i,(L"阅读代码 "+std::to_wstring(i+1)+L"…").c_str());
            AppendMenuW(popup,MF_STRING,10+i,label.c_str());
            ++i;
        }
    }
    AppendMenuW(popup,MF_SEPARATOR,0,nullptr);
    AppendMenuW(popup,MF_STRING,4,L"删除此轮问答…");
    int choice=0;
    if(smoke){DestroyMenu(popup);choice=1;}
    else choice=media::menu(win,controls[MoreTurn],popup);
    if(choice>=200 && size_t(choice-200)<tables.size()){
        if(!conversation::Reader{*tables[size_t(choice-200)],appearance,true,false}.open(win))
            set(Status,"无法打开表格窗口");
    }else if(choice>=100 && turn.contains("blocks") && size_t(choice-100)<turn.at("blocks").size()){
        if(!conversation::Reader{turn.at("blocks")[size_t(choice-100)],appearance,false,false}.open(win))
            set(Status,"无法打开代码窗口");
    }else if(choice==1 || choice==2){
        auto cmd=pageCommand("quote");
        cmd["turn"]=turn.at("id");cmd["side"]=choice==1?"a":"q";
        cmd["text"]=value(Draft);cmd["fork"]=anchor;cmd["crlf"]=true;
        begin(cmd);
    }else if(choice==3 || (choice>=10 && turn.contains("blocks") && size_t(choice-10)<turn.at("blocks").size())){
        auto content=choice==3?from(turn,"q"):from(turn.at("blocks")[size_t(choice-10)],"text");
        set(Status,conversation::copy(win,wide(content))?(choice==3?"已复制提问":"已复制代码"):"无法访问剪贴板");
    }else if(choice==5 || choice==6){
        auto cmd=pageCommand("mark");
        Text side=choice==5?"a":"q";
        cmd["turn"]=turn.at("id");cmd["side"]=side;cmd["enabled"]=marks.find(side)==Text::npos;
        begin(cmd);
    }else if(choice==4){
        auto question=previewText(turn.at("q").get_ref<const Text&>(),100);
        Wide warning=L"删除这一轮问答？\n\n"+question+
            L"\n\n本轮收藏、所有候选版本和恢复的附件也会从本机删除。标题、草稿中的引用、其他轮次和独立分支会保留。删除后无法撤销。";
        if(!confirm(warning.c_str())) return;
        auto cmd=pageCommand("deleteTurn");
        cmd["turn"]=turn.at("id");
        begin(cmd);
    }
}
Wide editLines(const Text& body){
    Wide lines;
    for(auto c:wide(body)){
        if(c==L'\n') lines+=L'\r';
        lines+=c;
    }
    return lines;
}

struct PreferenceForm {
    Json prefs;
    int slot=0;
    bool reset=false;

    void load(HWND dialog){
        const auto& item=prefs.at("starters").at(slot);
        SetDlgItemTextW(dialog,760,wide(from(item,"title")).c_str());
        SetDlgItemTextW(dialog,762,editLines(from(item,"prompt")).c_str());
    }
    bool store(HWND dialog){
        auto read=[&](int id){
            Wide value(GetWindowTextLengthW(GetDlgItem(dialog,id))+1,0);
            value.resize(GetDlgItemTextW(dialog,id,value.data(),int(value.size())));
            value.erase(std::remove(value.begin(),value.end(),L'\r'),value.end());
            return utf8(value);
        };
        auto title=read(760),prompt=read(762);
        auto start=title.find_first_not_of(" \t\n");
        if(start!=Text::npos) title=title.substr(start,title.find_last_not_of(" \t\n")-start+1);
        if(start==Text::npos || title.size()>48 || prompt.find_first_not_of(" \t\n")==Text::npos || prompt.size()>4096){
            MessageBoxW(dialog,L"名称和内容不能为空。请检查 UTF-8 字节长度。",L"My Grok",MB_ICONWARNING);
            return false;
        }
        prefs["starters"][slot]={{"title",title},{"prompt",prompt}};
        return true;
    }
    void preview(HWND dialog){
        const char* themes[]={"system","light","dark"};
        const int sizes[]={90,100,115,130};
        auto theme=SendDlgItemMessageW(dialog,752,CB_GETCURSEL,0,0);
        auto size=SendDlgItemMessageW(dialog,754,CB_GETCURSEL,0,0);
        if(theme<0 || theme>2 || size<0 || size>3) return;
        prefs["theme"]=themes[theme];prefs["size"]=sizes[size];
        prefs["loose"]=IsDlgButtonChecked(dialog,755)==BST_CHECKED;
        auto style=conversation::Appearance::read(prefs);
        auto sample=GetDlgItem(dialog,756);
        SetWindowTextW(sample,L"");
        style.prepare(sample);
        conversation::format(sample,"plain",style);
        SendMessageW(sample,EM_REPLACESEL,FALSE,(LPARAM)L"阅读预览\r\n提问和回复将使用这个字号和行距。");
        SendMessageW(sample,EM_SETSEL,0,0);
        SendMessageW(sample,EM_SCROLLCARET,0,0);
    }
};
INT_PTR CALLBACK preferencesDialog(HWND dialog,UINT m,WPARAM wp,LPARAM lp){
    if(m==WM_INITDIALOG){
        SetWindowLongPtrW(dialog,DWLP_USER,lp);
        auto& form=*reinterpret_cast<PreferenceForm*>(lp);
        auto add=[&](int id,const wchar_t* label){SendDlgItemMessageW(dialog,id,CB_ADDSTRING,0,(LPARAM)label);};
        for(auto text:{L"跟随系统",L"浅色",L"深色"}) add(752,text);
        for(auto text:{L"90%",L"100%",L"115%",L"130%"}) add(754,text);
        for(auto text:{L"开场 1",L"开场 2",L"开场 3"}) add(758,text);
        const auto theme=from(form.prefs,"theme");
        const auto size=form.prefs.at("size").get<int>();
        SendDlgItemMessageW(dialog,752,CB_SETCURSEL,theme=="system"?0:theme=="light"?1:2,0);
        SendDlgItemMessageW(dialog,754,CB_SETCURSEL,size==90?0:size==100?1:size==115?2:3,0);
        CheckDlgButton(dialog,755,form.prefs.at("loose").get<bool>()?BST_CHECKED:BST_UNCHECKED);
        SendDlgItemMessageW(dialog,758,CB_SETCURSEL,0,0);
        SendDlgItemMessageW(dialog,760,EM_SETLIMITTEXT,48,0);
        SendDlgItemMessageW(dialog,762,EM_SETLIMITTEXT,8192,0);
        form.load(dialog);
        form.preview(dialog);
        if(smoke){
            SetDlgItemTextW(dialog,760,L"翻译");
            SetDlgItemTextW(dialog,762,L"翻译为中文：\r\n");
            SendDlgItemMessageW(dialog,752,CB_SETCURSEL,2,0);
            SendDlgItemMessageW(dialog,754,CB_SETCURSEL,2,0);
            CheckDlgButton(dialog,755,BST_CHECKED);
            PostMessageW(dialog,WM_COMMAND,IDOK,0);
        }
        return TRUE;
    }
    if(m!=WM_COMMAND) return FALSE;
    auto* form=reinterpret_cast<PreferenceForm*>(GetWindowLongPtrW(dialog,DWLP_USER));
    if(!form) return FALSE;
    int id=LOWORD(wp);
    if(id==IDCANCEL){EndDialog(dialog,IDCANCEL);return TRUE;}
    if(id==764){
        if(MessageBoxW(dialog,L"立即还原此账号的外观和三个快捷开场？草稿和对话会保留。",
                       L"My Grok",MB_YESNO|MB_ICONWARNING|MB_DEFBUTTON2)==IDYES){
            form->reset=true;
            EndDialog(dialog,IDOK);
        }
        return TRUE;
    }
    if(id==758 && HIWORD(wp)==CBN_SELCHANGE){
        auto slot=SendDlgItemMessageW(dialog,758,CB_GETCURSEL,0,0);
        if(slot>=0 && slot<3 && form->store(dialog)){
            form->slot=int(slot);
            form->load(dialog);
        }else SendDlgItemMessageW(dialog,758,CB_SETCURSEL,form->slot,0);
        return TRUE;
    }
    if(((id==752 || id==754) && HIWORD(wp)==CBN_SELCHANGE) || id==755){
        form->preview(dialog);return TRUE;
    }
    if(id!=IDOK) return FALSE;
    if(!form->store(dialog)) return TRUE;
    std::set<Text> titles;
    for(auto& item:form->prefs.at("starters")){
        if(!titles.insert(from(item,"title")).second){
            MessageBoxW(dialog,L"三个开场的名称不能相同。",L"My Grok",MB_ICONWARNING);return TRUE;
        }
    }
    form->preview(dialog);
    EndDialog(dialog,IDOK);
    return TRUE;
}

INT_PTR CALLBACK gptDialog(HWND h,UINT m,WPARAM wp,LPARAM lp){
    if(m==WM_INITDIALOG){
        SetWindowLongPtrW(h,DWLP_USER,lp);
        auto& cmd=*reinterpret_cast<Json*>(lp);
        SendDlgItemMessageW(h,861,EM_SETLIMITTEXT,96,0);
        SendDlgItemMessageW(h,862,EM_SETLIMITTEXT,320,0);
        SendDlgItemMessageW(h,863,EM_SETLIMITTEXT,512,0);
        SetDlgItemTextW(h,861,wide(from(cmd,"name")).c_str());
        SetDlgItemTextW(h,862,wide(from(cmd,"proxy")).c_str());
        bool existing=!from(cmd,"owner").empty();
        ShowWindow(GetDlgItem(h,865),existing?SW_SHOW:SW_HIDE);
        for(int id:{864,866}) ShowWindow(GetDlgItem(h,id),existing && current().value("signedIn",false)?SW_SHOW:SW_HIDE);
        if(smoke) PostMessageW(h,WM_COMMAND,867,0);
        return TRUE;
    }
    if(m!=WM_COMMAND) return FALSE;
    int id=LOWORD(wp);
    if(id==IDCANCEL){EndDialog(h,id);return TRUE;}
    if(id==862 && HIWORD(wp)==EN_CHANGE){SetDlgItemTextW(h,863,L"");return TRUE;}
    if(id==866){
        EnableWindow(GetDlgItem(h,863),IsDlgButtonChecked(h,866)!=BST_CHECKED);
        SetDlgItemTextW(h,863,L"");
        return TRUE;
    }
    if(id==864 || id==865){
        if(MessageBoxW(h,id==864?L"撤销此授权并退出？本地对话将保留。":L"退出并永久删除该账号及全部本地对话？",
                       L"ChatGPT",MB_YESNO|MB_ICONWARNING|MB_DEFBUTTON2)==IDYES) EndDialog(h,id);
        return TRUE;
    }
    if(id!=IDOK && id!=867) return FALSE;
    wchar_t name[97]{},proxy[321]{},auth[513]{};
    GetDlgItemTextW(h,861,name,97);GetDlgItemTextW(h,862,proxy,321);GetDlgItemTextW(h,863,auth,513);
    auto& cmd=*reinterpret_cast<Json*>(GetWindowLongPtrW(h,DWLP_USER));
    cmd["copyLogin"]=id==867;
    cmd["name"]=utf8(name);cmd["proxy"]=utf8(proxy);cmd["auth"]=utf8(auth);
    SecureZeroMemory(auth,sizeof(auth));
    cmd["clearAuth"]=IsDlgButtonChecked(h,866)==BST_CHECKED;
    EndDialog(h,IDOK);
    return TRUE;
}
bool editGPT(bool existing){
    stopSpeech();
    Text name="ChatGPT";
    for(int i=2;std::any_of(state["accounts"].begin(),state["accounts"].end(),
        [&](const Json& p){return from(p,"name")==name;});++i) name="ChatGPT "+std::to_string(i);
    Json cmd={{"op","loginGPT"},{"owner",existing?from(state,"owner"):""},{"consent",true},
              {"chat",existing?from(state,"chat"):""},{"name",existing?from(current(),"name"):name},
              {"proxy",existing?from(current(),"proxy"):""}};
    auto choice=DialogBoxParamW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(860),win,gptDialog,(LPARAM)&cmd);
    if(existing && (choice==864 || choice==865)) begin({{"op",choice==864?"logout":"deleteAccount"},{"owner",from(state,"owner")}});
    if(choice==IDOK && (existing || confirmSwitch(from(cmd,"name")))) begin(std::move(cmd));
    return choice==IDCANCEL;
}
INT_PTR CALLBACK localDialog(HWND h,UINT m,WPARAM wp,LPARAM lp){
    if(m==WM_INITDIALOG){
        SetWindowLongPtrW(h,DWLP_USER,lp);
        auto& cmd=*reinterpret_cast<Json*>(lp);
        SendDlgItemMessageW(h,841,EM_SETLIMITTEXT,96,0);
        SendDlgItemMessageW(h,842,EM_SETLIMITTEXT,128,0);
        SetDlgItemTextW(h,841,wide(from(cmd,"name")).c_str());
        SetDlgItemTextW(h,842,wide(from(cmd,"model")).c_str());
        ShowWindow(GetDlgItem(h,843),from(cmd,"owner").empty()?SW_HIDE:SW_SHOW);
        if(smoke) PostMessageW(h,WM_COMMAND,IDOK,0);
        return TRUE;
    }
    if(m!=WM_COMMAND) return FALSE;
    if(LOWORD(wp)==IDCANCEL){EndDialog(h,IDCANCEL);return TRUE;}
    if(LOWORD(wp)==843){
        if(MessageBoxW(h,L"删除这项配置及全部本机对话？模型文件会保留。",L"My Grok",
                       MB_YESNO|MB_ICONWARNING|MB_DEFBUTTON2)==IDYES) EndDialog(h,843);
        return TRUE;
    }
    if(LOWORD(wp)!=IDOK) return FALSE;
    wchar_t name[97]{},model[129]{};
    GetDlgItemTextW(h,841,name,97);GetDlgItemTextW(h,842,model,129);
    auto& cmd=*reinterpret_cast<Json*>(GetWindowLongPtrW(h,DWLP_USER));
    cmd["name"]=utf8(name);cmd["model"]=utf8(model);
    EndDialog(h,IDOK);
    return TRUE;
}
void editLocal(bool existing){
    stopSpeech();
    Json cmd={{"op","saveLocal"},{"owner",existing?from(state,"owner"):""},
              {"chat",existing?from(state,"chat"):""},{"name",existing?from(current(),"name"):"本机模型"},
              {"model",existing?from(current(),"model"):"local"}};
    auto choice=DialogBoxParamW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(840),win,localDialog,(LPARAM)&cmd);
    if(choice==843 && existing) begin({{"op","deleteAccount"},{"owner",from(state,"owner")}});
    if(choice==IDOK && (existing || confirmSwitch(from(cmd,"name")))) begin(std::move(cmd));
}
INT_PTR CALLBACK webLinkDialog(HWND h,UINT m,WPARAM wp,LPARAM lp){
    if(m==WM_INITDIALOG){
        SetWindowLongPtrW(h,DWLP_USER,lp);
        SendDlgItemMessageW(h,851,EM_SETLIMITTEXT,256,0);
        SetDlgItemTextW(h,851,wide(*reinterpret_cast<Text*>(lp)).c_str());
        if(smoke){
            SetDlgItemTextW(h,851,L"https://grok.com/c/00000000-0000-4000-a000-000000000000");
            PostMessageW(h,WM_COMMAND,IDOK,0);
        }
        return TRUE;
    }
    if(m!=WM_COMMAND) return FALSE;
    if(LOWORD(wp)==IDCANCEL){EndDialog(h,IDCANCEL);return TRUE;}
    if(LOWORD(wp)!=IDOK) return FALSE;
    wchar_t link[257]{};
    GetDlgItemTextW(h,851,link,257);
    *reinterpret_cast<Text*>(GetWindowLongPtrW(h,DWLP_USER))=utf8(link);
    EndDialog(h,IDOK);
    return TRUE;
}
INT_PTR CALLBACK webProfileDialog(HWND h,UINT m,WPARAM wp,LPARAM lp){
    if(m==WM_INITDIALOG){
        SetWindowLongPtrW(h,DWLP_USER,lp);
        auto& cmd=*reinterpret_cast<Json*>(lp);
        SendDlgItemMessageW(h,821,EM_SETLIMITTEXT,96,0);
        SetDlgItemTextW(h,821,wide(from(cmd,"name")).c_str());
        ShowWindow(GetDlgItem(h,822),from(cmd,"owner").empty()?SW_HIDE:SW_SHOW);
        if(smoke) PostMessageW(h,WM_COMMAND,IDOK,0);
        return TRUE;
    }
    if(m!=WM_COMMAND) return FALSE;
    if(LOWORD(wp)==IDCANCEL){EndDialog(h,IDCANCEL);return TRUE;}
    if(LOWORD(wp)==822){
        if(MessageBoxW(h,L"删除全部本地记录？官网内容不受影响。",L"My Grok",
                       MB_YESNO|MB_ICONWARNING|MB_DEFBUTTON2)==IDYES) EndDialog(h,822);
        return TRUE;
    }
    if(LOWORD(wp)!=IDOK) return FALSE;
    wchar_t name[97]{};
    GetDlgItemTextW(h,821,name,97);
    auto& cmd=*reinterpret_cast<Json*>(GetWindowLongPtrW(h,DWLP_USER));
    cmd["name"]=utf8(name);
    EndDialog(h,IDOK);
    return TRUE;
}
void editWeb(bool existing){
    stopSpeech();
    Json cmd={{"op","saveWeb"},{"owner",existing?from(state,"owner"):""},
              {"chat",existing?from(state,"chat"):""},{"name",existing?from(current(),"name"):"Grok 官网"}};
    auto choice=DialogBoxParamW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(820),win,webProfileDialog,(LPARAM)&cmd);
    if(choice==822 && existing) begin({{"op","deleteAccount"},{"owner",from(state,"owner")}});
    if(choice==IDOK && (existing || confirmSwitch(from(cmd,"name")))) begin(std::move(cmd));
}
INT_PTR CALLBACK answerDialog(HWND h,UINT m,WPARAM wp,LPARAM){
    if(m==WM_INITDIALOG){
        SetDlgItemTextW(h,831,previewText(value(Draft),160).c_str());
        SendDlgItemMessageW(h,832,EM_SETLIMITTEXT,1024*1024,0);
        SetDlgItemTextW(h,832,wide(manualAnswer).c_str());
        if(smoke){
            SetDlgItemTextW(h,832,L"官网回答 **example**");
            PostMessageW(h,WM_COMMAND,IDOK,0);
        }
        return TRUE;
    }
    if(m!=WM_COMMAND || (LOWORD(wp)!=IDOK && LOWORD(wp)!=IDCANCEL)) return FALSE;
    Wide body(GetWindowTextLengthW(GetDlgItem(h,832))+1,0);
    body.resize(GetDlgItemTextW(h,832,body.data(),int(body.size())));
    auto reply=utf8(body);
    if(reply.size()>1024*1024 || (!body.empty() && reply.empty())){
        if(LOWORD(wp)==IDCANCEL && MessageBoxW(h,L"回复不能保存为草稿。放弃本次编辑？",L"My Grok",
                MB_YESNO|MB_ICONWARNING|MB_DEFBUTTON2)==IDYES) EndDialog(h,IDCANCEL);
        else MessageBoxW(h,L"回复不能超过 1 MiB，请缩短后再保存。",L"My Grok",MB_ICONWARNING);
        return TRUE;
    }
    if(LOWORD(wp)==IDOK && value(Draft).find_first_not_of(" \r\n\t")==Text::npos){
        MessageBoxW(h,L"请返回补充提问后再保存问答。",L"My Grok",MB_ICONINFORMATION);
        return TRUE;
    }
    if(reply!=manualAnswer){
        manualAnswer=std::move(reply);
        draftChanged();
        set(Send,manualAnswer.empty()?"记回复":"续写回复");
    }
    if(LOWORD(wp)==IDOK && manualAnswer.find_first_not_of(" \r\n\t")==Text::npos){
        SetFocus(GetDlgItem(h,832));return TRUE;
    }
    EndDialog(h,LOWORD(wp));
    return TRUE;
}
void action(int id,int code){
    if(busy){
        if(id==CopyLink && operation=="loginGPT" && !stop && !loginLink.empty()){
            set(Status,conversation::copy(win,wide(loginLink),true)?
                "已复制授权链接，请在五分钟内粘贴到本机浏览器完成授权。请勿转发。":"无法访问剪贴板，请重试复制授权链接");
            return;
        }
        if(id==SearchButton && operation=="globalSearch"){stop=true;set(Status,"正在停止搜索…");return;}
        if((id==SyncHistory && operation=="syncHistory") || (id==Dav && operation=="dav")){stop=true;set(Status,"正在取消同步…");return;}
        if(id==Follow && operation=="send"){followStream(!following);return;}
        if((id==Send && (operation=="send" || operation=="loginGPT")) || (id==Fetch && operation=="probe") || (id==ModelList && operation=="models")){stop=true;set(Status,"正在停止…");}
        return;
    }
    auto owner=from(state,"owner"),chat=from(state,"chat");
    int page=state.at("page").get<int>();
    switch(id){
    case Draft:
        if(code==EN_CHANGE) draftChanged();
        break;
    case Explain:case Polish:case Plan:{
        if(!from(state,"chat").empty() || !current().value("ready",false) ||
           !attachments.empty() || GetWindowTextLengthW(controls[Draft]) || !state.contains("starters")) break;
        const auto& choices=state.at("starters");
        if(choices.size()!=3) break;
        SetWindowTextW(controls[Draft],editLines(from(choices[id-Explain],"prompt")).c_str());
        msg(Draft,EM_SETSEL,-1,-1);
        draftChanged();
        SetFocus(controls[Draft]);
        break;
    }
    case TurnList:
        if(code==CBN_SELCHANGE) layout();
        break;
    case Versions:{
        auto row=msg(TurnList,CB_GETCURSEL);
        if(row<0 || size_t(row)>=state["turns"].size() || !anchor.empty()) break;
        auto& turn=state["turns"][size_t(row)];
        if(!turn.contains("versions")) break;
        stopSpeech();
        HMENU popup=CreatePopupMenu();
        std::vector<Json> choices;
        for(auto side:{"q","a"}){
            if(!turn["versions"].contains(side)) continue;
            const auto& v=turn["versions"][side];
            int pos=v["selected"],count=v["count"];
            Wide label=side[0]=='q'?L"提问":L"回复";
            label+=L" "+std::to_wstring(pos+1)+L" / "+std::to_wstring(count);
            AppendMenuW(popup,MF_GRAYED,0,label.c_str());
            auto cmd=pageCommand("version");
            cmd["turn"]=turn["id"];cmd["side"]=side;
            if(count>1) for(int step:{-1,1}){
                cmd["index"]=pos+step;
                choices.push_back(cmd);
                AppendMenuW(popup,MF_STRING|((pos+step<0 || pos+step>=count)?MF_GRAYED:0),
                            choices.size(),step<0?L"上一版":L"下一版");
            }
            if(!v.contains("files")) continue;
            int n=0;
            for(const auto& file:v["files"]){
                cmd["op"]="attachment";cmd["index"]=pos;cmd["file"]=n++;
                cmd["name"]=file["name"];
                choices.push_back(cmd);
                bool available=file.at("available").get<bool>();
                auto name=wide(from(file,"name"));
                for(auto& c:name) if(c==L'&') c=L'＆';
                if(available && media::canPreview(name)){
                    choices.back()["op"]="preview";
                    AppendMenuW(popup,MF_STRING,choices.size(),(L"预览 · "+name).c_str());
                    choices.push_back(cmd);
                }
                auto text=(available?L"另存 · ":L"仅名称 · ")+name;
                AppendMenuW(popup,MF_STRING|(available?0:MF_GRAYED),choices.size(),text.c_str());
            }
        }
        auto chosen=media::menu(win,controls[Versions],popup);
        if(chosen<1 || size_t(chosen)>choices.size()) break;
        auto& cmd=choices[size_t(chosen-1)];
        if(cmd["op"]=="version" || cmd["op"]=="preview") begin(cmd);
        else {
            auto file=chooseAttachment(from(cmd,"name"));
            if(!file.empty()) begin(cmd,file);
        }
        break;
    }
    case Attach:{
        stopSpeech();
        auto selection=media::pick(win,controls[Attach],attachments);
        mediaLabels();
        if(selection.preview>=0) begin({{"op","preview"},{"picked",selection.preview}});
        else if(!selection.paths.empty()) begin({{"op","pick"}},{},std::move(selection.paths));
        else set(Status,attachments.empty()?"未选择附件":"点击附件可预览或移除。每次最多 4 个，共 8 MiB。");
        break;
    }
    case ToolsButton:media::toolMenu(win,controls[ToolsButton],enabledTools);mediaLabels();break;
    case Dictate:
        if(speech.listening()){stopSpeech();set(Status,"听写已停止");break;}
        stopSpeech();
        if(speech.dictate(win)){
            set(Dictate,"停止听写");set(Status,"正在听写，识别结果只填入草稿。60 秒后自动停止。");SetTimer(win,3,60000,nullptr);
        }else {SetFocus(controls[Draft]);set(Status,"无法启动系统听写。请检查语音包与麦克风权限，或使用 Win + H");}
        break;
    case ReadAloud:{
        if(speech.speaking()){stopSpeech();break;}
        auto idx=msg(TurnList,CB_GETCURSEL);
        if(idx<0 || size_t(idx)>=state["turns"].size()) break;
        stopSpeech();
        if(speech.speak(wide(from(state["turns"][size_t(idx)],"a")))){
            set(ReadAloud,"停止朗读");SetTimer(win,2,300,nullptr);
        }else set(Status,"无法朗读，请检查 Windows 语音包");
        break;
    }
    case UsageButton:
        if(!owner.empty() && !isWeb() && !isLocal()) begin({{"op","usage"},{"owner",owner}});
        break;
    case Bookmarks:case Outline:loadIndex(id==Bookmarks);break;
    case MoreTurn:turnMenu();break;
    case FindMessage:findMessage(id);break;
    case CloseFind:case Earlier:case Latest:{
        if(id!=CloseFind && state.contains("match")){findMessage(id);break;}
        if(id!=CloseFind && state.at("turns").empty()) break;
        auto cmd=pageCommand("view");
        cmd["before"]=id==Earlier?from(state["turns"][0],"id"):"";
        begin(std::move(cmd));
        break;
    }
    case SearchButton:case HistoryFilter:{
        if(id==HistoryFilter && code!=CBN_SELCHANGE) break;
        auto scope=msg(HistoryFilter,CB_GETCURSEL);
        if(owner.empty() || scope<0 || size_t(scope)>=std::size(historyScopes)) break;
        auto cmd=pageCommand("view");
        cmd["search"]=value(SearchText);
        cmd["historyFilter"]=historyScopes[scope].key;
        cmd["page"]=0;
        begin(std::move(cmd));
        break;
    }
    case RenameTitle:begin({{"op","rename"},{"owner",owner},{"chat",chat},{"title",value(ChatTitle)}});break;
    case ModelList:begin({{"op","models"},{"owner",owner}});break;
    case ActiveModel:
        if(code==CBN_EDITCHANGE && !refreshing){
            auto input=value(ActiveModel);
            auto selection=msg(ActiveModel,CB_GETEDITSEL);
            populateModels(input,true);
            msg(ActiveModel,CB_SHOWDROPDOWN,TRUE);
            msg(ActiveModel,CB_SETEDITSEL,0,selection);
        }
        if(code==CBN_SELCHANGE){
            int item=int(msg(ActiveModel,CB_GETCURSEL));
            if(item>=0){
                Wide label(size_t(msg(ActiveModel,CB_GETLBTEXTLEN,item))+1,0);
                msg(ActiveModel,CB_GETLBTEXT,item,(LPARAM)label.data());
                label.resize(wcslen(label.c_str()));
                set(Favorite,starred(modelSlug(utf8(label)))?"取消收藏":"收藏");
            }
        }
        break;
    case SwitchModel:begin({{"op","switchModel"},{"owner",owner},{"chat",chat},{"model",modelSlug(value(ActiveModel))}});break;
    case Favorite:begin({{"op","favorite"},{"owner",owner},{"chat",chat},{"model",modelSlug(value(ActiveModel))},
                         {"enabled",!starred(modelSlug(value(ActiveModel)))}});break;
    case CopyTurn:case EditTurn:case Regenerate:{
        auto index=msg(TurnList,CB_GETCURSEL);
        if(index<0 || size_t(index)>=state["turns"].size()) break;
        auto& turn=state["turns"][size_t(index)];
        if(id==CopyTurn){
            set(Status,conversation::copy(win,wide(from(turn,"a")))?"已复制原始回复":"无法访问剪贴板");
            break;
        }
        if(!current().value("ready",false)){set(Status,isGPT()?"请编辑账号登录 ChatGPT":"请先为当前账号填写密钥");break;}
        if(anchor.empty()) beforeEdit=value(Draft);
        anchor=from(turn,"id");
        set(Draft,from(turn,"q"));draftChanged();set(Send,"发分支");layout();SetFocus(controls[Draft]);
        set(Status,"发送将创建新分支，原对话保留。点击「取消」可恢复草稿");
        if((turn.contains("info") && turn["info"].contains("files")) ||
           (turn.contains("versions") && turn["versions"].contains("q") && turn["versions"]["q"].contains("files")))
            set(Status,"附件不会自动重发，请重新选择所需文件后发送");
        else if(id==Regenerate && attachments.empty() && enabledTools.empty()) action(Send,BN_CLICKED);
        break;
    }
    case CancelFork:
        anchor.clear();set(Draft,beforeEdit);beforeEdit.clear();draftChanged();set(Send,"发送");layout();set(Status,"已恢复原草稿");break;
    case Add:{
        HMENU popup=CreatePopupMenu();
        AppendMenuW(popup,MF_STRING,1,L"添加 API 账号…");
        AppendMenuW(popup,MF_STRING,2,L"官网模式 · 无需 API Key…");
        AppendMenuW(popup,MF_STRING,4,L"Continue with ChatGPT…");
        AppendMenuW(popup,MF_STRING,3,L"本机模型 · llama.cpp…");
        RECT r{};GetWindowRect(controls[Add],&r);
        auto choice=TrackPopupMenu(popup,TPM_RETURNCMD|TPM_NONOTIFY,r.left,r.bottom,0,win,nullptr);
        DestroyMenu(popup);
        if(choice==1) editor(false);
        if(choice==2) editWeb(false);
        if(choice==3) editLocal(false);
        if(choice==4) editGPT(false);
        break;
    }
    case CopyLink:{
        if(!isWeb()) break;
        auto link=from(state,"webLink");
        set(Status,conversation::copy(win,wide(link.empty()?"https://grok.com/":link),true)?
            "已复制官网链接，请粘贴到所选浏览器。":"无法访问剪贴板");
        break;
    }
    case WebOpen:{
        if(owner.empty()){editWeb(false);break;}
        if(!isWeb() || smoke) break;
        auto question=value(Draft);
        if(!question.empty() && !conversation::copy(win,wide(question))){
            set(Status,"无法复制提问，请手动复制。");break;
        }
        saveWhenIdle();
        auto link=from(state,"webLink");
        auto target=wide(link.empty()?"https://grok.com/":link);
        auto result=ShellExecuteW(win,L"open",target.c_str(),nullptr,nullptr,SW_SHOWNORMAL);
        if(reinterpret_cast<INT_PTR>(result)<=32) set(Status,"无法打开浏览器，请手动访问 https://grok.com/。");
        else set(Status,question.empty()?"已打开官网":"提问已复制，请在官网粘贴并发送。");
        break;
    }
    case Edit:if(isGPT()) editGPT(true);else if(isWeb()) editWeb(true);else if(isLocal()) editLocal(true);else editor(true);break;
    case Back:settings=false;set(Key,"");set(Auth,"");msg(ClearAuth,BM_SETCHECK,BST_UNCHECKED);render();set(Status,"");break;
    case Fetch:case Save:{
        if(value(Key).empty() && (editing.empty() || !current().value("ready",false))){set(Status,"请填写 API Key");return;}
        Json cmd={{"op",id==Fetch?"probe":"save"},{"owner",editing},{"key",value(Key)},{"proxy",value(Proxy)},
                  {"auth",value(Auth)},{"clearAuth",msg(ClearAuth,BM_GETCHECK)==BST_CHECKED}};
        if(id==Save){
            if(editing.empty() && !confirmSwitch(value(Name))) break;
            cmd["name"]=value(Name);cmd["model"]=value(Model);
            if(!editing.empty()) cmd["chat"]=chat;
        }
        begin(std::move(cmd));break;
    }
    case Route:
        if(settings && code==CBN_SELCHANGE){
            auto index=msg(Route,CB_GETCURSEL);
            auto proxy=value(Proxy);
            auto pos=proxy.find("://");
            auto host=pos==Text::npos?proxy:proxy.substr(pos+3);
            auto next=index==0?Text{}:(index==1?"http://":"socks5h://")+host;
            if(next!=proxy) set(Proxy,next);
            if(index>0){SetFocus(controls[Proxy]);msg(Proxy,EM_SETSEL,-1,-1);}
        }
        break;
    case Proxy:case Key:case Auth:case ClearAuth:
        if(!settings || code!=(id==ClearAuth?BN_CLICKED:EN_CHANGE)) break;
        if(id==Proxy){
            syncRoute();
            msg(ClearAuth,BM_SETCHECK,BST_UNCHECKED);
            if(GetWindowTextLengthW(controls[Auth])) set(Auth,"");
        }
        if(id==ClearAuth && msg(ClearAuth,BM_GETCHECK)==BST_CHECKED) set(Auth,"");
        if(id==Auth && GetWindowTextLengthW(controls[Auth])) msg(ClearAuth,BM_SETCHECK,BST_UNCHECKED);
        clearPreviewModels();
        set(Status,"连接设置已更改，可重新测试。测试不会保存设置。");
        if(id==Key || id==Proxy) updateConnectionButtons();
        break;
    case Logout:
        if(!editing.empty() && confirm(L"清除此账号的 API Key 和代理认证？本地对话将保留。"))
            begin({{"op","logout"},{"owner",editing}});
        break;
    case Remove:
        if(confirm(L"永久删除此账号、用量统计及全部本地对话？")) begin({{"op","deleteAccount"},{"owner",editing}});
        break;
    case SyncHistory:{
        if(!isGPT() || smoke) break;
        auto prompt=wide("同步到「"+from(current(),"name")+"」？请核对来源账号。\n\n在 ChatGPT 设置 → 数据控制中导出数据，选择 ZIP 或对话 JSON。仅向本机追加当前分支的文字问答，重复内容跳过，冲突另存。\n\n文件不会上传。本地历史未加密，续聊时将发送所选上下文。");
        if(!confirm(prompt.c_str())) break;
        auto file=choose(false,false,true);
        if(!file.empty()) begin({{"op","syncHistory"},{"owner",owner},{"chat",chat}},file);
        break;
    }
    case Dav:{
        Json cmd;
        if(DialogBoxParamW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(870),win,davDialog,(LPARAM)&cmd)==IDOK)
            begin(std::move(cmd));
        break;
    }
    case Import:{
        auto file=choose(false);
        if(file.empty()) break;
        BackupPrompt prompt{false,{}};
        if(DialogBoxParamW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(500),win,passwordDialog,(LPARAM)&prompt)!=IDOK) break;
        auto source=std::make_unique<BackupSource>(std::move(file),prompt.password,prompt.originals);
        begin({{"op","reviewImport"}},{},{},std::move(source));
        break;
    }
    case Export:{
        int scope=1;
        {
            HMENU choices=CreatePopupMenu();
            AppendMenuW(choices,MF_STRING,5,L"仅配置 · 全部账号");
            AppendMenuW(choices,MF_STRING,1,L"全部账号与对话");
            AppendMenuW(choices,MF_STRING,2,L"当前账号");
            AppendMenuW(choices,MF_STRING|(state.at("chats").empty()?MF_GRAYED:0),6,L"选择本页对话…\tCtrl+Shift+O");
            if(!chat.empty()){
                AppendMenuW(choices,MF_STRING,3,L"当前对话备份");
                AppendMenuW(choices,MF_STRING,4,L"当前对话 · Markdown 明文");
            }
            RECT r{};GetWindowRect(controls[Export],&r);
            scope=TrackPopupMenu(choices,TPM_RETURNCMD|TPM_NONOTIFY,r.left,r.bottom,0,win,nullptr);
            DestroyMenu(choices);
            if(!scope) break;
        }
        if(scope==6){organizeHistory();break;}
        if(scope==4){
            if(!confirm(L"导出全部轮次的标题与问答原文？Markdown 文件未加密，无法用于恢复。")) break;
            auto file=choose(true,true);
            if(!file.empty()) begin({{"op","transcript"},{"owner",owner},{"chat",chat}},file);
            break;
        }
        BackupPrompt prompt{true,{},false,scope==5};
        if(DialogBoxParamW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(500),win,passwordDialog,(LPARAM)&prompt)!=IDOK) break;
        auto file=choose(true);
        if(!file.empty()) begin({{"op","export"},{"config",scope==5},{"owner",scope>=2 && scope<5?owner:""},{"chat",scope==3?chat:""},
                                 {"password",prompt.password},{"originals",prompt.originals}},file);
        break;
    }
    case FindAccount:{
        manageAccounts();
        break;
    }
    case Accounts:
        if(code==CBN_SELENDOK) switchAccount(size_t(msg(Accounts,CB_GETCURSEL)));
        break;
    case FolderList:case ClearHistoryFilter:case Organize:{
        if(owner.empty() || !state.contains("folders")) break;
        if(id==Organize){organizeHistory();break;}
        auto cmd=organizeCommand();
        cmd["action"]="select";cmd["page"]=0;
        if(id==FolderList){
            if(code!=CBN_SELCHANGE) break;
            auto idx=msg(FolderList,CB_GETCURSEL);
            if(idx<0 || size_t(idx)>state.at("folders").size()+1) break;
            cmd["folder"]=idx==0?"":idx==1?"-":from(state.at("folders")[size_t(idx-2)],"id");
            cmd["search"]=value(SearchText);
        }else{
            cmd["folder"]="";cmd["historyFilter"]="";cmd["search"]="";
        }
        begin(std::move(cmd));
        break;
    }
    case History:
        if(code==LBN_SELCHANGE){
            int index=int(msg(History,LB_GETCURSEL));
            if(index<0 || size_t(index)>=state.at("chats").size()) break;
            const auto& next=state.at("chats").at(index);
            if(next.at("id")==chat) break;
            if((!attachments.empty() || !enabledTools.empty()) &&
               !confirm(L"切换对话将清空未发送的附件和本次工具选择，保留文字草稿。继续？")){
                renderHistory();break;
            }
            auto cmd=pageCommand("view");
            cmd["chat"]=next.at("id");cmd["before"]="";
            begin(std::move(cmd));
        } break;
    case Prev:case Next:{
        if((id==Prev && !page) || (id==Next && !state.value("more",false))) break;
        auto cmd=pageCommand("view");
        cmd["page"]=page+(id==Prev?-1:1);
        begin(std::move(cmd));
        break;
    }
    case Preferences:{
        if(owner.empty() || !state.contains("preferences")) break;
        PreferenceForm form{state.at("preferences")};
        if(DialogBoxParamW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(750),win,preferencesDialog,(LPARAM)&form)==IDOK)
            begin({{"op","preferences"},{"owner",owner},{"reset",form.reset},{"preferences",form.prefs}});
        break;
    }
    case ChatSettings:{
        if(owner.empty()) break;
        if(isWeb()){
            if(chat.empty()) break;
            Text link=from(state,"webLink");
            if(DialogBoxParamW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(850),win,webLinkDialog,(LPARAM)&link)==IDOK)
                begin({{"op","linkWeb"},{"owner",owner},{"chat",chat},{"link",link}});
            break;
        }
        auto value=state.at("context");
        if(DialogBoxParamW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(600),win,contextDialog,(LPARAM)&value)==IDOK){
            auto cmd=pageCommand("context");
            cmd.update(value);
            begin(cmd);
        }
        break;
    }
    case NewChat:{
        auto cmd=pageCommand("view");
        cmd["chat"]="";cmd["before"]="";cmd["page"]=0;
        begin(std::move(cmd));break;
    }
    case PinChat:{
        if(chat.empty()) break;
        auto cmd=organizeCommand();
        cmd["action"]="pin";cmd["enabled"]=!state.value("pinned",false);cmd["ids"]=Json::array({chat});
        begin(std::move(cmd));break;
    }
    case DeleteChat:
        if(confirm(wide("永久删除当前对话「"+from(state,"title")+"」？").c_str())) begin({{"op","deleteChat"},{"owner",owner},{"chat",chat}});
        break;
    case Send:
        stopSpeech();
        if(isWeb()){
            auto q=value(Draft);
            if(manualAnswer.empty() && q.find_first_not_of(" \r\n\t")==Text::npos){set(Status,"请先输入或粘贴提问");SetFocus(controls[Draft]);break;}
            if(DialogBoxParamW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(830),win,answerDialog,0)==IDOK)
                begin({{"op","record"},{"owner",owner},{"chat",chat},{"text",q},{"answer",manualAnswer}});
            break;
        }
        if(!current().value("ready",false)){if(isGPT()) editGPT(true);else editor(!owner.empty());break;}
        if(attachments.empty() && value(Draft).find_first_not_of(" \r\n\t")==Text::npos){SetFocus(controls[Draft]);break;}
        {
            Json names=Json::array();
            Wide prompt=L"将以下附件发送到 Grok？\n";
            for(auto& path:attachments.names){
                names.push_back(utf8(path.filename().wstring()));
                prompt+=L"\n"+path.filename().wstring();
            }
            prompt+=L"\n\n图片和文本随本次请求发送。PDF 与 Office 文档将临时上传，设定一小时过期，结束时尝试删除。历史保留附件名。";
            if(!attachments.empty() && !confirm(prompt.c_str())) break;
            begin({{"op","send"},{"owner",owner},{"chat",chat},{"text",value(Draft)},{"fork",anchor},
                   {"files",names},{"tools",enabledTools}});
        }
        break;
    }
}
void initialize(){
    dpi=int(GetDpiForWindow(win));
    create(Accounts,L"COMBOBOX",L"",CBS_DROPDOWNLIST|WS_VSCROLL|WS_TABSTOP);
    button(Add,L"添加");button(Edit,L"编辑");button(FindAccount,L"账号…");button(Preferences,L"偏好…");button(UsageButton,L"用量…");
    create(SearchText,L"EDIT",L"",WS_TABSTOP|ES_AUTOHSCROLL,true);
    msg(SearchText,EM_SETCUEBANNER,FALSE,(LPARAM)L"搜索标题或正文");
    button(SearchButton,L"搜索");
    create(FolderList,L"COMBOBOX",L"",CBS_DROPDOWNLIST|WS_VSCROLL|WS_TABSTOP);
    button(Organize,L"整理…");
    create(HistoryFilter,L"COMBOBOX",L"",CBS_DROPDOWNLIST|WS_VSCROLL|WS_TABSTOP);
    for(const auto& scope:historyScopes) msg(HistoryFilter,CB_ADDSTRING,0,(LPARAM)scope.label);
    msg(HistoryFilter,CB_SETCURSEL,0);
    button(ClearHistoryFilter,L"重置筛选");
    create(HistorySummary,L"STATIC",L"",SS_NOPREFIX|SS_ENDELLIPSIS);
    create(History,L"LISTBOX",L"",LBS_NOTIFY|LBS_NOINTEGRALHEIGHT|WS_VSCROLL|WS_HSCROLL|WS_TABSTOP,true);
    button(Prev,L"上一页");button(Next,L"下一页");button(NewChat,L"新对话");button(ChatSettings,L"默认设置");
    button(PinChat,L"置顶对话");button(DeleteChat,L"删除当前对话");button(Import,L"导入…");button(Export,L"导出…");button(Dav,L"WebDAV…");
    create(Header,L"STATIC",L"",SS_NOPREFIX);
    if(!LoadLibraryExW(L"Msftedit.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32)) throw Error{"无法加载系统文本控件"};
    create(ChatTitle,L"EDIT",L"",WS_TABSTOP|ES_AUTOHSCROLL,true);button(RenameTitle,L"改标题");
    create(ActiveModel,L"COMBOBOX",L"",CBS_DROPDOWN|CBS_AUTOHSCROLL|WS_TABSTOP|WS_VSCROLL);
    button(ModelList,L"刷新");button(SwitchModel,L"切换");button(Favorite,L"收藏");
    create(TurnList,L"COMBOBOX",L"",CBS_DROPDOWNLIST|WS_TABSTOP|WS_VSCROLL);
    button(Bookmarks,L"消息收藏");button(Outline,L"目录");button(Follow,L"暂停跟随");
    button(FindMessage,L"查找");button(CloseFind,L"回到最新");button(MoreTurn,L"更多…");
    button(Earlier,L"查看更早消息");button(Latest,L"回到最新");
    button(Attach,L"＋ 附件");button(ToolsButton,L"联网与工具");button(Dictate,L"听写");button(ReadAloud,L"朗读");button(Versions,L"版本/附件");
    button(Explain,L"");button(Polish,L"");button(Plan,L"");
    button(EditTurn,L"编辑");button(Regenerate,L"重新生成");button(CopyTurn,L"复制");button(CancelFork,L"取消");
    create(Log,MSFTEDIT_CLASS,L"",WS_TABSTOP|WS_VSCROLL|ES_MULTILINE|ES_READONLY|ES_AUTOVSCROLL,true);
    msg(Log,EM_SETLIMITTEXT,MaxLogChars);
    if(!SetWindowSubclass(controls[Log],logEvents,1,0)) throw Error{"无法初始化阅读控件"};
    create(Draft,L"EDIT",L"",WS_TABSTOP|WS_VSCROLL|ES_MULTILINE|ES_AUTOVSCROLL|ES_WANTRETURN,true);
    msg(Draft,EM_SETLIMITTEXT,65536);
    button(SyncHistory,L"同步官网历史…");
    button(WebOpen,L"官网模式 · 无需 API Key");button(CopyLink,L"复制官网链接");
    button(Send,L"发送");create(Status,L"STATIC",L"",SS_NOPREFIX);
    create(NameLabel,L"STATIC",L"账号名称");create(KeyLabel,L"STATIC",L"API Key");
    create(ProxyLabel,L"STATIC",L"代理（留空直连）    http://主机:端口 或 socks5h://主机:端口");
    create(ModelLabel,L"STATIC",L"新对话的模型 ID");
    for(int id:{Name,Key,Proxy}) create(id,L"EDIT",L"",WS_TABSTOP|ES_AUTOHSCROLL|(id==Key?ES_PASSWORD:0),true);
    create(Model,L"COMBOBOX",L"",CBS_DROPDOWN|CBS_AUTOHSCROLL|WS_TABSTOP|WS_VSCROLL);
    button(Fetch,L"测试连接并获取模型");button(Save,L"保存账号");button(Back,L"取消");button(Remove,L"删除账号");
    create(AuthLabel,L"STATIC",L"代理认证（可选）    用户名:密码，留空沿用同一代理的已保存认证");
    create(Auth,L"EDIT",L"",WS_TABSTOP|ES_AUTOHSCROLL|ES_PASSWORD,true);
    create(ClearAuth,L"BUTTON",L"清除原认证",WS_TABSTOP|BS_AUTOCHECKBOX);
    button(Logout,L"退出账号");
    create(Route,L"COMBOBOX",L"",CBS_DROPDOWNLIST|WS_TABSTOP);
    for(auto label:{L"直连",L"HTTP",L"SOCKS5"}) msg(Route,CB_ADDSTRING,0,(LPARAM)label);
    create(Hint,L"STATIC",L"使用独立计费的 Grok API Key。密钥通过 Windows DPAPI 保护，导出时会排除。\r\n切换地址或协议后请重新填写认证。认证可能明文传输，请仅使用可信代理。");
    setFont();layout();
}
LRESULT CALLBACK procedure(HWND h,UINT m,WPARAM a,LPARAM b){
    switch(m){
    case WM_CREATE:
        win=h;
        try{initialize();}catch(...){return -1;}
        return 0;
    case WM_SIZE: if(controls[Hint]) layout();return 0;
    case WM_GETMINMAXINFO: ((MINMAXINFO*)b)->ptMinTrackSize={px(730),px(630)};return 0;
    case WM_DPICHANGED:{
        dpi=HIWORD(a);setFont();auto r=(RECT*)b;
        SetWindowPos(h,nullptr,r->left,r->top,r->right-r->left,r->bottom-r->top,SWP_NOZORDER);
        return 0;
    }
    case WM_COMMAND:if(LOWORD(a)>=Accounts && LOWORD(a)<End) action(LOWORD(a),HIWORD(a));return 0;
    case media::Recognized:{
        auto text=speech.consume();
        if(!busy && !settings && !text.empty()){
            msg(Draft,EM_SETSEL,-1,-1);msg(Draft,EM_REPLACESEL,TRUE,(LPARAM)text.c_str());
        }
        return 0;
    }
    case WM_TIMER:{
        if(a==4){saveWhenIdle();return 0;}
        if(a==2){if(!speech.speaking()) stopSpeech();return 0;}
        if(a==3){stopSpeech();set(Status,"听写已停止");return 0;}
        Text text;
        Text ready;
        {std::lock_guard<std::mutex> lock(gate);text.swap(pending);ready.swap(queuedLoginLink);}
        if(!ready.empty() && busy && operation=="loginGPT" && !stop){
            loginLink=std::move(ready);
            EnableWindow(controls[CopyLink],TRUE);
            if(copyLogin) action(CopyLink,BN_CLICKED);
            else set(Status,"请在本机浏览器中完成授权，五分钟内有效。也可复制链接到其他浏览器。");
        }
        if(!text.empty()) append(text);
        return 0;
    }
    case Finished:finish();return 0;
    case WM_CLOSE:
        stopSpeech();
        if(busy || draftDirty || draftWrite.valid()){
            closing=true;
            if(busy) stop=true;
            else begin({{"op","flush"}});
            ShowWindow(h,SW_HIDE);
        }else DestroyWindow(h);
        return 0;
    case WM_DESTROY:PostQuitMessage(0);return 0;
    }
    return DefWindowProcW(h,m,a,b);
}
// Local web records exercise real SQLite history and both file writers without a network request.
bool checkHistoryOrganizer(const Wide& db){
    auto drain=[]{
        MSG message;
        while(busy && GetMessageW(&message,nullptr,0,0)>0) DispatchMessageW(&message);
    };
    if(!isWeb()) return false;
    auto owner=from(state,"owner");
    for(auto text:{"batch red","batch blue"}){
        begin({{"op","record"},{"owner",owner},{"chat",""},{"text",text},{"answer","local answer"}});
        drain();
    }
    if(state.at("turns").empty()) return false;
    auto active=from(state,"chat");
    auto filter=[&](int scope){
        msg(HistoryFilter,CB_SETCURSEL,scope);
        action(HistoryFilter,CBN_SELCHANGE);
        drain();
        return from(state,"historyFilter")==historyScopes[scope].key && from(state,"chat")==active;
    };
    set(Draft,"unsent-draft");draftChanged();
    set(SearchText,"batch");
    if(!filter(1) || state.at("chats").size()!=1 || !state.at("chats")[0].value("hasDraft",false)) return false;
    msg(FolderList,CB_SETCURSEL,1);
    action(FolderList,CBN_SELCHANGE);
    drain();
    if(from(state,"folder")!="-" || from(state,"historyFilter")!="draft" || from(state,"search")!="batch") return false;
    if(!filter(0) || state.at("chats").size()!=2 || !organizeHistory(711)) return false;
    drain();
    if(!filter(2) || state.at("chats").size()!=2 || !state.value("pinned",false)) return false;
    auto mark=[&](bool enable){
        auto cmd=pageCommand("mark");
        cmd["turn"]=state.at("turns")[0].at("id");cmd["side"]="q";cmd["enabled"]=enable;
        begin(std::move(cmd));drain();
    };
    mark(true);
    if(!filter(3) || state.at("chats").size()!=1 || !state.at("chats")[0].value("marked",false) ||
       state.at("chats")[0].value("turnCount",0)!=1) return false;
    mark(false);
    if(!state.at("chats").empty() || msg(History,LB_GETCOUNT)!=0 || !filter(2)) return false;
    for(int button:{713,714}){
        fs::path file=db+(button==713?L".selected.json":L".selected.md");
        if(!organizeHistory(button,file)) return false;
        drain();
        if(!fs::exists(file)) return false;
        auto bytes=media::read({file}).front();
        DeleteFileW(file.c_str());
        if(bytes.find("unsent-draft")!=Text::npos || bytes.find("offline question")!=Text::npos ||
           from(state,"chat")!=active || value(Draft)!="unsent-draft") return false;
        if(button==713){
            const auto backup=Json::parse(bytes);
            if(backup.at("accounts").size()!=1) return false;
            const auto& rows=backup.at("accounts")[0].at("chats");
            if(rows.size()!=2 || rows[0].at("turns")[0].at("q")!="batch blue" ||
               rows[1].at("turns")[0].at("q")!="batch red") return false;
        }else if(bytes.find("batch red")==Text::npos || bytes.find("batch blue")>=bytes.find("batch red")) return false;
    }
    if(!organizeHistory(712)) return false;
    drain();
    if(!state.at("chats").empty() || state.value("pinned",true)) return false;
    action(ClearHistoryFilter,BN_CLICKED);drain();
    return from(state,"folder").empty() && from(state,"search").empty() && from(state,"historyFilter").empty() &&
           state.at("chats").size()>=3 && from(state,"chat")==active && value(Draft)=="unsent-draft";
}
int launch(HINSTANCE instance,int show){
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    WNDCLASSW wc{};
    wc.lpfnWndProc=procedure;wc.hInstance=instance;wc.lpszClassName=L"MyGrokNative";
    wc.hCursor=LoadCursor(nullptr,IDC_ARROW);wc.hIcon=LoadIcon(nullptr,IDI_APPLICATION);
    wc.hbrBackground=GetSysColorBrush(COLOR_BTNFACE);
    if(!RegisterClassW(&wc)) return 1;
    if(!CreateWindowExW(WS_EX_CONTROLPARENT,wc.lpszClassName,wide("My Grok Native v" MYGROK_VERSION).c_str(),WS_OVERLAPPEDWINDOW,
        CW_USEDEFAULT,CW_USEDEFAULT,1040,740,nullptr,nullptr,instance,nullptr)) return 2;
    if(smoke){
        wchar_t title[128]{};
        GetWindowTextW(win,title,128);
        if(Wide(title)!=wide("My Grok Native v" MYGROK_VERSION)) return 41;
        Json davProbe;
        if(DialogBoxParamW(instance,MAKEINTRESOURCEW(870),win,davDialog,(LPARAM)&davProbe)!=IDOK ||
           from(davProbe,"action")!="check" || from(davProbe,"url")!="https://example.org/test.json") return 42;
        editor(false);
        set(Name,"中文 😃");
        if(value(Name)!="中文 😃" || protect(false,"fixture",protect(true,"fixture","example"))!="example") return 3;
        wchar_t folder[MAX_PATH]{},db[MAX_PATH]{};
        if(!GetTempPathW(MAX_PATH,folder) || !GetTempFileNameW(folder,L"mgk",0,db)) return 4;
        path=utf8(db);
        set(Key,"test-fixture");
        set(Proxy,"socks5h://127.0.0.1:8888");
        set(Auth,"temporary:fixture");
        msg(Route,CB_SETCURSEL,1);action(Route,CBN_SELCHANGE);
        if(!value(Auth).empty() || value(Proxy)!="http://127.0.0.1:8888") return 11;
        set(Auth,"test-user:proxy-fixture");
        MSG message;
        action(Fetch,BN_CLICKED);
        while(busy && GetMessageW(&message,nullptr,0,0)>0) DispatchMessageW(&message);
        if(msg(Model,CB_GETCOUNT)!=1 || !catalog.empty() || !state.at("accounts").empty()) return 12;
        set(Auth,"test-user:proxy-fixture");
        if(msg(Model,CB_GETCOUNT)!=0) return 13;
        action(Save,BN_CLICKED);
        while(busy && GetMessageW(&message,nullptr,0,0)>0) DispatchMessageW(&message);
        bool saved=from(current(),"name")=="中文 😃" && current().value("ready",false) &&
                   from(current(),"proxy")=="http://127.0.0.1:8888" && value(Key).empty() && value(Auth).empty();
        auto verifyAuth=[&](const Text& expected){
            bool matches=false;
            auto reply=run(path,Json{{"op","models"},{"owner",state.at("owner")}}.dump(),protect,{},stop,
                [&](const Request& request,const Sink& sink,const std::atomic_bool&){
                    matches=request.models && request.proxyAuth==expected;
                    sink(R"({"data":[{"id":"fixture"}]})");
                });
            return matches && reply.contains("models");
        };
        saved=saved && verifyAuth("test-user:proxy-fixture");
        editor(true);
        msg(ClearAuth,BM_CLICK);
        action(Save,BN_CLICKED);
        while(busy && GetMessageW(&message,nullptr,0,0)>0) DispatchMessageW(&message);
        saved=saved && verifyAuth("");
        set(ActiveModel,"another-model");
        action(Favorite,BN_CLICKED);
        while(busy && GetMessageW(&message,nullptr,0,0)>0) DispatchMessageW(&message);
        saved=saved && starred("another-model");
        set(ActiveModel,"another-model");
        action(SwitchModel,BN_CLICKED);
        while(busy && GetMessageW(&message,nullptr,0,0)>0) DispatchMessageW(&message);
        saved=saved && from(current(),"model")=="another-model";
        action(ChatSettings,BN_CLICKED);
        while(busy && GetMessageW(&message,nullptr,0,0)>0) DispatchMessageW(&message);
        saved=saved && !state.value("follow",true) && state.at("context").at("rounds")==3 && from(state.at("context"),"prompt")=="简洁\n回答";
        action(Preferences,BN_CLICKED);
        while(busy && GetMessageW(&message,nullptr,0,0)>0) DispatchMessageW(&message);
        saved=saved && appearance.scale==115 && appearance.loose && value(Explain)=="翻译" &&
              state.at("preferences").at("theme")=="dark";
        action(Explain,BN_CLICKED);
        saved=saved && value(Draft)=="翻译为中文：\r\n";
        set(Draft,"");
        begin({{"op","preferences"},{"owner",state.at("owner")},{"reset",true}});
        while(busy && GetMessageW(&message,nullptr,0,0)>0) DispatchMessageW(&message);
        saved=saved && appearance.scale==100 && !appearance.loose && value(Explain)=="讲解一个概念";
        auto fixture=run(path,Json{{"op","send"},{"owner",state.at("owner")},{"text","test question"}}.dump(),
            protect,[](const Text&){},stop,[](const Request&,const Sink& sink,const std::atomic_bool&){
                sink("data: {\"type\":\"response.output_text.delta\",\"delta\":\"**test answer**\"}\n\n"
                     "data: {\"type\":\"response.completed\",\"response\":{\"usage\":{\"input_tokens\":12,\"output_tokens\":3}}}\n\n");
            });
        if(!fixture.contains("chat")) return 7;
        state=std::move(fixture);
        render();
        action(UsageButton,BN_CLICKED);
        while(busy && GetMessageW(&message,nullptr,0,0)>0) DispatchMessageW(&message);
        saved=saved && smokeUsage && state.at("turns").size()==1;
        saved=saved && value(ChatSettings)=="上下文设置" && state.at("context").at("rounds")==3;
        action(PinChat,BN_CLICKED);
        while(busy && GetMessageW(&message,nullptr,0,0)>0) DispatchMessageW(&message);
        saved=saved && state.value("pinned",false) && value(PinChat)=="取消置顶";
        action(Organize,BN_CLICKED);
        while(busy && GetMessageW(&message,nullptr,0,0)>0) DispatchMessageW(&message);
        saved=saved && state.at("folders").size()==1 && state.at("folders")[0].at("count")==1 &&
              state.at("folder")==state.at("chats")[0].at("folder") && msg(FolderList,CB_GETCURSEL)==2;
        msg(FolderList,CB_SETCURSEL,1);
        action(FolderList,CBN_SELCHANGE);
        while(busy && GetMessageW(&message,nullptr,0,0)>0) DispatchMessageW(&message);
        saved=saved && state.at("chats").empty() && state.at("turns").size()==1;
        msg(FolderList,CB_SETCURSEL,0);
        action(FolderList,CBN_SELCHANGE);
        while(busy && GetMessageW(&message,nullptr,0,0)>0) DispatchMessageW(&message);
        auto thread=state.at("chat");
        set(Draft,"原草稿 😃");
        SendMessageW(win,WM_COMMAND,MAKEWPARAM(Draft,EN_CHANGE),(LPARAM)controls[Draft]);
        saveWhenIdle();
        action(EditTurn,BN_CLICKED);
        set(Draft,"分支编辑");
        action(NewChat,BN_CLICKED);
        while(busy && GetMessageW(&message,nullptr,0,0)>0) DispatchMessageW(&message);
        saved=saved && value(Draft).empty() && value(Polish)=="润色文字" && IsWindowEnabled(controls[Polish]);
        action(Polish,BN_CLICKED);
        auto starter=value(Draft);
        action(Plan,BN_CLICKED);
        saved=saved && !starter.empty() && value(Draft)==starter;
        begin({{"op","view"},{"owner",state.at("owner")},{"chat",thread}});
        while(busy && GetMessageW(&message,nullptr,0,0)>0) DispatchMessageW(&message);
        saved=saved && value(Draft)=="分支编辑" && !anchor.empty();
        action(CancelFork,BN_CLICKED);
        saved=saved && value(Draft)=="原草稿 😃";
        action(NewChat,BN_CLICKED);
        while(busy && GetMessageW(&message,nullptr,0,0)>0) DispatchMessageW(&message);
        saved=saved && value(Draft)==starter;
        begin({{"op","view"},{"owner",state.at("owner")},{"chat",thread}});
        while(busy && GetMessageW(&message,nullptr,0,0)>0) DispatchMessageW(&message);
        saved=saved && anchor.empty() && value(Draft)=="原草稿 😃";
        Json code;
        auto parts=richText("|项目|数量|\n|---|---:|\n|茶|2|\n\n~~~cpp\nint n = 2;\n~~~",&code);
        if(parts.size()!=2 || parts[0][0]!="table" || code.size()!=1) return 10;
        saved=saved && conversation::Reader{parts[0][1],appearance,true,true}.open(win);
        saved=saved && conversation::Reader{code[0],appearance,false,true}.open(win);
        auto output=fs::path(Wide(db)+L".md");
        begin({{"op","transcript"},{"owner",state.at("owner")},{"chat",state.at("chat")}},output);
        while(busy && GetMessageW(&message,nullptr,0,0)>0) DispatchMessageW(&message);
        auto exported=media::read({output});
        DeleteFileW(output.c_str());
        saved=saved && exported[0].find("**test answer**")!=Text::npos;
        enabledTools.insert("web_search");
        auto sample=fs::path(Wide(db)+L".PNG");
        const char* png="iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAQAAAC1HAwCAAAAC0lEQVR42mNk+A8AAQUBAScY42YAAAAASUVORK5CYII=";
        DWORD length=128;
        std::vector<BYTE> image(length);
        if(!CryptStringToBinaryA(png,0,CRYPT_STRING_BASE64,image.data(),&length,nullptr,nullptr)) return 9;
        image.resize(length);
        writeBackup(sample,image);
        begin({{"op","pick"}},{},{sample});
        while(busy && GetMessageW(&message,nullptr,0,0)>0) DispatchMessageW(&message);
        DeleteFileW(sample.c_str());
        begin({{"op","preview"},{"picked",0}});
        while(busy && GetMessageW(&message,nullptr,0,0)>0) DispatchMessageW(&message);
        saved=saved && smokePicture && attachments.size()==1 && attachments.bytes.front().size()==length;
        attachments.clear();
        attachments.append({db});
        mediaLabels();
        saved=saved && value(Attach)=="附件 (1)" && value(ToolsButton)=="工具已选 1";
        if(organizeHistory(IDCANCEL) || busy || !organizeHistory(714,Wide(db)+L"\\missing.md")) return 44;
        while(busy && GetMessageW(&message,nullptr,0,0)>0) DispatchMessageW(&message);
        saved=saved && !attachments.empty() && enabledTools.count("web_search")==1 &&
              state.at("chat")==thread && value(Status).find("无法创建备份临时文件")==0;
        const auto& files=attachments.bytes;
        saved=saved && files.size()==1 && files.front().rfind("SQLite format 3",0)==0;
        begin({{"op","logout"},{"owner",state.at("owner")}});
        while(busy && GetMessageW(&message,nullptr,0,0)>0) DispatchMessageW(&message);
        saved=saved && !current().value("ready",true) && attachments.empty() && enabledTools.empty();
        auto imported=run(path,R"(IMPORT
{"format":"my-grok-native","version":1,"accounts":[{"name":"Legacy","model":"fast","proxy":"","chats":[{"title":"Test","model":"fast","turns":[{"q":"Question","a":"Current","versions":{"a":{"selected":1,"items":[{"text":"Earlier reply"},{}]}}}]}]}]})",protect,{},stop);
        if(!imported.contains("chats")) return 8;
        begin({{"op","view"},{"owner",imported["owner"]},{"chat",imported["chats"][0]["id"]}});
        while(busy && GetMessageW(&message,nullptr,0,0)>0) DispatchMessageW(&message);
        saved=saved && IsWindowEnabled(controls[Versions]) && value(Log).find("第 2 / 2 版")!=Text::npos;
        begin({{"op","version"},{"owner",state.at("owner")},{"chat",state.at("chat")},
               {"turn",state.at("turns")[0]["id"]},{"side","a"},{"index",0}});
        while(busy && GetMessageW(&message,nullptr,0,0)>0) DispatchMessageW(&message);
        saved=saved && value(Log).find("Earlier reply")!=Text::npos && msg(TurnList,CB_GETCURSEL)==0;
        action(FindMessage,BN_CLICKED);
        while(busy && GetMessageW(&message,nullptr,0,0)>0) DispatchMessageW(&message);
        saved=saved && state.contains("match") && value(Log).find("查找结果 · 回复")!=Text::npos;
        action(MoreTurn,BN_CLICKED);
        while(busy && GetMessageW(&message,nullptr,0,0)>0) DispatchMessageW(&message);
        saved=saved && value(Draft).find("> Earlier reply")!=Text::npos;
        action(CloseFind,BN_CLICKED);
        while(busy && GetMessageW(&message,nullptr,0,0)>0) DispatchMessageW(&message);
        saved=saved && !state.contains("match") && value(Draft).find("> Earlier reply")!=Text::npos;
        auto mark=pageCommand("mark");
        mark["turn"]=state.at("turns")[0].at("id");mark["side"]="a";mark["enabled"]=true;
        begin(mark);
        while(busy && GetMessageW(&message,nullptr,0,0)>0) DispatchMessageW(&message);
        saved=saved && value(Log).find("已收藏")!=Text::npos;
        for(int id:{Bookmarks,Outline}){
            action(id,BN_CLICKED);
            while(busy && GetMessageW(&message,nullptr,0,0)>0) DispatchMessageW(&message);
            saved=saved && state.contains("target") && state.at("target").at("side")==(id==Bookmarks?"a":"q") &&
                  value(Log).find("已定位")!=Text::npos && value(Draft).find("> Earlier reply")!=Text::npos;
        }
        auto deletion=pageCommand("deleteTurn");
        deletion["turn"]=state.at("turns")[0].at("id");
        begin(deletion);
        while(busy && GetMessageW(&message,nullptr,0,0)>0) DispatchMessageW(&message);
        saved=saved && state.at("turns").empty() && state.at("chat")==deletion.at("chat") &&
              !IsWindowEnabled(controls[FindMessage]) && !IsWindowEnabled(controls[MoreTurn]) &&
              value(Draft).find("> Earlier reply")!=Text::npos && value(Log).find("暂无消息")!=Text::npos;
        set(Log,"");
        append("中文回复","heading");
        operation="send";busy=true;
        msg(Log,EM_SETSEL,0,2);
        followStream(false);
        append("继续输出");
        CHARRANGE selected{};
        msg(Log,EM_EXGETSEL,0,(LPARAM)&selected);
        saved=saved && selected.cpMin==0 && selected.cpMax==2 && value(Log)=="中文回复继续输出";
        action(Follow,BN_CLICKED);
        saved=saved && following;
        busy=false;
        saved=saved && value(Log).find("中文回复")!=Text::npos;
        switchAccount(0);
        while(busy && GetMessageW(&message,nullptr,0,0)>0) DispatchMessageW(&message);
        saved=saved && from(current(),"name")=="中文 😃";
        action(FindAccount,BN_CLICKED);
        while(busy && GetMessageW(&message,nullptr,0,0)>0) DispatchMessageW(&message);
        saved=saved && from(current(),"name")=="Legacy" && run(path,R"({"op":"view"})",protect,{},stop).at("owner")==state.at("owner");
        editWeb(false);
        while(busy && GetMessageW(&message,nullptr,0,0)>0) DispatchMessageW(&message);
        saved=saved && isWeb() && accountReady(current()) && value(Send)=="记回复";
        auto webOwner=from(state,"owner");
        set(Draft,"offline question");
        manualAnswer="pending web answer";draftChanged();
        switchAccount(0);
        while(busy && GetMessageW(&message,nullptr,0,0)>0) DispatchMessageW(&message);
        saved=saved && !isWeb() && manualAnswer.empty();
        begin({{"op","activate"},{"owner",webOwner}});
        while(busy && GetMessageW(&message,nullptr,0,0)>0) DispatchMessageW(&message);
        saved=saved && manualAnswer=="pending web answer" && value(Send)=="续写回复";
        action(Send,BN_CLICKED);
        while(busy && GetMessageW(&message,nullptr,0,0)>0) DispatchMessageW(&message);
        saved=saved && isWeb() && state.at("turns").size()==1 && value(Draft).empty() &&
              value(Log).find("官网回答")!=Text::npos && manualAnswer.empty();
        action(ChatSettings,BN_CLICKED);
        while(busy && GetMessageW(&message,nullptr,0,0)>0) DispatchMessageW(&message);
        saved=saved && !from(state,"webLink").empty() && value(WebOpen)=="继续官网对话";
        action(CopyLink,BN_CLICKED);
        saved=saved && value(Status).find("已复制官网链接")==0;
        editLocal(false);
        while(busy && GetMessageW(&message,nullptr,0,0)>0) DispatchMessageW(&message);
        saved=saved && isLocal() && from(current(),"model")=="local" && value(Header)=="本机" &&
              from(state,"webLink").empty() && value(Send)=="发送";
        editGPT(false);
        while(busy && loginLink.empty() && GetMessageW(&message,nullptr,0,0)>0) DispatchMessageW(&message);
        saved=saved && busy && copyLogin && loginLink.rfind("https://auth.openai.com/api/accounts/authorize?",0)==0 &&
              loginLink.find("redirect_uri=http%3A%2F%2F127.0.0.1%3A")!=Text::npos &&
              value(Status).find("已复制授权链接")==0 && IsWindowEnabled(controls[CopyLink]);
        if(busy) action(Send,BN_CLICKED);
        while(busy && GetMessageW(&message,nullptr,0,0)>0) DispatchMessageW(&message);
        saved=saved && loginLink.empty() && isLocal() && value(Status)=="已取消登录";
        auto labels=current();
        labels["op"]="labels";labels["owner"]=state.at("owner");
        if(DialogBoxParamW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(880),win,directoryDialog,(LPARAM)&labels)!=IDOK) return 26;
        begin(std::move(labels));
        while(busy && GetMessageW(&message,nullptr,0,0)>0) DispatchMessageW(&message);
        saved=saved && current().at("pinned")==true && from(current(),"group")=="Team";
        Json groupProbe=Json::object();
        auto groupRow=DialogBoxParamW(instance,MAKEINTRESOURCEW(810),win,accountDialog,(LPARAM)&groupProbe);
        if(groupRow<=0 || state.at("accounts").at(size_t(groupRow-1)).at("id")!=state.at("owner")) return 43;
        auto batch=directoryCommand("batchProxy");
        if(DialogBoxParamW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(890),win,directoryDialog,(LPARAM)&batch)!=IDOK) return 27;
        begin(std::move(batch));
        while(busy && GetMessageW(&message,nullptr,0,0)>0) DispatchMessageW(&message);
        saved=saved && value(Status).find("代理已更新")==0;
        fs::path accountList=Wide(db)+L".csv";
        writeBackup(accountList,Text("name,type,note\r\nPackaged,web,批量导入"));
        begin(directoryCommand("previewAccounts"),accountList);
        while(busy && GetMessageW(&message,nullptr,0,0)>0) DispatchMessageW(&message);
        DeleteFileW(accountList.c_str());
        saved=saved && from(state.at("accounts").back(),"name")=="Packaged" &&
              from(state.at("accounts").back(),"note")=="批量导入";
        begin({{"op","globalSearch"},{"query","offline question"}});
        while(busy && GetMessageW(&message,nullptr,0,0)>0) DispatchMessageW(&message);
        saved=saved && isWeb() && state.contains("target") && !from(state,"webLink").empty();
        if(!checkHistoryOrganizer(db)) return 45;
        // Use the same file, dialog and two worker passes as the normal import flow.
        const auto priorCount=state.at("accounts").size();
        fs::path sampleBackup=Wide(db)+L".review.json";
        writeBackup(sampleBackup,Text(R"FILE({"format":"my-grok-native","version":1,"accounts":[
            {"name":"Legacy","model":"fast","proxy":"","chats":[]},
            {"name":"Selected only","model":"fast","proxy":"","chats":[]}]})FILE"));
        for(bool cancel:{true,false}){
            Text password;
            auto source=std::make_unique<BackupSource>(sampleBackup,password,false);
            source->cancelProbe=cancel;
            begin({{"op","reviewImport"}},{},{},std::move(source));
            while(busy && GetMessageW(&message,nullptr,0,0)>0) DispatchMessageW(&message);
            auto view=run(path,R"({"op":"view"})",protect,{},stop);
            saved=saved && !reviewedSource && view.at("accounts").size()==priorCount+(cancel?0:1);
            if(cancel) saved=saved && value(Status).find("已取消导入")==0 && isWeb();
            else saved=saved && from(current(),"name")=="Selected only" && state.at("importedAccounts").size()==1;
        }
        DeleteFileW(sampleBackup.c_str());
        auto data=run(path,R"({"op":"export"})",protect,{},stop);
        DeleteFileW(db);
        DestroyWindow(win);DeleteObject(font);
        return saved && data.contains("backup") && data.dump().find("test-fixture")==Text::npos ? 0 : 6;
    }
    wchar_t base[MAX_PATH]{};
    if(FAILED(SHGetFolderPathW(nullptr,CSIDL_LOCAL_APPDATA|CSIDL_FLAG_CREATE,nullptr,0,base))) return 4;
    fs::path folder=fs::path(base)/L"MyGrokNative";
    fs::create_directories(folder);
    // Only one worker can rotate a refresh token in this Windows user profile.
    HANDLE instanceLock=CreateFileW((folder/L"client.lock").c_str(),GENERIC_WRITE,0,nullptr,OPEN_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(instanceLock==INVALID_HANDLE_VALUE){
        MessageBoxW(nullptr,L"无法锁定数据目录，请检查是否已打开应用。",L"My Grok",MB_ICONINFORMATION);
        return 4;
    }
    path=utf8((folder/L"chat.db").wstring());
    ShowWindow(win,show);begin({{"op","view"}});
    MSG m;
    while(GetMessageW(&m,nullptr,0,0)>0){
        if(m.message==WM_KEYDOWN && m.wParam==VK_RETURN && m.hwnd==controls[SearchText] && !busy){
            action(SearchButton,0);continue;
        }
        if(m.message==WM_KEYDOWN && m.wParam==VK_F3 && !settings && !busy){
            findMessage((GetKeyState(VK_SHIFT)&0x8000)?Latest:Earlier);
            continue;
        }
        if(m.message==WM_KEYDOWN && !settings && !busy && (GetKeyState(VK_CONTROL)&0x8000)){
            if(m.wParam=='K'){action(FindAccount,0);continue;}
            if(m.wParam=='O' && (GetKeyState(VK_SHIFT)&0x8000)){action(Organize,0);continue;}
            if(m.wParam>='1' && m.wParam<='9'){switchAccount(size_t(m.wParam-'1'));continue;}
            if(m.wParam=='U'){action(UsageButton,0);continue;}
            if(m.wParam==VK_OEM_COMMA){action(Preferences,0);continue;}
            if(m.wParam=='B'){action(Bookmarks,0);continue;}
            if(m.wParam=='J'){action(Outline,0);continue;}
            if(m.wParam=='F' && (GetKeyState(VK_SHIFT)&0x8000)){
                auto term=value(SearchText);
                if(!term.empty()) begin({{"op","globalSearch"},{"query",term}});
                else {SetFocus(controls[SearchText]);set(Status,"输入关键词，按 Ctrl + Shift + F 搜索所有账号");}
                continue;
            }
            if(m.wParam=='F'){action(FindMessage,0);continue;}
            if(m.wParam==VK_RETURN && m.hwnd==controls[Draft]){action(Send,0);continue;}
            if(m.wParam=='N'){action(NewChat,0);continue;}
        }
        if(!IsDialogMessageW(win,&m)){TranslateMessage(&m);DispatchMessageW(&m);}
    }
    if(worker.joinable()){stop=true;worker.join();}
    CloseHandle(instanceLock);
    DeleteObject(font);
    return 0;
}
}
int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,LPWSTR args,int show){
    smoke=Wide(args)==L"--self-test";
    auto com=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
    try{
        int result=launch(instance,show);
        speech.stop();
        if(SUCCEEDED(com)) CoUninitialize();
        return result;
    }
    catch(...){
        if(!smoke) MessageBoxW(nullptr,L"无法启动，请检查应用数据目录。",L"My Grok",MB_ICONERROR);
        return 5;
    }
}
