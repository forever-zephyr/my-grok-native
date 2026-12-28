// Included inside the Win32 client's anonymous namespace.
Text fieldText(HWND dialog,int id){
    auto input=GetDlgItem(dialog,id);
    Wide text(GetWindowTextLengthW(input)+1,0);
    text.resize(GetWindowTextW(input,text.data(),int(text.size())));
    return utf8(text);
}

INT_PTR CALLBACK directoryDialog(HWND h,UINT m,WPARAM wp,LPARAM lp){
    if(m==WM_INITDIALOG) SetWindowLongPtrW(h,DWLP_USER,lp);
    auto data=reinterpret_cast<Json*>(GetWindowLongPtrW(h,DWLP_USER));
    if(!data) return FALSE;
    auto& cmd=*data;
    const auto op=from(cmd,"op");
    if(m==WM_INITDIALOG){
        if(op=="labels"){
            SetWindowTextW(h,wide("整理 · "+from(cmd,"name")).c_str());
            SetDlgItemTextW(h,881,wide(from(cmd,"group")).c_str());
            SetDlgItemTextW(h,882,wide(from(cmd,"tags")).c_str());
            SetDlgItemTextW(h,883,wide(from(cmd,"note")).c_str());
            CheckDlgButton(h,884,cmd.value("pinned",false)?BST_CHECKED:BST_UNCHECKED);
            if(smoke){SetDlgItemTextW(h,881,L"Team");CheckDlgButton(h,884,BST_CHECKED);}
        }else if(op=="batchProxy"){
            auto list=GetDlgItem(h,891);
            const auto& all=state.at("accounts");
            for(size_t i=0;i<all.size();++i){
                const auto& p=all[i];
                if(p.value("local",false) || p.value("web",false) || p.value("chatgpt",false)) continue;
                auto label=wide(from(p,"name")+" · "+(from(p,"proxy").empty()?"直连":from(p,"proxy"))+"  "+from(p,"group"));
                auto row=SendMessageW(list,LB_ADDSTRING,0,(LPARAM)label.c_str());
                if(row>=0) SendMessageW(list,LB_SETITEMDATA,row,i);
            }
            SendMessageW(list,LB_SETHORIZONTALEXTENT,px(3000),0);
            SendDlgItemMessageW(h,892,EM_SETLIMITTEXT,320,0);
            if(smoke) SendMessageW(list,LB_SETSEL,TRUE,0);
        }else if(op=="previewAccounts"){
            SendDlgItemMessageW(h,901,EM_SETLIMITTEXT,524288,0);
            SetDlgItemTextW(h,901,wide(from(cmd,"text")).c_str());
        }else if(op=="approveProxy"){
            const auto& report=cmd.at("preview");
            SetWindowTextW(h,L"核对代理 · 仅变更地址时清除对应代理认证");
            SetDlgItemTextW(h,911,wide("将修改 "+report.at("changed").dump()+" 个 · 地址不变 "+
                report.at("unchanged").dump()+" 个").c_str());
            for(const auto& row:report.at("items")){
                auto old=from(row,"from"),target=from(report,"proxy");
                auto label=from(row,"name")+" · "+(old.empty()?"直连":old);
                if(row.at("change")==true) label+=" → "+(target.empty()?Text("直连"):target);
                else label+=" · 不变";
                SendDlgItemMessageW(h,912,LB_ADDSTRING,0,(LPARAM)wide(label).c_str());
            }
            SendDlgItemMessageW(h,912,LB_SETHORIZONTALEXTENT,px(7500),0);
            SetDlgItemTextW(h,IDOK,L"确认修改");
            EnableWindow(GetDlgItem(h,IDOK),report.at("changed")!=0);
        }else if(op=="addAccounts"){
            const auto& report=cmd.at("report");
            SetDlgItemTextW(h,911,wide("新增 "+report.at("added").dump()+" 个 · 跳过重名 "+report.at("skipped").dump()+" 个").c_str());
            for(const auto& p:report.at("items")){
                auto line=wide(from(p,"location")+" · "+(p.at("skip")==true?from(p,"reason")+"，跳过 · ":"新增 · ")+from(p,"name")+" · "+from(p,"type")+
                               " · "+from(p,"model")+"  "+from(p,"group")+"  "+from(p,"proxy")+
                               "  "+from(p,"tags")+"  "+from(p,"note"));
                SendDlgItemMessageW(h,912,LB_ADDSTRING,0,(LPARAM)line.c_str());
            }
            SendDlgItemMessageW(h,912,LB_SETHORIZONTALEXTENT,px(5000),0);
            EnableWindow(GetDlgItem(h,IDOK),report.at("added")!=0);
        }
        if(smoke) PostMessageW(h,WM_COMMAND,IDOK,0);
        return TRUE;
    }
    if(m!=WM_COMMAND) return FALSE;
    auto id=LOWORD(wp);
    if(id==IDCANCEL){EndDialog(h,IDCANCEL);return TRUE;}
    if(id==902){
        wchar_t path[32768]{};
        OPENFILENAMEW picker{sizeof(picker)};
        picker.hwndOwner=h;
        picker.lpstrFilter=L"UTF-8 账号清单\0*.csv;*.json;*.txt\0\0";
        picker.lpstrFile=path;picker.nMaxFile=32768;
        picker.Flags=OFN_NOCHANGEDIR|OFN_PATHMUSTEXIST|OFN_FILEMUSTEXIST;
        if(GetOpenFileNameW(&picker)){
            cmd["sourcePath"]=utf8(path);
            EndDialog(h,IDOK);
        }
        return TRUE;
    }
    if(id==893 || id==894){SendDlgItemMessageW(h,891,LB_SETSEL,id==893,-1);return TRUE;}
    if(id!=IDOK) return FALSE;
    if(op=="labels"){
        cmd["group"]=fieldText(h,881);cmd["tags"]=fieldText(h,882);cmd["note"]=fieldText(h,883);
        cmd["pinned"]=IsDlgButtonChecked(h,884)==BST_CHECKED;
    }else if(op=="batchProxy"){
        auto list=GetDlgItem(h,891);
        Json ids=Json::array();
        for(int i=0;i<SendMessageW(list,LB_GETCOUNT,0,0);++i){
            if(SendMessageW(list,LB_GETSEL,i,0)<=0) continue;
            auto& p=state.at("accounts").at(size_t(SendMessageW(list,LB_GETITEMDATA,i,0)));
            ids.push_back(p.at("id"));
        }
        if(ids.empty()){
            if(smoke) EndDialog(h,IDCANCEL);
            else MessageBoxW(h,L"请先选择 API 账号。",L"批量代理",MB_ICONINFORMATION);
            return TRUE;
        }
        cmd["op"]="previewProxy";
        cmd["ids"]=std::move(ids);cmd["proxy"]=fieldText(h,892);
    }else if(op=="approveProxy"){
        cmd["op"]="batchProxy";
        cmd["confirmed"]=true;
    }else if(op=="previewAccounts") cmd["text"]=fieldText(h,901);
    else if(op=="addAccounts"){
        cmd["preview"]=cmd.at("report").at("items");
        cmd.erase("report");
    }
    EndDialog(h,IDOK);
    return TRUE;
}

Json directoryCommand(const Text& op){
    return {{"op",op},{"owner",state.at("owner")},{"chat",state.at("chat")},{"before",from(state,"before")}};
}
void confirmProxy(Json report){
    auto cmd=directoryCommand("approveProxy");
    cmd["ids"]=Json::array();
    for(const auto& row:report.at("items")) cmd["ids"].push_back(row.at("id"));
    cmd["proxy"]=report.at("proxy");
    cmd["preview"]=std::move(report);
    if(DialogBoxParamW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(910),win,directoryDialog,(LPARAM)&cmd)==IDOK)
        begin(std::move(cmd));
    else set(Status,"未修改代理");
}
void confirmImport(Json report){
    auto cmd=directoryCommand("addAccounts");
    cmd["text"]=std::move(report.at("text"));
    report.erase("text");
    cmd["report"]=std::move(report);
    if(DialogBoxParamW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(910),win,directoryDialog,(LPARAM)&cmd)==IDOK)
        begin(std::move(cmd));
    else set(Status,"未导入账号");
}
void manageAccounts(){
    Json cmd=Json::object();
    auto result=DialogBoxParamW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(810),win,accountDialog,(LPARAM)&cmd);
    if(result>0){switchAccount(size_t(result-1));return;}
    if(cmd.empty()) return;
    const auto op=from(cmd,"op");
    if(op=="globalSearch"){begin(std::move(cmd));return;}
    int dialog=op=="labels"?880:op=="batchProxy"?890:900;
    if(DialogBoxParamW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(dialog),win,directoryDialog,(LPARAM)&cmd)==IDOK){
        auto file=wide(from(cmd,"sourcePath"));
        cmd.erase("sourcePath");
        begin(std::move(cmd),file);
    }
}
