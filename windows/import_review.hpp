// Included inside the Windows client's anonymous namespace.
void wipeImportText(Text& text){
    if(!text.empty()) SecureZeroMemory(text.data(),text.size());
    text.clear();
}

struct ImportBuffer {
    Text bytes;
    ~ImportBuffer(){wipeImportText(bytes);}
};

// A single owner follows the request from the worker to the modal dialog and back.
// Neither the file nor its password is part of the chat snapshot.
struct BackupSource {
    fs::path file;
    Json options=Json::object();
    bool cancelProbe=false;

    BackupSource(fs::path selected,Text& password,bool originals):file(std::move(selected)){
        options["originals"]=originals;
        options["password"]=password;
        wipeImportText(password);
    }
    BackupSource(const BackupSource&)=delete;
    ~BackupSource(){
        if(auto secret=options.find("password");secret!=options.end())
            wipeImportText(secret->get_ref<Text&>());
    }
    Json read(bool apply) const {
        std::error_code error;
        auto length=fs::file_size(file,error);
        if(error || !length) throw Error{"无法读取备份或文件为空，请重新选择文件"};
        if(length>MaxFile) throw Error{"文件超过 16 MiB"};
        std::ifstream input(file,std::ios::binary);
        if(!input) throw Error{"无法打开备份，请检查文件权限"};
        ImportBuffer header{options.dump()},request;
        auto& raw=request.bytes;
        raw.reserve(8+header.bytes.size()+size_t(length));
        raw.append(apply?"APPLY!\n":"REVIEW\n");
        raw.append(header.bytes).push_back('\n');
        auto offset=raw.size();
        raw.resize(offset+size_t(length));
        input.read(raw.data()+offset,std::streamsize(length));
        if(!input || input.peek()!=std::char_traits<char>::eof() || input.bad())
            throw Error{"文件已变化或读取失败，请重新选择并预览"};
        return run(path,raw,protect,{},stop);
    }
};

// Written only by the preview worker, consumed after worker.join().
std::unique_ptr<BackupSource> reviewedSource;

struct ImportReview {
    const Json& report;
    const BackupSource& source;
    Json selection=Json::array();
    bool updating=false;

    const Json& items() const {return report.at("items");}
    static bool allowed(const Json& item){
        const auto action=from(item,"action");
        return action=="add" || action=="rename" || action=="merge" || action=="same";
    }
    static Wide actionLabel(const Json& item){
        const auto action=from(item,"action");
        return action=="add"?L"新增":action=="rename"?L"重名追加":
               action=="merge"?L"合并配置":action=="same"?L"无变化":L"不可导入";
    }
    static Wide typeLabel(const Json& item){
        const auto type=from(item,"type");
        return type=="web"?L"官网":type=="local"?L"本机":type=="chatgpt"?L"ChatGPT":L"API";
    }
    static Wide field(const Json& item,const char* key){
        auto it=item.find(key);
        auto text=it!=item.end() && it->is_string()?wide(it->get_ref<const Text&>()):Wide{};
        for(auto& c:text) if(c<L' ' || (c>=0x202a && c<=0x202e) || (c>=0x2066 && c<=0x2069)) c=L' ';
        return text;
    }
    void details(HWND h,int row) const {
        if(row<0 || size_t(row)>=items().size()) return;
        const auto& item=items().at(size_t(row));
        const auto previous=field(item,"previousName"),problem=field(item,"problem"),proxy=field(item,"proxy");
        Wide text=actionLabel(item)+L" · "+typeLabel(item)+L" · "+field(item,"name");
        if(!problem.empty()) text+=L"\r\n"+problem;
        if(!previous.empty() && previous!=field(item,"name")) text+=L"\r\n本机原名称："+previous;
        if(item.at("action")=="rename") text+=L"（按文件顺序追加，重名时自动加序号）";
        if(report.at("importKind")=="backup")
            text+=L"\r\n"+std::to_wstring(item.value("chats",0))+L" 个对话 · "+
                  std::to_wstring(item.value("turns",0))+L" 轮问答";
        auto model=field(item,"model");
        if(!model.empty()) text+=L"\r\n模型："+model;
        if(!proxy.empty()) text+=L"\r\n请核对代理："+proxy;
        if(item.value("hasPrompt",false)) text+=L"\r\n包含提示词，请在使用前核对内容。";
        SetDlgItemTextW(h,938,text.c_str());
        SendDlgItemMessageW(h,938,EM_SETSEL,0,0);
    }
    void update(HWND h){
        const auto list=GetDlgItem(h,931);
        selection.clear();
        size_t available=0,added=0;
        for(size_t i=0;i<items().size();++i){
            const auto& item=items()[i];
            if(!allowed(item)) continue;
            ++available;
            if(item.at("action")=="add") ++added;
            if(ListView_GetItemState(list,int(i),LVIS_STATEIMAGEMASK)==INDEXTOSTATEIMAGEMASK(2))
                selection.push_back(item.at("index"));
        }
        auto count=L"已选 "+std::to_wstring(selection.size())+L" / "+std::to_wstring(items().size());
        if(available<items().size()) count+=L" · 不可选 "+std::to_wstring(items().size()-available);
        SetDlgItemTextW(h,935,count.c_str());
        EnableWindow(GetDlgItem(h,IDOK),!selection.empty());
        EnableWindow(GetDlgItem(h,932),available>0);
        EnableWindow(GetDlgItem(h,933),available>0);
        EnableWindow(GetDlgItem(h,934),added>0);
    }
    void choose(HWND h,int button){
        auto list=GetDlgItem(h,931);
        updating=true;
        for(size_t i=0;i<items().size();++i){
            const auto& item=items()[i];
            if(!allowed(item)) continue;
            bool check=button==932 || (button==934 && item.at("action")=="add");
            ListView_SetCheckState(list,int(i),check);
        }
        updating=false;
        update(h);
    }
    void populate(HWND h){
        const bool config=report.at("importKind")=="config";
        SetWindowTextW(h,config?L"核对配置 · 按账号合并":L"核对备份 · 追加账号与对话");
        SetDlgItemTextW(h,936,source.file.filename().c_str());
        Wide notice=config?L"同 ID 账号将更新设置，保留本机对话。":L"追加所选账号与对话，重名自动加序号。";
        notice+=L"请核对来源、代理和提示词。";
        if(!config && source.options.value("originals",false)) notice+=L"恢复的附件原件将明文保存在本机。";
        if(config && (!attachments.empty() || !enabledTools.empty())) notice+=L"保留未发附件和工具选择。";
        SetDlgItemTextW(h,937,notice.c_str());
        auto list=GetDlgItem(h,931);
        updating=true;
        ListView_SetExtendedListViewStyle(list,LVS_EX_CHECKBOXES|LVS_EX_FULLROWSELECT|LVS_EX_DOUBLEBUFFER);
        RECT bounds{};GetClientRect(list,&bounds);
        int width=std::max(1,int(bounds.right)-GetSystemMetricsForDpi(SM_CXVSCROLL,GetDpiForWindow(h))-4);
        const int shares[]={45,21,17,17};
        int col=0;
        for(auto label:{L"账号",L"处理方式",L"类型",L"需核对"}){
            LVCOLUMNW column{};
            column.mask=LVCF_TEXT|LVCF_WIDTH;
            column.pszText=const_cast<wchar_t*>(label);
            column.cx=width*shares[col]/100;
            if(SendMessageW(list,LVM_INSERTCOLUMNW,col,(LPARAM)&column)<0) throw Error{"无法显示预览列"};
            ++col;
        }
        for(size_t i=0;i<items().size();++i){
            const auto& item=items()[i];
            const bool proxy=!field(item,"proxy").empty(),prompt=item.value("hasPrompt",false);
            Wide risk=proxy && prompt?L"代理、提示词":proxy?L"代理":prompt?L"提示词":L"";
            if(!allowed(item)) risk=L"查看原因";
            int column=0;
            for(auto text:{field(item,"name"),actionLabel(item),typeLabel(item),risk}){
                LVITEMW cell{};
                cell.mask=LVIF_TEXT;cell.pszText=text.data();
                cell.iItem=int(i);cell.iSubItem=column;
                auto result=SendMessageW(list,column?LVM_SETITEMW:LVM_INSERTITEMW,0,(LPARAM)&cell);
                if(column?result==FALSE:result!=int(i)) throw Error{"无法显示预览项目"};
                ++column;
            }
            if(!allowed(item)) ListView_SetItemState(list,int(i),0,LVIS_STATEIMAGEMASK);
        }
        if(!items().empty()){
            ListView_SetItemState(list,0,LVIS_SELECTED|LVIS_FOCUSED,LVIS_SELECTED|LVIS_FOCUSED);
            details(h,0);
        }else SetDlgItemTextW(h,938,L"没有可供导入的账号。");
        choose(h,932);
    }
    static INT_PTR CALLBACK procedure(HWND h,UINT m,WPARAM wp,LPARAM lp){
        if(m==WM_INITDIALOG) SetWindowLongPtrW(h,DWLP_USER,lp);
        auto self=reinterpret_cast<ImportReview*>(GetWindowLongPtrW(h,DWLP_USER));
        if(!self) return FALSE;
        try{
            if(m==WM_INITDIALOG){
                self->populate(h);
                if(smoke){
                    SendMessageW(h,WM_COMMAND,933,0);
                    bool ok=self->selection.empty() && !IsWindowEnabled(GetDlgItem(h,IDOK));
                    ListView_SetCheckState(GetDlgItem(h,931),0,TRUE);
                    ok=ok && self->selection==Json::array({0});
                    SendMessageW(h,WM_COMMAND,932,0);
                    ok=ok && self->selection.size()==2 && GetWindowTextLengthW(GetDlgItem(h,938))>0;
                    SendMessageW(h,WM_COMMAND,934,0);
                    ok=ok && self->selection==Json::array({1}) && IsWindowEnabled(GetDlgItem(h,IDOK));
                    if(!ok){EndDialog(h,-1);return TRUE;}
                    PostMessageW(h,WM_COMMAND,self->source.cancelProbe?IDCANCEL:IDOK,0);
                }
                return TRUE;
            }
            if(m==WM_NOTIFY && wp==931 && !self->updating){
                auto change=reinterpret_cast<NMLISTVIEW*>(lp);
                if(change->hdr.code==LVN_ITEMCHANGING && (change->uChanged&LVIF_STATE) &&
                   ((change->uNewState^change->uOldState)&LVIS_STATEIMAGEMASK) &&
                   change->iItem>=0 && size_t(change->iItem)<self->items().size() &&
                   !allowed(self->items()[size_t(change->iItem)])){
                    SetWindowLongPtrW(h,DWLP_MSGRESULT,TRUE);return TRUE;
                }
                if(change->hdr.code==LVN_ITEMCHANGED){
                    if(change->uNewState&LVIS_SELECTED) self->details(h,change->iItem);
                    if((change->uNewState^change->uOldState)&LVIS_STATEIMAGEMASK) self->update(h);
                }
            }
            if(m==WM_CLOSE || (m==WM_COMMAND && LOWORD(wp)==IDCANCEL)){
                self->updating=true;
                self->selection.clear();EndDialog(h,IDCANCEL);return TRUE;
            }
            if(m!=WM_COMMAND) return FALSE;
            auto id=LOWORD(wp);
            if(id>=932 && id<=934){self->choose(h,id);return TRUE;}
            if(id==IDOK){
                self->update(h);
                if(self->selection.empty()) return TRUE;
                if(!smoke && self->report.at("importKind")=="backup" && (!attachments.empty() || !enabledTools.empty()) &&
                   MessageBoxW(h,L"导入后将打开恢复的账号，清空未发送的附件和本次工具选择。保留文字草稿。继续导入？",
                               L"确认导入",MB_ICONWARNING|MB_YESNO|MB_DEFBUTTON2)!=IDYES) return TRUE;
                self->updating=true;
                EndDialog(h,IDOK);return TRUE;
            }
        }catch(...){EndDialog(h,-1);return TRUE;}
        return FALSE;
    }
    INT_PTR open(){
        INITCOMMONCONTROLSEX init{sizeof(init),ICC_LISTVIEW_CLASSES};
        if(!InitCommonControlsEx(&init)) return -1;
        return DialogBoxParamW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(930),win,procedure,(LPARAM)this);
    }
};
