#pragma once
#include <psapi.h>
struct Prompt { LPCWSTR title; std::wstring value; };
INT_PTR CALLBACK promptProc(HWND w,UINT msg,WPARAM wp,LPARAM lp){
    if(msg==WM_INITDIALOG){
        auto p=(Prompt*)lp;
        SetWindowLongPtr(w,GWLP_USERDATA,lp);
        SetWindowText(w,p->title);
        SetDlgItemText(w,101,p->value.c_str());
        SendDlgItemMessage(w,101,EM_LIMITTEXT,42,0);
        return TRUE;
    }
    if(msg==WM_COMMAND&&LOWORD(wp)==IDOK){
        wchar_t value[50]{};
        GetDlgItemText(w,101,value,50);
        if(*value){ ((Prompt*)GetWindowLongPtr(w,GWLP_USERDATA))->value=value; EndDialog(w,IDOK); }
        return TRUE;
    }
    if(msg==WM_COMMAND&&LOWORD(wp)==IDCANCEL){EndDialog(w,IDCANCEL);return TRUE;}
    return FALSE;
}
bool prompt(HWND w,Prompt& p){
    return DialogBoxParam(GetModuleHandle(nullptr),MAKEINTRESOURCE(100),w,promptProc,(LPARAM)&p)==IDOK;
}
void launchWindow(HWND w,std::wstring args,std::wstring name=L""){
    wchar_t exe[32768]{};
    GetModuleFileName(nullptr,exe,std::size(exe));
    if(name.empty()) name=profile;
    std::wstring cmd=L"\""+std::wstring(exe)+L"\" "+args+L" --profile="+name;
    STARTUPINFO si{}; si.cb=sizeof(si);
    PROCESS_INFORMATION pi{};
    if(CreateProcess(exe,cmd.data(),nullptr,nullptr,FALSE,0,nullptr,nullptr,&si,&pi)){
        CloseHandle(pi.hProcess);CloseHandle(pi.hThread);
    }else MessageBox(w,L"Could not open window.",L"Browser",MB_ICONWARNING);
}
void preferences(HWND w){
    applyTools(w,!privateWindow);
    if(!privateWindow){
        std::ofstream out(markFile().parent_path()/L"preferences.txt");
        out<<engine<<' '<<bookmarksBar<<' '<<liveTitles;
        for(int i:order) out<<' '<<i;
    }
}
void readPreferences(){
    std::ifstream in(markFile().parent_path()/L"preferences.txt");
    int n;
    if(in>>n>>bookmarksBar>>liveTitles) engine=std::clamp(n,0,2);
    std::vector<int> values;
    while(in>>n&&n>=0&&n<8&&std::find(values.begin(),values.end(),n)==values.end()) values.push_back(n);
    if(values.size()==8) order=values;
}
void recentMenu(HWND w,POINT p){
    std::vector<MenuRow> rows={{70,L"Restore Closed Window",L"Ctrl+Shift+N"}};
    for(int i=int(closed.size())-1;i>=0;--i)
        rows.push_back({100+i,closed[i].address.empty()?L"New Tab":closed[i].address.substr(0,40),L""});
    int cmd=trackPopup(w,p,rows,345);
    if(cmd==70) launchWindow(w,L"--restore");
    if(cmd>=100){
        std::rotate(closed.begin()+(cmd-100),closed.begin()+(cmd-99),closed.end());
        newTab(w,true);
    }
}
constexpr unsigned colors[]={0xffaf8aff,0xff51c8ff,0xff6eddb1,0xffffbd62,0xffff7e98,0xffcf84ec};
void selectTabs(HWND w,int i,bool shift){
    if(shift){
        for(int k=0;k<count();++k) tabs[k].selected=k>=std::min(active,i)&&k<=std::max(active,i);
    }else if(i!=active) tabs[i].selected=!tabs[i].selected;
    refresh(w);
}
void tabMenu(HWND w,int i,POINT pt){
    if(!tabs[i].selected&&i!=active) activate(w,i);
    auto chosen=[&](int k){return k==active||tabs[k].selected;};
    std::vector<MenuRow> rows={
        {21,L"New Tab",L"Ctrl+T"},{22,L"Duplicate Selected",L""},{23,L"Move to New Window",L""},
        {24,L"New Group...",L""},{25,L"Add to Group",L"\u203A"},{26,L"Remove from Group",L""},
        {27,L"Rename / Recolor Group",L""},{28,L"Select All Tabs",L""},{0,L"",L""},
        {29,L"Copy Clean URL",L""},{30,L"Bookmark Selected",L""},{31,L"Search Tabs",L"Ctrl+Shift+K"},
        {32,L"Recently Closed",L"\u203A"},{0,L"",L""},{33,L"Close Tabs to Left",L""},
        {34,L"Close Tabs to Right",L""},{35,L"Close Other Tabs",L""},{36,L"Close Selected",L""}};
    int cmd=trackPopup(w,pt,rows,275);
    if(!cmd) return;
    if(cmd==21) newTab(w);
    if(cmd==22){
        saveAddress();snapshot();
        int n=count();
        for(int k=0;k<n;k++) if(chosen(k)){ Tab copy=tabs[k];tabs.push_back(std::move(copy)); }
        animate(w);activate(w,count()-1);
    }
    if(cmd==23) windows::detach(w,i,{px(200),px(130)});
    if(cmd>=24&&cmd<=27){
        auto old=tabs[i].group;
        std::wstring title;
        int color=0;
        if(cmd==25){
            std::map<std::wstring,int> groups;
            for(auto& t:tabs) if(!t.group.empty()&&t.privateMode==tabs[i].privateMode) groups[t.group]=t.color;
            if(groups.empty()){cmd=24;}
            else{
                std::vector<MenuRow> choices;
                for(auto& pair:groups) choices.push_back({100+int(choices.size()),pair.first,L""});
                int id=trackPopup(w,pt,choices,270);
                if(!id) return;
                title=choices[id-100].name; color=groups[title];
            }
        }
        if(cmd==24||cmd==27){
            Prompt p{L"Tab group title",cmd==27?old:L""};
            if(!prompt(w,p)) return;
            title=p.value;
            int id=trackPopup(w,pt,{{10,L"Violet",L""},{11,L"Blue",L""},{12,L"Mint",L""},
                {13,L"Orange",L""},{14,L"Rose",L""},{15,L"Purple",L""}},200);
            if(!id) return;
            color=id-10;
        }
        for(int k=0;k<count();k++){
            auto& t=tabs[k];
            if(t.privateMode!=tabs[i].privateMode) continue;
            if((cmd==27&&!old.empty())?t.group==old:chosen(k)){
                t.group=title; t.color=color;
            }
        }
    }
    if(cmd==28) for(auto& t:tabs) t.selected=true;
    if(cmd==29) copyText(w,cleanUrl(tabs[i].address));
    if(cmd==30){
        for(int k=0;k<count();k++) if(chosen(k)&&!tabs[k].address.empty()&&tabs[k].privateMode==tabs[active].privateMode)
            marks().insert(tabs[k].address);
        saveMarks(w);
    }
    if(cmd==31){ reveal(w,true);SetFocus(edit); SendMessage(edit,EM_SETSEL,0,-1);changeMode(w,2); }
    if(cmd==32) recentMenu(w,pt);
    if(cmd>=33&&cmd<=36){
        std::vector<int> remove;
        for(int k=0;k<count();k++)
            if(cmd==33?k<i:cmd==34?k>i:cmd==35?!chosen(k):chosen(k)) remove.push_back(k);
        for(auto it=remove.rbegin();it!=remove.rend();++it) closeTab(w,*it);
    }
    refresh(w);
}
void addressMenu(HWND w,POINT pt){
    dismiss(w);
    int id=trackPopup(w,pt,{{20,L"Undo",L"Ctrl+Z"},{21,L"Cut",L"Ctrl+X"},{22,L"Copy",L"Ctrl+C"},
        {23,L"Paste",L"Ctrl+V"},{24,L"Paste and Go",L""},{25,L"Copy Clean URL",L""},
        {26,L"Select All",L"Ctrl+A"},{0,L"",L""},{27,L"Search with Google",L"!g"},
        {28,L"Search with Bing",L"!b"},{29,L"Search with DuckDuckGo",L"!d"}},260);
    if(id>=20&&id<=23){UINT messages[]={WM_UNDO,WM_CUT,WM_COPY,WM_PASTE};SendMessage(edit,messages[id-20],0,0);}
    if(id==24&&IsClipboardFormatAvailable(CF_UNICODETEXT)){
        mode=0;SendMessage(edit,EM_SETSEL,0,-1);SendMessage(edit,WM_PASTE,0,0);accept(w);
    }
    if(id==25) copyText(w,cleanUrl(inputText()));
    if(id==26) SendMessage(edit,EM_SETSEL,0,-1);
    if(id>=27){engine=id-27;preferences(w);changeMode(w,3);}
}
