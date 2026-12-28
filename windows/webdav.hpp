// Included in the Win32 application namespace alongside the other modal dialogs.
INT_PTR CALLBACK davDialog(HWND h,UINT message,WPARAM wp,LPARAM lp){
    if(message==WM_INITDIALOG){
        SetWindowLongPtrW(h,DWLP_USER,lp);
        const auto saved=state.value("dav",Json::object());
        for(int id:{871,872,873,874}) SendDlgItemMessageW(h,id,EM_SETLIMITTEXT,id==871?2048:id==873?1024:256,0);
        SetDlgItemTextW(h,871,wide(from(saved,"url")).c_str());
        SetDlgItemTextW(h,872,wide(from(saved,"user")).c_str());
        CheckDlgButton(h,875,saved.empty()?BST_UNCHECKED:BST_CHECKED);
        EnableWindow(GetDlgItem(h,876),!saved.empty());
        EnableWindow(GetDlgItem(h,882),!from(state,"owner").empty());
        EnableWindow(GetDlgItem(h,877),!state.at("accounts").empty());
        if(smoke){
            SetDlgItemTextW(h,871,L"https://example.org/test.json");
            SetDlgItemTextW(h,874,L"test-only-password");
            PostMessageW(h,WM_COMMAND,881,0);
        }
        return TRUE;
    }
    if(message!=WM_COMMAND) return FALSE;
    int id=LOWORD(wp);
    if(id==IDCANCEL){EndDialog(h,IDCANCEL);return TRUE;}
    if(id!=IDOK && (id<876 || id>882)) return FALSE;
    auto text=[&](int control){
        Wide buffer(GetWindowTextLengthW(GetDlgItem(h,control))+1,0);
        buffer.resize(GetDlgItemTextW(h,control,buffer.data(),int(buffer.size())));
        return utf8(buffer);
    };
    auto& cmd=*reinterpret_cast<Json*>(GetWindowLongPtrW(h,DWLP_USER));
    const auto saved=state.value("dav",Json::object());
    Text action=id==876?"forget":id==877?"push":id==878?"pull":id==879?"both":id==880?"undo":id==881?"check":id==882?"history":"sync";
    auto url=text(871),user=text(872),auth=text(873),password=text(874);
    bool reuse=!saved.empty() && url==from(saved,"url") && user==from(saved,"user") && auth.empty() && password.empty();
    if(action!="undo" && action!="forget" && !reuse && (password.size()<12 || password.size()>256 || user.empty()!=auth.empty())){
        MessageBoxW(h,L"请同时填写 WebDAV 用户名与密码，或同时留空。同步加密密码需 12 至 256 字节。",L"检查输入",MB_ICONWARNING);
        return TRUE;
    }
    if(action=="history"){
        auto question=wide("加密同步「"+from(current(),"name")+"」全部文字问答和标题？不含附件。分歧保留两份，删除不会同步。");
        if(MessageBoxW(h,question.c_str(),L"单独同步文字历史",MB_ICONQUESTION|MB_YESNO|MB_DEFBUTTON2)!=IDYES) return TRUE;
    }
    if(id>=877 && id<=880){
        const wchar_t* question=id==877?L"同一账号以本机配置覆盖远端？":id==878?L"同一账号以远端配置覆盖本机？":
            id==879?L"将冲突的远端配置另存为新账号？新账号需要重新登录。":L"恢复最近一次导入或同步前的配置？新增账号会保留。";
        if(MessageBoxW(h,question,L"确认操作",MB_ICONQUESTION|MB_YESNO|MB_DEFBUTTON2)!=IDYES) return TRUE;
    }
    cmd={{"op","dav"},{"action",action},{"confirmed",action=="history"},{"owner",from(state,"owner")},{"chat",from(state,"chat")},
         {"url",url},{"user",user},{"auth",auth},{"password",password},{"reuse",reuse},
         {"remember",IsDlgButtonChecked(h,875)==BST_CHECKED}};
    EndDialog(h,IDOK);
    return TRUE;
}
