#include "controls.h"
#include "../navigation.h"
#include "../drag.h"
#include <psapi.h>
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
void launchWindow(HWND w,std::wstring args,std::wstring name){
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
constexpr LPCWSTR pages[]={L"home",L"newtab",L"settings",L"downloads",L"history",L"bookmarks",L"extensions",L"performance",L"profiles",L"sessionrestore",L"customize"};
constexpr LPCWSTR pageNames[]={L"Home",L"New Tab",L"Settings",L"Downloads",L"History",L"Bookmarks",L"Extensions",L"Performance",L"Profiles",L"Session restore",L"Customize toolbar"};
int internal(){
    auto& s=tabs[active].location;
    if(!s.starts_with(L"about:")) return -1;
    for(int i=0;i<11;i++) if(std::wstring_view(s).substr(6)==pages[i]) return i;
    return -1;
}
void showInternal(HWND w){
    InvalidateRect(w,nullptr,FALSE);
    int i=internal();
    if(library::visible()) library::hide();
    if(i>=3&&i<=5) library::show(w,i==3?library::Downloads:i==4?library::History:library::Bookmarks);
}
void openPage(HWND w,int i){ navigate(w,std::wstring(L"about:")+pages[i]); }
void toolAction(HWND w,int id){
    switch(id){
    case 0:library::show(w,library::Downloads);break;
    case 1:MessageBox(w,L"Offline preview. Web protection is not active.",L"Protection",MB_OK);break;
    case 2:library::show(w,library::History);break;
    case 3:library::show(w,library::Bookmarks);break;
    case 4:newTab(w);break;
    case 5:launchWindow(w,L"--private");break;
    case 6:fullscreen(w);break;
    case 7:openPage(w,2);break;
    }
}
void overflowMenu(HWND w,POINT p){
    std::vector<MenuRow> rows;
    for(int i=shown;i<int(buttons.size());i++) rows.push_back({100+buttons[i],toolNames[buttons[i]],L""});
    rows.push_back({110,L"Customize Toolbar...",L""});
    int id=trackPopup(w,p,rows,240);
    if(id==110) openPage(w,10);
    else if(id>=100) toolAction(w,id-100);
}
std::vector<std::wstring> profiles(){
    std::vector<std::wstring> names={L"Default"};
    std::error_code ec;
    for(auto& d:std::filesystem::directory_iterator(profileRoot/L"Profiles",ec))
        if(!d.is_symlink(ec)&&d.is_directory(ec)&&validProfile(d.path().filename().wstring())) names.push_back(d.path().filename().wstring());
    return names;
}
int movingTool=-1,dropTool=-1;
std::vector<Link> links;
int linkAt(int x,int y){
    for(auto& a:links) if(PtInRect(&a.r,{x,y})) return a.id;
    return -1;
}
int toolTarget(int x,int y){
    int id=hit(x,y);
    if(id>=toolBase&&id<toolBase+shown)
        return 100+int(std::find(order.begin(),order.end(),buttons[id-toolBase])-order.begin());
    return linkAt(x,y);
}
int maxScroll=0;
void drawPage(HWND w,HDC h){
    links.clear();
    int pageId=internal();
    if((!header||!bookmarksBar)&&pageId<0) return;
    RECT client;GetClientRect(w,&client);
    int saved=SaveDC(h);
    SetBkMode(h,TRANSPARENT);
    auto brush=(HBRUSH)GetStockObject(DC_BRUSH);
    SelectObject(h,brush); SelectObject(h,GetStockObject(NULL_PEN));
    auto text=[&](RECT r,const std::wstring& label,COLORREF color){
        SetTextColor(h,color);
        DrawText(h,label.c_str(),-1,&r,DT_SINGLELINE|DT_END_ELLIPSIS|DT_NOPREFIX|DT_VCENTER);
    };
    SelectObject(h,ui);
    int y=px(96);
    if(bookmarksBar&&header){
        RECT bar{0,y,width,y+px(32)};
        SetDCBrushColor(h,RGB(40,35,57)); FillRect(h,&bar,brush);
        int x=px(14);
        for(auto& url:marks()){
            if(x+px(145)>width-px(40)) break;
            RECT r{x,y,x+px(133),bar.bottom};
            links.push_back({r,500,url});
            text(r,L"\u2605  "+host(url),RGB(222,207,252)); x+=px(145);
        }
        RECT more{width-px(38),y,width,bar.bottom};
        links.push_back({more,5,L""}); text(more,L"\u00BB",RGB(220,210,255));
        if(marks().empty()) text({x,y,width-px(44),bar.bottom},L"Bookmarks   /   Ctrl+D to add",RGB(174,163,199));
        y=bar.bottom;
    }
    if(pageId>=0){
        IntersectClipRect(h,0,header?y:0,width,client.bottom);
        if(full) y=0; // the revealed toolbar overlays the existing page
        int x=std::max(px(22),(width-px(660))/2),right=width-x;
        int line=y+px(30)-scrollPage;
        SelectObject(h,headingFont);
        text({x,line,right,line+px(40)},pageNames[pageId],RGB(241,234,255));
        SelectObject(h,ui); line+=px(56);
        auto link=[&](int id,std::wstring label,std::wstring value=L""){
            RECT r{x,line,right,line+px(38)};
            if(id>=0) links.push_back({r,id,value});
            bool hot=id>=100&&id<108&&(id-100==movingTool||id-100==dropTool);
            SetDCBrushColor(h,hot?RGB(95,65,154):RGB(43,38,61));
            RoundRect(h,x,line,right,r.bottom,px(14),px(14));
            if(id>=0){
                RECT arrow{right-px(36),line,right-px(8),r.bottom};
                text(arrow,id>=100&&id<108&&pageId==10?L"\u2630":L"\u203A",RGB(185,147,250));
                r.right-=px(26);
            }
            r.left+=px(14);r.right-=px(14);
            text(r,label,id<0?RGB(184,174,208):RGB(234,227,254));
            line+=px(44);
        };
        if(pageId<=1){
            link(20,L"Search or enter an address     Ctrl+L");
            for(int i:{5,4,3,2,6,7,8,9}) link(i,pageNames[i]);
        }else if(pageId==2){
            link(21,std::wstring(L"Search engine     /     ")+engines[engine]);
            link(22,bookmarksBar?L"Hide bookmarks toolbar":L"Show bookmarks toolbar");
            link(23,liveTitles?L"Live tab titles     /     On":L"Live tab titles     /     Off");
            for(int i:{10,6,7,8,9}) link(i,pageNames[i]);
        }else if(pageId<=5) link(pageId,L"Open list");
        else if(pageId==6||pageId==10){
            link(-1,pageId==10?L"Drag to reorder. Click to show or hide.":L"Built-in toolbar tools");
            for(int i=0;i<8;i++){
                int id=order[i];
                link(100+i,std::wstring(toolNames[id])+(status[id]==2?L"    /    Enabled":status[id]?L"    /    Disabled":L"    /    Add"));
            }
            if(pageId==6) link(10,pageNames[10]);
        }else if(pageId==7){
            PROCESS_MEMORY_COUNTERS mem{};
            GetProcessMemoryInfo(GetCurrentProcess(),&mem,sizeof(mem));
            link(-1,L"Working set     /     "+std::to_wstring(mem.WorkingSetSize/1048576)+L" MB");
            link(-1,L"Open tabs     /     "+std::to_wstring(count()));
            link(-1,L"GDI objects     /     "+std::to_wstring(GetGuiResources(GetCurrentProcess(),GR_GDIOBJECTS)));
            link(24,L"Refresh");
        }else if(pageId==8){
            link(25,L"+ Create profile");
            for(auto& name:profiles()) link(26,name+(name==profile?L"    /    Current":L"    /    Open"),name);
        }else{
            link(27,L"Restore last closed window     Ctrl+Shift+N");
            if(!closed.empty()) link(28,L"Clear recently closed tabs");
            if(closed.empty()) link(-1,L"No recently closed tabs");
            for(int i=int(closed.size())-1;i>=0;i--)
                link(200+i,closed[i].address.empty()?L"New Tab":closed[i].address);
        }
        maxScroll=std::max(0,int(line+scrollPage-client.bottom)+px(12));
    }
    RestoreDC(h,saved);
}
void pageClick(HWND w,int id,std::wstring value){
    if(id<0) return;
    if(id<11){
        if(id==internal()) showInternal(w); else openPage(w,id);
    }else if(id==20){SetFocus(edit);SendMessage(edit,EM_SETSEL,0,-1);}
    else if(id==21) engine=(engine+1)%3;
    else if(id==22) bookmarksBar=!bookmarksBar;
    else if(id==23) liveTitles=!liveTitles;
    else if(id==25){
        Prompt p{L"Profile name (letters, numbers, - or _)",L""};
        if(!prompt(w,p)) return;
        if(!validProfile(p.value)||p.value==L"Default"){
            MessageBox(w,L"Choose a different profile name.",L"Profiles",MB_OK);return;
        }
        std::error_code ec;
        if(!std::filesystem::create_directories(profileRoot/L"Profiles"/p.value,ec)){
            MessageBox(w,L"Profile already exists or could not be created.",L"Profiles",MB_OK);return;
        }
        launchWindow(w,L"--new",p.value);
    }else if(id==26) launchWindow(w,L"--new",value);
    else if(id==27) launchWindow(w,L"--restore");
    else if(id==28){ if(MessageBox(w,L"Clear recently closed tabs?",L"Browser",MB_YESNO|MB_DEFBUTTON2)==IDYES){closed.clear();session::mark(w);scrollPage=0;} }
    else if(id>=100&&id<108){
        auto& state=status[order[id-100]];
        state=state==2?1:2;
    }else if(id==500) navigate(w,value);
    else if(id>=200&&id-200<int(closed.size())){
        std::rotate(closed.begin()+(id-200),closed.begin()+(id-199),closed.end());
        newTab(w,true);
    }
    if((id>=21&&id<=23)||(id>=100&&id<108)) preferences(w);
    InvalidateRect(w,nullptr,FALSE);
}
