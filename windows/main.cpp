#define _WIN32_WINNT 0x0A00
#include <windows.h>
#include <commctrl.h>
#include <commdlg.h>
#include <shlobj.h>
#include <wincrypt.h>
#include "engine.hpp"
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <thread>
#include <vector>

namespace {
using namespace native;
using Wide = std::wstring;
namespace fs = std::filesystem;
enum Control {
    Accounts=100, Add, Edit, History, Prev, Next, NewChat, DeleteChat, Import, Export,
    Header, Log, Draft, Send, Status, NameLabel, Name, KeyLabel, Key, ProxyLabel, Proxy,
    ModelLabel, Model, Fetch, Save, Back, Remove, Hint, AuthLabel, Auth, ClearAuth, Logout, End
};
constexpr UINT Finished=WM_APP+1;
HWND win,controls[End]{};
HFONT font;
Json state={{"accounts",Json::array()},{"chats",Json::array()},{"turns",Json::array()},
            {"owner",""},{"chat",""},{"page",0},{"more",false}};
Text path,editing,operation;
bool settings=false,busy=false,closing=false,smoke=false;
std::thread worker;
std::atomic_bool stop{false};
std::mutex gate;
Text pending;
Json completed;
int dpi=96;
int px(int n){return MulDiv(n,dpi,96);}
Wide wide(const Text& value){
    int n=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,value.data(),int(value.size()),nullptr,0);
    Wide out(n,0);
    if(n) MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,value.data(),int(value.size()),out.data(),n);
    return out;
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
void append(const Text& s){
    Wide text;
    for(auto c:wide(s)){
        if(c==L'\n' && (text.empty() || text.back()!=L'\r')) text+=L'\r';
        text+=c;
    }
    msg(Log,EM_SETSEL,-1,-1);
    msg(Log,EM_REPLACESEL,FALSE,reinterpret_cast<LPARAM>(text.c_str()));
    msg(Log,EM_SCROLLCARET);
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
void layout(){
    RECT r{};GetClientRect(win,&r);
    int w=MulDiv(r.right,96,dpi),h=MulDiv(r.bottom,96,dpi);
    auto place=[](int id,int x,int y,int width,int height){
        MoveWindow(controls[id],px(x),px(y),px(width),px(height),TRUE);
    };
    for(int i=Accounts;i<End;++i) {
        bool show=i==Status || (settings?i>=NameLabel:i<Status);
        ShowWindow(controls[i],show?SW_SHOW:SW_HIDE);
        bool canStop=(i==Send && operation=="send") || (i==Fetch && operation=="models");
        EnableWindow(controls[i],!busy || canStop || i==Log || i==Status);
    }
    place(Status,16,h-32,w-32,26);
    if(settings){
        int x=std::max(24,(w-620)/2), width=std::min(w-48,620);
        for(int i=0;i<4;++i){
            place(NameLabel+2*i,x,24+76*i,width,24);
            place(Name+2*i,x,51+76*i,width-(i==3?156:0),i==3?280:32);
        }
        place(Fetch,x+width-148,278,148,34);
        place(AuthLabel,x,320,width,24);
        place(Auth,x,346,width-156,32);place(ClearAuth,x+width-148,346,148,32);
        place(Hint,x,391,width,68);
        place(Save,x,465,128,38);place(Back,x+138,465,100,38);
        place(Logout,x+width-266,465,128,38);place(Remove,x+width-128,465,128,38);
        EnableWindow(controls[Logout],!editing.empty() && !busy);
        EnableWindow(controls[Remove],!editing.empty() && !busy);
        EnableWindow(controls[Fetch],!editing.empty() && (!busy || operation=="models"));
    } else {
        int side=248,x=side+26;
        place(Accounts,14,16,side,320);
        place(Add,14,55,120,34);place(Edit,142,55,120,34);
        place(NewChat,14,101,side,36);
        place(History,14,147,side,h-321);
        place(Prev,14,h-166,120,32);place(Next,142,h-166,120,32);
        place(DeleteChat,14,h-128,side,32);
        place(Import,14,h-82,120,34);place(Export,142,h-82,120,34);
        place(Header,x,18,w-x-16,28);
        place(Log,x,55,w-x-16,h-205);
        place(Draft,x,h-138,w-x-120,90);place(Send,w-108,h-138,92,90);
        bool any=!from(state,"owner").empty();
        for(int id:{Edit,NewChat,Export,Draft}) EnableWindow(controls[id],!busy && any);
        EnableWindow(controls[Send],any && (!busy || operation=="send"));
        EnableWindow(controls[DeleteChat],!busy && !from(state,"chat").empty());
        EnableWindow(controls[Prev],!busy && state.at("page").get<int>()>0);
        EnableWindow(controls[Next],!busy && state.at("more").get<bool>());
    }
}
const Json& current(){
    for(auto& p:state.at("accounts")) if(p.at("id")==state.at("owner")) return p;
    static const Json none=Json::object();
    return none;
}
void render(){
    msg(Accounts,CB_RESETCONTENT);msg(History,LB_RESETCONTENT);
    for(auto& p:state.at("accounts")){
        auto name=wide(from(p,"name")+(p.value("ready",false)?"":" · 待填密钥"));
        auto idx=msg(Accounts,CB_ADDSTRING,0,(LPARAM)name.c_str());
        if(p.at("id")==state.at("owner")) msg(Accounts,CB_SETCURSEL,idx);
    }
    for(auto& c:state.at("chats")){
        auto title=wide(from(c,"title"));
        auto idx=msg(History,LB_ADDSTRING,0,(LPARAM)title.c_str());
        if(c.at("id")==state.at("chat")) msg(History,LB_SETCURSEL,idx);
    }
    set(Log,"");
    auto& p=current();
    Text model=from(state,"model");
    if(model.empty()) model=from(p,"model");
    set(Header,p.empty()?"My Grok Native":model+(from(p,"proxy").empty()?"   ·   直连":"   ·   独立代理"));
    if(p.empty()) append("欢迎使用 My Grok\n\n选择「添加账号」，使用自己的 Grok API Key 开始对话，也可以导入已有备份。\n\nAPI 独立计费。");
    else if(state.at("turns").empty()) append(p.value("ready",false)?"新对话将绑定当前账号和模型。":"请编辑账号，核对代理并填写 API Key。");
    for(auto& t:state.at("turns")) append("我\r\n"+from(t,"q")+"\r\n\r\nGrok\r\n"+from(t,"a")+"\r\n\r\n");
    layout();
}
void editor(bool existing){
    settings=true;
    Json p=existing?current():Json::object();
    editing=from(p,"id");
    set(Name,from(p,"name"));set(Key,"");set(Auth,"");msg(ClearAuth,BM_SETCHECK,BST_UNCHECKED);set(Proxy,from(p,"proxy"));
    msg(Model,CB_RESETCONTENT);set(Model,p.value("model","grok-4.7"));
    set(KeyLabel,p.value("ready",false)?"API Key（留空保留已保存的密钥）":"API Key");
    set(Status,"模型列表使用已保存的密钥及代理获取");
    layout();SetFocus(controls[Name]);
}
fs::path choose(bool save){
    wchar_t buf[32768]=L"my-grok.json";
    OPENFILENAMEW dialog{sizeof(dialog)};
    dialog.hwndOwner=win;dialog.lpstrFilter=L"JSON 文件\0*.json\0\0";dialog.lpstrFile=buf;
    dialog.nMaxFile=32768;dialog.lpstrDefExt=L"json";
    dialog.Flags=OFN_NOCHANGEDIR|OFN_PATHMUSTEXIST|(save?OFN_OVERWRITEPROMPT:OFN_FILEMUSTEXIST);
    return (save?GetSaveFileNameW(&dialog):GetOpenFileNameW(&dialog))?fs::path(buf):fs::path{};
}
void writeBackup(const fs::path& file,const std::string& contents){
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
void begin(Json cmd,fs::path file={}){
    if(busy) return;
    operation=from(cmd,"op");busy=true;stop=false;pending.clear();
    if(operation=="send"){
        set(Send,"停止");
        if(state.at("turns").empty()) set(Log,"");
        append("我\r\n"+from(cmd,"text")+"\r\n\r\nGrok\r\n");
    }
    if(operation=="models") set(Fetch,"停止");
    set(Status,"正在处理…");layout();
    SetTimer(win,1,65,nullptr);
    worker=std::thread([cmd=std::move(cmd),file]{
        try{
            Text raw=cmd.dump();
            if(operation=="import"){
                if(fs::file_size(file)>MaxFile) throw Error{"文件超过 16 MiB"};
                std::ifstream input(file,std::ios::binary);
                Text bytes(MaxFile+1,'\0');
                input.read(bytes.data(),std::streamsize(bytes.size()));
                if(!input.eof() || input.bad()) throw Error{"无法读取备份"};
                bytes.resize(size_t(input.gcount()));
                raw="IMPORT\n"+bytes;
            }
            completed=run(path,raw,protect,[](const Text& s){std::lock_guard<std::mutex> lock(gate);pending+=s;},stop);
            if(operation=="export" && completed.contains("backup")) writeBackup(file,completed.at("backup").dump());
        }catch(const Error& ex){completed={{"error",ex.message}};}
         catch(...){completed={{"error","无法完成操作，请检查文件和权限"}};}
        PostMessageW(win,Finished,0,0);
    });
}
void finish(){
    worker.join();busy=false;KillTimer(win,1);
    if(closing){DestroyWindow(win);return;}
    set(Send,"发送");set(Fetch,"获取模型");
    if(completed.contains("error")){
        if(!settings) render();
        set(Status,from(completed,"error"));
    }else if(operation=="models"){
        auto previous=value(Model);msg(Model,CB_RESETCONTENT);
        for(auto& id:completed.at("models")) msg(Model,CB_ADDSTRING,0,(LPARAM)wide(id.get<Text>()).c_str());
        set(Model,previous);set(Status,"已加载模型，请从下拉列表选择");
    }else if(operation=="export") set(Status,"备份已保存，不含 API Key");
    else{
        if(operation=="send" || completed.at("owner")!=state.at("owner") || completed.at("chat")!=state.at("chat")) set(Draft,"");
        state=std::move(completed);settings=false;set(Key,"");set(Auth,"");msg(ClearAuth,BM_SETCHECK,BST_UNCHECKED);render();
        set(Status,operation=="import"?"已追加导入，请核对代理并补填 API Key":"Ctrl + Enter 发送   ·   Ctrl + N 新对话   ·   仅显示最近 50 轮");
        SetFocus(controls[Draft]);
    }
    completed.clear();layout();
    if(operation=="models" && settings) msg(Model,CB_SHOWDROPDOWN,TRUE);
}
bool confirm(const wchar_t* text){
    return MessageBoxW(win,text,L"My Grok",MB_ICONWARNING|MB_YESNO|MB_DEFBUTTON2)==IDYES;
}
void action(int id,int code){
    if(busy){
        if((id==Send && operation=="send") || (id==Fetch && operation=="models")){stop=true;set(Status,"正在停止…");}
        return;
    }
    auto owner=from(state,"owner"),chat=from(state,"chat");
    int page=state.at("page").get<int>();
    switch(id){
    case Add:editor(false);break;
    case Edit:editor(true);break;
    case Back:settings=false;set(Key,"");set(Auth,"");msg(ClearAuth,BM_SETCHECK,BST_UNCHECKED);render();set(Status,"");break;
    case Fetch:begin({{"op","models"},{"owner",editing}});break;
    case Save:
        if(value(Key).empty() && (editing.empty() || !current().value("ready",false))){set(Status,"请填写 API Key");return;}
        begin({{"op","save"},{"owner",editing},{"name",value(Name)},{"model",value(Model)},{"key",value(Key)},{"proxy",value(Proxy)}});break;
    case Remove:
        if(confirm(L"永久删除此账号及全部本地对话？")) begin({{"op","deleteAccount"},{"owner",editing}});
        break;
    case Import:case Export:{
        bool save=id==Export;
        if(!confirm(save?L"备份含明文对话及代理地址，不含密钥。继续保存？":L"导入会追加新账号，重名自动编号。请在补填密钥前核对代理。继续？")) break;
        auto file=choose(save);
        if(!file.empty()) begin({{"op",save?"export":"import"}},file);
        break;
    }
    case Accounts:
        if(code==CBN_SELCHANGE){
            int index=int(msg(Accounts,CB_GETCURSEL));
            if(index>=0) begin({{"op","view"},{"owner",state.at("accounts").at(index).at("id")}});
        } break;
    case History:
        if(code==LBN_SELCHANGE){
            int index=int(msg(History,LB_GETCURSEL));
            if(index>=0) begin({{"op","view"},{"owner",owner},{"chat",state.at("chats").at(index).at("id")},{"page",page}});
        } break;
    case Prev:case Next:begin({{"op","view"},{"owner",owner},{"chat",chat},{"page",page+(id==Prev?-1:1)}});break;
    case NewChat:begin({{"op","view"},{"owner",owner}});break;
    case DeleteChat:
        if(confirm(L"永久删除当前对话？")) begin({{"op","deleteChat"},{"owner",owner},{"chat",chat}});
        break;
    case Send:
        if(!current().value("ready",false)){editor(!owner.empty());break;}
        if(value(Draft).find_first_not_of(" \r\n\t")==Text::npos){SetFocus(controls[Draft]);break;}
        begin({{"op","send"},{"owner",owner},{"chat",chat},{"text",value(Draft)}});break;
    }
}
void initialize(){
    dpi=int(GetDpiForWindow(win));
    create(Accounts,L"COMBOBOX",L"",CBS_DROPDOWNLIST|WS_VSCROLL|WS_TABSTOP);
    button(Add,L"添加账号");button(Edit,L"编辑账号");
    create(History,L"LISTBOX",L"",LBS_NOTIFY|LBS_NOINTEGRALHEIGHT|WS_VSCROLL|WS_TABSTOP,true);
    button(Prev,L"上一页");button(Next,L"下一页");button(NewChat,L"新对话");
    button(DeleteChat,L"删除当前对话");button(Import,L"导入备份");button(Export,L"导出全部");
    create(Header,L"STATIC",L"",SS_NOPREFIX);
    create(Log,L"EDIT",L"",WS_TABSTOP|WS_VSCROLL|ES_MULTILINE|ES_READONLY|ES_AUTOVSCROLL,true);
    msg(Log,EM_SETLIMITTEXT,5000000);
    create(Draft,L"EDIT",L"",WS_TABSTOP|WS_VSCROLL|ES_MULTILINE|ES_AUTOVSCROLL|ES_WANTRETURN,true);
    msg(Draft,EM_SETLIMITTEXT,65536);
    button(Send,L"发送");create(Status,L"STATIC",L"",SS_NOPREFIX);
    create(NameLabel,L"STATIC",L"账号名称");create(KeyLabel,L"STATIC",L"API Key");
    create(ProxyLabel,L"STATIC",L"代理（留空直连）    http://主机:端口 或 socks5h://主机:端口");
    create(ModelLabel,L"STATIC",L"新对话的模型 ID");
    for(int id:{Name,Key,Proxy}) create(id,L"EDIT",L"",WS_TABSTOP|ES_AUTOHSCROLL|(id==Key?ES_PASSWORD:0),true);
    create(Model,L"COMBOBOX",L"",CBS_DROPDOWN|CBS_AUTOHSCROLL|WS_TABSTOP|WS_VSCROLL);
    button(Fetch,L"获取模型");button(Save,L"保存账号");button(Back,L"取消");button(Remove,L"删除账号");
    create(AuthLabel,L"STATIC",L"代理认证（可选）    用户名:密码，留空沿用同一代理的已保存认证");
    create(Auth,L"EDIT",L"",WS_TABSTOP|ES_AUTOHSCROLL|ES_PASSWORD,true);
    create(ClearAuth,L"BUTTON",L"清除原认证",WS_TABSTOP|BS_AUTOCHECKBOX);
    button(Logout,L"退出账号");
    create(Hint,L"STATIC",L"使用独立计费的 Grok API Key。密钥通过 Windows DPAPI 保护，导出时会排除。\r\n认证信息在到达代理前可能以明文传输。请仅使用可信代理。");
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
    case WM_TIMER:{
        Text text;
        {std::lock_guard<std::mutex> lock(gate);text.swap(pending);}
        if(!text.empty()) append(text);
        return 0;
    }
    case Finished:finish();return 0;
    case WM_CLOSE:
        if(busy){closing=true;stop=true;ShowWindow(h,SW_HIDE);}else DestroyWindow(h);
        return 0;
    case WM_DESTROY:PostQuitMessage(0);return 0;
    }
    return DefWindowProcW(h,m,a,b);
}
int launch(HINSTANCE instance,int show){
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    WNDCLASSW wc{};
    wc.lpfnWndProc=procedure;wc.hInstance=instance;wc.lpszClassName=L"MyGrokNative";
    wc.hCursor=LoadCursor(nullptr,IDC_ARROW);wc.hIcon=LoadIcon(nullptr,IDI_APPLICATION);
    wc.hbrBackground=GetSysColorBrush(COLOR_BTNFACE);
    if(!RegisterClassW(&wc)) return 1;
    if(!CreateWindowExW(WS_EX_CONTROLPARENT,wc.lpszClassName,L"My Grok Native",WS_OVERLAPPEDWINDOW,
        CW_USEDEFAULT,CW_USEDEFAULT,1040,740,nullptr,nullptr,instance,nullptr)) return 2;
    if(smoke){
        editor(false);
        set(Name,"中文 😃");
        if(value(Name)!="中文 😃" || protect(false,"fixture",protect(true,"fixture","example"))!="example") return 3;
        wchar_t folder[MAX_PATH]{},db[MAX_PATH]{};
        if(!GetTempPathW(MAX_PATH,folder) || !GetTempFileNameW(folder,L"mgk",0,db)) return 4;
        path=utf8(db);
        set(Key,"test-fixture");
        set(Proxy,"http://127.0.0.1:8888");
        action(Save,BN_CLICKED);
        MSG message;
        while(busy && GetMessageW(&message,nullptr,0,0)>0) DispatchMessageW(&message);
        bool saved=from(current(),"name")=="中文 😃" && current().value("ready",false) &&
                   from(current(),"proxy")=="http://127.0.0.1:8888" && value(Key).empty();
        auto data=run(path,R"({"op":"export"})",protect,{},stop);
        DeleteFileW(db);
        DestroyWindow(win);DeleteObject(font);
        return saved && data.contains("backup") && data.dump().find("test-fixture")==Text::npos ? 0 : 6;
    }
    wchar_t base[MAX_PATH]{};
    if(FAILED(SHGetFolderPathW(nullptr,CSIDL_LOCAL_APPDATA|CSIDL_FLAG_CREATE,nullptr,0,base))) return 4;
    fs::path folder=fs::path(base)/L"MyGrokNative";
    fs::create_directories(folder);
    path=utf8((folder/L"chat.db").wstring());
    ShowWindow(win,show);begin({{"op","view"}});
    MSG m;
    while(GetMessageW(&m,nullptr,0,0)>0){
        if(m.message==WM_KEYDOWN && !settings && !busy && (GetKeyState(VK_CONTROL)&0x8000)){
            if(m.wParam==VK_RETURN && m.hwnd==controls[Draft]){action(Send,0);continue;}
            if(m.wParam=='N'){action(NewChat,0);continue;}
        }
        if(!IsDialogMessageW(win,&m)){TranslateMessage(&m);DispatchMessageW(&m);}
    }
    if(worker.joinable()){stop=true;worker.join();}
    DeleteObject(font);
    return 0;
}
}
int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,LPWSTR args,int show){
    smoke=Wide(args)==L"--self-test";
    try{return launch(instance,show);}
    catch(...){
        if(!smoke) MessageBoxW(nullptr,L"无法启动，请检查应用数据目录。",L"My Grok",MB_ICONERROR);
        return 5;
    }
}
