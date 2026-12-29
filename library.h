#pragma once
#include <shlobj.h>
#include <process.h>

namespace library {
enum Page { Downloads, Bookmarks, History };
constexpr UINT ready=WM_APP+47;
constexpr LPCWSTR names[]={L"Downloads",L"Bookmarks",L"History"};
HWND owner, pane, query, list, buttons[7];
HFONT small;
HBRUSH bg, surface;
Page page;
struct Entry {
    std::wstring name, detail, value;
    ULONGLONG time=0;
};
struct Files {
    std::wstring folder;
    std::vector<Entry> rows;
    bool failed=false;
};
Files files;
bool loading=false;
std::vector<Entry> items;

unsigned __stdcall scan(void* target){
    auto data=std::make_unique<Files>();
    PWSTR path=nullptr;
    if(SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Downloads,KF_FLAG_DEFAULT,nullptr,&path))){
        data->folder=path;
        CoTaskMemFree(path);
        WIN32_FIND_DATA fd{};
        HANDLE search=FindFirstFileW((data->folder+L"\\*").c_str(),&fd);
        if(search!=INVALID_HANDLE_VALUE){
            do{
                if(fd.dwFileAttributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_HIDDEN|FILE_ATTRIBUTE_SYSTEM)) continue;
                auto bytes=(ULONGLONG(fd.nFileSizeHigh)<<32)|fd.nFileSizeLow;
                FILETIME local{};
                SYSTEMTIME date{};
                FileTimeToLocalFileTime(&fd.ftLastWriteTime,&local);
                FileTimeToSystemTime(&local,&date);
                wchar_t detail[96];
                swprintf(detail,96,L"%.1f %ls    \u00B7    %04u-%02u-%02u   %02u:%02u",
                    bytes>=1048576?bytes/1048576.:bytes/1024.,bytes>=1048576?L"MB":L"KB",
                    date.wYear,date.wMonth,date.wDay,date.wHour,date.wMinute);
                auto stamp=(ULONGLONG(fd.ftLastWriteTime.dwHighDateTime)<<32)|fd.ftLastWriteTime.dwLowDateTime;
                data->rows.push_back({fd.cFileName,detail,data->folder+L"\\"+fd.cFileName,stamp});
            }while(FindNextFileW(search,&fd));
            FindClose(search);
        }else data->failed=GetLastError()!=ERROR_FILE_NOT_FOUND;
        std::sort(data->rows.begin(),data->rows.end(),[](auto& a,auto& b){return a.time>b.time;});
    }else data->failed=true;
    if(PostMessage((HWND)target,ready,0,(LPARAM)data.get())) data.release();
    return 0;
}
void reload(){
    if(loading) return;
    auto thread=_beginthreadex(nullptr,0,scan,owner,0,nullptr);
    loading=thread!=0;
    if(thread) CloseHandle((HANDLE)thread);
    else files.failed=true;
}
void filter(){
    wchar_t text[512]{};
    GetWindowText(query,text,512);
    std::wstring term=text;
    items.clear();
    auto add=[&](const Entry& e){
        if(contains(e.name,term)||contains(e.detail,term)) items.push_back(e);
    };
    if(page==Downloads){
        for(auto& file:files.rows) add(file);
    }else if(page==Bookmarks){
        for(auto& url:marks()){
            auto title=host(url);
            for(auto& h:history) if(h.url==url){title=h.title;break;}
            add({title,url,url});
        }
    }else for(auto& h:history) add({h.title,h.url,h.url});
    SendMessage(list,WM_SETREDRAW,FALSE,0);
    SendMessage(list,LB_SETCOUNT,items.size(),0);
    SendMessage(list,LB_SETCURSEL,0,0);
    SendMessage(list,LB_SETTOPINDEX,0,0);
    SendMessage(list,WM_SETREDRAW,TRUE,0);
    InvalidateRect(list,nullptr,TRUE);
    InvalidateRect(pane,nullptr,TRUE);
    EnableWindow(buttons[4],!items.empty());
    EnableWindow(buttons[5],page==Downloads?!files.folder.empty():!items.empty());
}
void arrange(){
    if(!pane||!query) return;
    RECT r;
    GetClientRect(owner,&r);
    int W=std::min(width,px(438)), Y=r.bottom>=px(375)?px(96):0;
    int H=r.bottom-Y, gap=px(12), col=(W-gap*2)/3;
    MoveWindow(pane,width-W,Y,W,H,TRUE);
    for(int i=0;i<3;i++) MoveWindow(buttons[i],gap+col*i,px(11),col-px(3),px(32),TRUE);
    MoveWindow(query,px(18),px(56),W-px(88),px(22),TRUE);
    MoveWindow(buttons[3],W-px(54),px(50),px(41),px(32),TRUE);
    MoveWindow(list,gap,px(112),W-2*gap,std::max(px(30),H-px(162)),TRUE);
    for(int i=0;i<3;i++) MoveWindow(buttons[4+i],gap+col*i,H-px(41),col-px(3),px(31),TRUE);
    for(auto h:{query,list}) SendMessage(h,WM_SETFONT,(WPARAM)ui,TRUE);
    SendMessage(list,LB_SETITEMHEIGHT,0,px(54));
    DeleteObject(small);
    small=font(12,L"Segoe UI");
}
void selectPage(Page p){
    page=p;
    SetWindowText(buttons[4],p==Downloads?L"Show in folder":L"New tab");
    SetWindowText(buttons[5],p==Downloads?L"Open folder":L"Remove");
    SetWindowText(buttons[6],p==History?L"Clear history":L"Refresh");
    if(p==Downloads) reload();
    SetWindowText(query,L"");
    filter();
    SetFocus(query);
}
void hide(){
    ShowWindow(pane,SW_HIDE);
    SetFocus(owner);
}
void action(int id){
    if(id<3){ selectPage(Page(id)); return; }
    if(id==3){hide();return;}
    if(id==6){
        if(page==History){
            if(MessageBox(pane,L"Clear all history, including sample sites?",L"History",MB_YESNO|MB_DEFBUTTON2)!=IDYES) return;
            if(!db||sqlite3_exec(db,"DELETE FROM sites",nullptr,nullptr,nullptr)){
                MessageBox(pane,L"Could not clear history.",L"History",MB_ICONWARNING); return;
            }
            history.clear();
        }else if(page==Downloads) reload();
        filter();
        return;
    }
    if(id==5&&page==Downloads){
        if(!files.folder.empty()) ShellExecuteW(pane,L"open",files.folder.c_str(),nullptr,nullptr,SW_SHOW);
        return;
    }
    int index=SendMessage(list,LB_GETCURSEL,0,0);
    if(index<0||index>=int(items.size())) return;
    auto value=items[index].value;
    if(page==Downloads){
        PIDLIST_ABSOLUTE pid=ILCreateFromPathW(value.c_str());
        if(!pid||FAILED(SHOpenFolderAndSelectItems(pid,0,nullptr,0)))
            MessageBox(pane,L"File unavailable. Refresh the list.",L"Downloads",MB_ICONWARNING);
        if(pid) ILFree(pid);
    }else if(id==4){
        hide();
        bool priv=tabs[active].privateMode;
        newTab(owner,false,priv);
        syncing=true;
        SetWindowText(edit,value.c_str());
        syncing=false;
        SendMessage(edit,EM_SETSEL,0,-1);
    }else{
        if(page==Bookmarks){
            marks().erase(value);
            saveMarks(owner);
            refresh(owner);
        }else{
            sqlite3_stmt* stmt=nullptr;
            if(!db||sqlite3_prepare_v2(db,"DELETE FROM sites WHERE url=?",-1,&stmt,nullptr)) return;
            sqlite3_bind_text16(stmt,1,value.c_str(),-1,nullptr);
            int result=sqlite3_step(stmt);
            sqlite3_finalize(stmt);
            if(result!=101) return;
            std::erase_if(history,[&](auto& h){return h.url==value;});
        }
        filter();
        SendMessage(list,LB_SETCURSEL,std::min(index,int(items.size())-1),0);
    }
}
void label(HDC h,RECT r,LPCWSTR text,HFONT font,COLORREF color,UINT align=DT_LEFT){
    SelectObject(h,font);
    SetBkMode(h,TRANSPARENT);
    SetTextColor(h,color);
    DrawText(h,text,-1,&r,align|DT_NOPREFIX|DT_SINGLELINE|DT_VCENTER|DT_END_ELLIPSIS);
}
void draw(const DRAWITEMSTRUCT& d){
    HDC h=d.hDC;
    int saved=SaveDC(h);
    RECT r=d.rcItem;
    auto brush=(HBRUSH)GetStockObject(DC_BRUSH);
    if(d.CtlType==ODT_BUTTON){
        int id=d.CtlID-100;
        bool on=id==page||id==4;
        FillRect(h,&r,bg);
        SetDCBrushColor(h,d.itemState&ODS_SELECTED?RGB(114,83,179):on?RGB(92,62,151):RGB(58,48,90));
        SelectObject(h,brush);
        SelectObject(h,GetStockObject(NULL_PEN));
        RoundRect(h,r.left,r.top,r.right,r.bottom,px(14),px(14));
        wchar_t text[64]{};
        GetWindowText(d.hwndItem,text,64);
        label(h,r,text,ui,d.itemState&ODS_DISABLED?RGB(158,147,180):RGB(250,246,255),DT_CENTER);
        if(d.itemState&ODS_FOCUS) DrawFocusRect(h,&r);
    }else if(d.itemID<items.size()){
        auto& e=items[d.itemID];
        SetDCBrushColor(h,d.itemState&ODS_SELECTED?RGB(68,53,106):RGB(34,29,53));
        FillRect(h,&r,brush);
        int x=r.left+px(11),y=r.top+px(17);
        auto image=page==Downloads?nullptr:favicon(host(e.value));
        if(image){
            Gdiplus::Graphics g(h);
            g.DrawImage(image,x,y,px(19),px(19));
        }else{
            RECT icon{x,r.top,x+px(21),r.bottom};
            label(h,icon,page==Bookmarks?L"\u2605":page==History?L"\u25F7":L"\u2193",ui,
                  page==Bookmarks?RGB(255,201,93):RGB(187,157,255),DT_CENTER);
        }
        r.left+=px(42); r.right-=px(10);
        RECT firstLine=r;
        firstLine.top+=px(4);
        firstLine.bottom=r.top+px(28);
        label(h,firstLine,e.name.c_str(),ui,RGB(246,242,255));
        r.top+=px(25); r.bottom-=px(5);
        label(h,r,e.detail.c_str(),small,RGB(165,193,226));
    }
    RestoreDC(h,saved);
}
LRESULT CALLBACK proc(HWND w,UINT msg,WPARAM wp,LPARAM lp){
    switch(msg){
    case WM_COMMAND:
        if((HWND)lp==query&&HIWORD(wp)==EN_CHANGE) filter();
        else if((HWND)lp==list&&HIWORD(wp)==LBN_DBLCLK) action(4);
        else if(LOWORD(wp)>=100&&LOWORD(wp)<=106&&HIWORD(wp)==BN_CLICKED) action(LOWORD(wp)-100);
        return 0;
    case WM_DRAWITEM: draw(*(DRAWITEMSTRUCT*)lp); return TRUE;
    case WM_MEASUREITEM: ((MEASUREITEMSTRUCT*)lp)->itemHeight=px(54); return TRUE;
    case WM_CTLCOLORLISTBOX:
    case WM_CTLCOLOREDIT:
        SetTextColor((HDC)wp,RGB(240,232,255));
        SetBkColor((HDC)wp,RGB(34,29,53));
        return (LRESULT)surface;
    case WM_PRINTCLIENT:
    case WM_PAINT:{
        PAINTSTRUCT ps{};
        auto h=msg==WM_PAINT?BeginPaint(w,&ps):(HDC)wp;
        int saved=SaveDC(h);
        RECT r;
        GetClientRect(w,&r);
        RECT box{px(12),px(50),r.right-px(60),px(82)};
        FillRect(h,&box,surface);
        std::wstring caption=page==Downloads?L"Windows Downloads":page==Bookmarks&&tabs[active].privateMode?L"Private bookmarks":names[page];
        caption+=L"   \u00B7   "+std::to_wstring(items.size());
        if(page==Downloads&&loading) caption=L"Reading Downloads...";
        else if(page==Downloads&&files.failed) caption=L"Downloads folder unavailable";
        else if(items.empty()) caption+=L"   \u00B7   No items";
        RECT line{px(16),px(84),r.right,px(110)};
        label(h,line,caption.c_str(),small,RGB(195,180,224));
        RestoreDC(h,saved);
        if(msg==WM_PAINT) EndPaint(w,&ps);
        return 0;
    }
    case WM_DESTROY:
        DeleteObject(small); DeleteObject(bg); DeleteObject(surface);
        break;
    }
    return DefWindowProc(w,msg,wp,lp);
}
bool visible(){ return pane&&IsWindowVisible(pane); }
void show(HWND w,Page p){
    dismiss(w);
    if(visible()&&page==p){hide();return;}
    if(!pane){
        owner=w;
        bg=CreateSolidBrush(RGB(42,34,68));
        surface=CreateSolidBrush(RGB(34,29,53));
        WNDCLASS wc{};
        wc.lpfnWndProc=proc; wc.hInstance=GetModuleHandle(nullptr);
        wc.hbrBackground=bg; wc.hCursor=LoadCursor(nullptr,IDC_ARROW);
        wc.lpszClassName=L"BrowserLibrary";
        RegisterClass(&wc);
        pane=CreateWindowEx(WS_EX_CONTROLPARENT,wc.lpszClassName,L"Library",WS_CHILD|WS_CLIPCHILDREN,
                            0,0,0,0,w,nullptr,wc.hInstance,nullptr);
        auto child=[&](LPCWSTR type,LPCWSTR title,int id,DWORD style){
            return CreateWindow(type,title,WS_VISIBLE|WS_CHILD|WS_TABSTOP|style,0,0,0,0,pane,(HMENU)(INT_PTR)id,wc.hInstance,nullptr);
        };
        query=child(L"EDIT",L"",10,ES_AUTOHSCROLL);
        SendMessage(query,EM_LIMITTEXT,511,0);
        SendMessage(query,EM_SETCUEBANNER,TRUE,(LPARAM)L"Search");
        list=child(L"LISTBOX",L"",11,LBS_OWNERDRAWFIXED|LBS_NODATA|LBS_NOTIFY|LBS_NOINTEGRALHEIGHT|WS_VSCROLL);
        for(int i=0;i<7;i++) buttons[i]=child(L"BUTTON",i<3?names[i]:i==3?L"\u00D7":L"",100+i,BS_OWNERDRAW);
    }
    arrange();
    SetWindowPos(pane,HWND_TOP,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_SHOWWINDOW);
    selectPage(p);
}
bool keys(MSG& m){
    if(m.message!=WM_KEYDOWN) return false;
    bool ctrl=GetKeyState(VK_CONTROL)&0x8000;
    if(ctrl&&!(GetKeyState(VK_MENU)&0x8000)){
        if(m.wParam=='J'||m.wParam=='B'||m.wParam=='H'){
            if(!(m.lParam&(1L<<30))) show(GetAncestor(m.hwnd,GA_ROOT),
                m.wParam=='J'?Downloads:m.wParam=='B'?Bookmarks:History);
            return true;
        }
        if(m.wParam==VK_DELETE&&(GetKeyState(VK_SHIFT)&0x8000)){
            if(!visible()||page!=History) show(GetAncestor(m.hwnd,GA_ROOT),History);
            if(!(m.lParam&(1L<<30))) action(6);
            return true;
        }
    }
    if(visible()&&IsChild(pane,m.hwnd)){
        if(m.wParam==VK_ESCAPE){hide();return true;}
        if(m.wParam==VK_TAB&&!ctrl){IsDialogMessage(pane,&m);return true;}
        if(ctrl&&m.wParam=='F'){SetFocus(query);SendMessage(query,EM_SETSEL,0,-1);return true;}
        if(m.hwnd==query&&ctrl&&m.wParam=='A'){SendMessage(query,EM_SETSEL,0,-1);return true;}
        if(m.hwnd==query&&m.wParam==VK_DOWN){SetFocus(list);return true;}
        if(m.hwnd==list&&m.wParam==VK_DELETE&&page!=Downloads){action(5);return true;}
        if(m.wParam==VK_RETURN){
            if(m.hwnd==query||m.hwnd==list) action(4);
            else SendMessage(m.hwnd,BM_CLICK,0,0);
            return true;
        }
    }
    return false;
}
}
