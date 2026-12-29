#include "controls.h"
#include "../storage/download.h"
#include "../navigation.h"
#include <shlobj.h>
#include <process.h>
#include <atomic>

namespace library {
constexpr LPCWSTR names[]={L"Downloads",L"Bookmarks",L"History"};
HWND owner, pane, query, list, buttons[7];
HFONT small;
HBRUSH bg, surface;
Page page;
void recolor(){
    if(!pane) return;
    DeleteObject(bg);DeleteObject(surface);
    bg=CreateSolidBrush(appearance::color(RGB(42,34,68)));
    surface=CreateSolidBrush(appearance::color(RGB(34,29,53)));
}
struct Entry {
    std::wstring name, detail, value;
    ULONGLONG time=0;
    Identity task=0;
};
struct Files {
    std::wstring folder;
    std::vector<Entry> rows;
    bool failed=false;
};
Files files;
bool loading=false;
std::vector<Entry> items;
ULONGLONG demoStart=0;
int percent(){return int(std::min<ULONGLONG>(100,(GetTickCount64()-demoStart)/100));}
std::wstring progressText(){
    if(percent()>=100) return L"Completed   /   100%   /   Simulation";
    return std::to_wstring(percent())+L"%   /   2.4 MB/s   /   In progress (simulation)";
}
void simulate(HWND w){
    demoStart=GetTickCount64();
    if(!visible()||page!=Downloads) show(w,Downloads);
    filter();
    SetTimer(pane,1,125,nullptr);
}

// The thread and pane each own a reference. A discarded completion message
// never owns heap memory and cannot leak its payload on shutdown.
struct ScanResult {
    Files files;
    std::atomic<bool> finished=false;
};
struct ScanJob { HWND target; std::shared_ptr<ScanResult> result; };
std::shared_ptr<ScanResult> pending;
unsigned __stdcall scan(void* arg){
    std::unique_ptr<ScanJob> job(static_cast<ScanJob*>(arg));
    auto data=&job->result->files;
    PWSTR path=nullptr;
    if(SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Downloads,KF_FLAG_DEFAULT,nullptr,&path))){
        data->folder=path;
        CoTaskMemFree(path);
        WIN32_FIND_DATA fd{};
        HANDLE search=FindFirstFileW((data->folder+L"\\*").c_str(),&fd);
        if(search!=INVALID_HANDLE_VALUE){
            do{
                if(fd.dwFileAttributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_HIDDEN|FILE_ATTRIBUTE_SYSTEM)) continue;
                if(std::wstring_view(fd.cFileName).starts_with(L"NB-")&&std::wstring_view(fd.cFileName).ends_with(L".download.part"))continue;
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
                data->rows.push_back({fd.cFileName,std::wstring(L"Local file  /  ")+detail,data->folder+L"\\"+fd.cFileName,stamp});
            }while(FindNextFileW(search,&fd));
            FindClose(search);
        }else data->failed=GetLastError()!=ERROR_FILE_NOT_FOUND;
        std::sort(data->rows.begin(),data->rows.end(),[](auto& a,auto& b){return a.time>b.time;});
    }else data->failed=true;
    job->result->finished.store(true);
    PostMessage(job->target,ready,0,0);
    return 0;
}
void reload(){
    if(loading) return;
    pending=std::make_shared<ScanResult>();
    auto job=new ScanJob{owner,pending};
    auto thread=_beginthreadex(nullptr,0,scan,job,0,nullptr);
    loading=thread!=0;
    if(thread) CloseHandle((HANDLE)thread);
    else {delete job;pending.reset();files.failed=true;}
}
void complete(){
    if(!pending||!pending->finished.load()) return;
    files=std::move(pending->files);
    pending.reset();
    loading=false;
    if(visible()&&page==Downloads) filter();
}
Identity selectedTask(){
    int i=SendMessage(list,LB_GETCURSEL,0,0);
    return i>=0&&i<int(items.size())?items[i].task:0;
}
void updateActions(){
    if(page!=Downloads)return;
    auto task=downloads::row(selectedTask());
    SetWindowText(buttons[4],task.id?task.action.c_str():L"Show in folder");
    SetWindowText(buttons[5],task.id?L"Cancel task":L"Open folder");
    EnableWindow(buttons[5],task.id||!files.folder.empty());
}
void downloaded(BrowserEvent e){
    if(e.value==1&&visible()&&page==Downloads)reload();
}
void tickDownloads(){
    if(!downloads::poll())return;
    if(visible()&&page==Downloads)filter();
}
void filter(){
    auto selected=selectedTask();
    auto top=SendMessage(list,LB_GETTOPINDEX,0,0);
    wchar_t text[512]{};
    GetWindowText(query,text,512);
    std::wstring term=text;
    items.clear();
    auto add=[&](const Entry& e){
        if(contains(e.name,term)||contains(e.detail,term)) items.push_back(e);
    };
    if(page==Downloads){
        for(auto& job:downloads::rows())add({job.name,job.detail,L"",0,job.id});
        if(demoStart) add({L"Example.zip   /   24 MB",progressText(),L""});
        for(auto& file:files.rows) add(file);
    }else if(page==Bookmarks){
        for(auto& url:marks()){
            add({savedTitle(url),url,url});
        }
    }else{
        std::wstring day;
        for(auto& h:browser().history.rows){
            if(!contains(h.title,term)&&!contains(h.url,term)) continue;
            if(h.day!=day){day=h.day; items.push_back({day,L"",L""});}
            items.push_back({h.title,h.url,h.url});
        }
    }
    SendMessage(list,WM_SETREDRAW,FALSE,0);
    SendMessage(list,LB_SETCOUNT,items.size(),0);
    int choice=items.size()>1&&page==History&&items.front().value.empty()?1:0;
    for(int i=0;selected&&i<int(items.size());i++)if(items[i].task==selected)choice=i;
    SendMessage(list,LB_SETCURSEL,choice,0);
    SendMessage(list,LB_SETTOPINDEX,selected?top:0,0);
    SendMessage(list,WM_SETREDRAW,TRUE,0);
    RedrawWindow(list,nullptr,nullptr,RDW_INVALIDATE|RDW_ERASE|RDW_FRAME);
    RECT caption{0,px(82),width,px(112)};
    InvalidateRect(pane,&caption,FALSE);
    EnableWindow(buttons[4],!items.empty());
    EnableWindow(buttons[5],page==Downloads?!files.folder.empty():!items.empty());
    updateActions();
}
void arrange(){
    if(!pane||!query) return;
    RECT r;
    GetClientRect(owner,&r);
    int W=std::min(width,px(438)), Y=r.bottom>=px(375)?px(96):0;
    int H=r.bottom-Y, gap=px(12), col=(W-gap*2)/3;
    MoveWindow(pane,width-W,Y,W,H,FALSE);
    for(int i=0;i<3;i++) MoveWindow(buttons[i],gap+col*i,px(11),col-px(3),px(32),FALSE);
    MoveWindow(query,px(18),px(56),W-px(88),px(22),FALSE);
    MoveWindow(buttons[3],W-px(54),px(50),px(41),px(32),FALSE);
    MoveWindow(list,gap,px(112),W-2*gap,std::max(px(30),H-px(162)),FALSE);
    for(int i=0;i<3;i++) MoveWindow(buttons[4+i],gap+col*i,H-px(41),col-px(3),px(31),FALSE);
    if(!small||(HFONT)SendMessage(query,WM_GETFONT,0,0)!=ui){
        for(auto h:{query,list}) SendMessage(h,WM_SETFONT,(WPARAM)ui,FALSE);
        SendMessage(list,LB_SETITEMHEIGHT,0,px(54));
        DeleteObject(small);
        small=typeface.create();
    }
    RedrawWindow(pane,nullptr,nullptr,RDW_INVALIDATE|RDW_ALLCHILDREN);
}
bool changing=false;
void selectPage(Page p){
    changing=true;
    page=p;
    SetWindowText(buttons[4],p==Downloads?L"Show in folder":L"New tab");
    SetWindowText(buttons[5],p==Downloads?L"Open folder":L"Remove");
    SetWindowText(buttons[6],p==History?L"Clear history":p==Bookmarks?L"Manage":L"Refresh");
    if(p==Downloads){
        reload();
        SetWindowText(buttons[6],L"Download URL");
        SetTimer(pane,82,300,nullptr);
    }else KillTimer(pane,82);
    SetWindowText(query,L"");
    changing=false;
    filter();
    RedrawWindow(pane,nullptr,nullptr,RDW_INVALIDATE|RDW_ALLCHILDREN);
    SetFocus(query);
}
void hide(){
    KillTimer(pane,82);
    ShowWindow(pane,SW_HIDE);
    SetFocus(owner);
}
void action(int id){
    if(id<3){ selectPage(Page(id)); return; }
    if(id==3){hide();return;}
    if(id==6){
        if(page==Bookmarks){hide();bookmarkTree(owner);return;}
        if(page==History){
            if(MessageBox(pane,L"Clear all history, including sample sites?",L"History",MB_YESNO|MB_DEFBUTTON2)!=IDYES) return;
            if(!clearHistory()){
                MessageBox(pane,L"Could not clear history.",L"History",MB_ICONWARNING); return;
            }
        }else if(page==Downloads){
            downloads::begin(pane);
            SetWindowText(buttons[6],L"Download URL");
        }
        filter();
        return;
    }
    if(page==Downloads&&id>=4&&selectedTask()){
        downloads::control(selectedTask(),id==5);
        tickDownloads();updateActions();return;
    }
    if(id==5&&page==Downloads){
        if(!files.folder.empty()) ShellExecuteW(pane,L"open",files.folder.c_str(),nullptr,nullptr,SW_SHOW);
        return;
    }
    int index=SendMessage(list,LB_GETCURSEL,0,0);
    if(index<0||index>=int(items.size())) return;
    auto value=items[index].value;
    if(value.empty()) return;
    if(page==Downloads){
        PIDLIST_ABSOLUTE pid=ILCreateFromPathW(value.c_str());
        if(!pid||FAILED(SHOpenFolderAndSelectItems(pid,0,nullptr,0)))
            MessageBox(pane,L"File unavailable. Refresh the list.",L"Downloads",MB_ICONWARNING);
        if(pid) ILFree(pid);
    }else if(id==4){
        hide();
        bool priv=tabs[active].privateMode;
        newTab(owner,false,priv);
        navigate(owner,value);
    }else{
        if(page==Bookmarks){
            marks().erase(value);
            saveMarks(owner);
            InvalidateRect(owner,nullptr,FALSE);
            refresh(owner);
        }else{
            if(!deleteSite(value)) return;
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
        SetDCBrushColor(h,d.itemState&ODS_SELECTED?appearance::color(RGB(114,83,179)):on?appearance::color(RGB(92,62,151)):appearance::color(RGB(58,48,90)));
        SelectObject(h,brush);
        SelectObject(h,GetStockObject(NULL_PEN));
        RoundRect(h,r.left,r.top,r.right,r.bottom,px(14),px(14));
        wchar_t text[64]{};
        GetWindowText(d.hwndItem,text,64);
        label(h,r,text,ui,d.itemState&ODS_DISABLED?appearance::color(RGB(158,147,180)):appearance::color(RGB(250,246,255)),DT_CENTER);
        if(d.itemState&ODS_FOCUS) DrawFocusRect(h,&r);
    }else if(d.itemID<items.size()){
        auto& e=items[d.itemID];
        SetDCBrushColor(h,d.itemState&ODS_SELECTED?appearance::color(RGB(68,53,106)):appearance::color(RGB(34,29,53)));
        FillRect(h,&r,brush);
        if(page==History&&e.value.empty()){
            FillRect(h,&r,bg);
            r.left+=px(14);
            label(h,r,e.name.c_str(),ui,appearance::color(RGB(199,166,255)));
            RestoreDC(h,saved);return;
        }
        if(page==Downloads&&e.value.empty()){
            int amount=percent();
            if(e.task){
                auto task=downloads::row(e.task);
                e.name=task.name;e.detail=task.detail;amount=task.percent;
            }else e.detail=progressText();
            RECT bar{r.left,r.bottom-px(3),r.left+(r.right-r.left)*amount/100,r.bottom};
            SetDCBrushColor(h,appearance::color(RGB(166,128,255)));
            FillRect(h,&bar,brush);
        }
        int x=r.left+px(11),y=r.top+px(17);
        auto image=page==Downloads?nullptr:favicon(host(e.value));
        if(image){
            Gdiplus::Graphics g(h);
            g.DrawImage(image,x,y,px(19),px(19));
        }else{
            RECT icon{x,r.top,x+px(21),r.bottom};
            label(h,icon,page==Bookmarks?L"\u2605":page==History?L"\u25F7":L"\u2193",ui,
                  page==Bookmarks?appearance::color(RGB(255,201,93)):appearance::color(RGB(187,157,255)),DT_CENTER);
        }
        r.left+=px(42); r.right-=px(10);
        RECT firstLine=r;
        firstLine.top+=px(4);
        firstLine.bottom=r.top+px(28);
        label(h,firstLine,e.name.c_str(),ui,appearance::color(RGB(246,242,255)));
        r.top+=px(25); r.bottom-=px(5);
        label(h,r,e.detail.c_str(),small,appearance::color(RGB(165,193,226)));
    }
    RestoreDC(h,saved);
}
LRESULT CALLBACK proc(HWND w,UINT msg,WPARAM wp,LPARAM lp){
    switch(msg){
    case WM_CONTEXTMENU:
        if(page==Downloads&&(HWND)wp==list){
            POINT pt{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)};
            if(pt.x==-1&&pt.y==-1)GetCursorPos(&pt);
            POINT local=pt;ScreenToClient(list,&local);
            auto hit=SendMessage(list,LB_ITEMFROMPOINT,0,MAKELPARAM(local.x,local.y));
            if(!HIWORD(hit))SendMessage(list,LB_SETCURSEL,LOWORD(hit),0);
            downloads::options(owner,selectedTask(),pt);
            tickDownloads();updateActions();return 0;
        }
        break;
    case WM_TIMER:
        if(wp==82){
            tickDownloads();
            if(downloads::pending()&&visible()&&!IsIconic(owner)){
                RECT line{0,px(83),width,px(110)};
                InvalidateRect(w,&line,FALSE);
                InvalidateRect(list,nullptr,FALSE);
            }
            return 0;
        }
        if(percent()>=100) KillTimer(w,1);
        if(page==Downloads) InvalidateRect(list,nullptr,FALSE);
        return 0;
    case WM_COMMAND:
        if(!changing&&(HWND)lp==query&&HIWORD(wp)==EN_CHANGE) filter();
        else if((HWND)lp==list&&HIWORD(wp)==LBN_SELCHANGE) updateActions();
        else if((HWND)lp==list&&HIWORD(wp)==LBN_DBLCLK) action(4);
        else if(LOWORD(wp)>=100&&LOWORD(wp)<=106&&HIWORD(wp)==BN_CLICKED) action(LOWORD(wp)-100);
        return 0;
    case WM_DRAWITEM: draw(*(DRAWITEMSTRUCT*)lp); return TRUE;
    case WM_MEASUREITEM: ((MEASUREITEMSTRUCT*)lp)->itemHeight=px(54); return TRUE;
    case WM_CTLCOLORLISTBOX:
    case WM_CTLCOLOREDIT:
        SetTextColor((HDC)wp,appearance::color(RGB(240,232,255)));
        SetBkColor((HDC)wp,appearance::color(RGB(34,29,53)));
        return (LRESULT)surface;
    case WM_ERASEBKGND: return 1;
    case WM_PRINTCLIENT:
    case WM_PAINT:{
        PAINTSTRUCT ps{};
        auto h=msg==WM_PAINT?BeginPaint(w,&ps):(HDC)wp;
        int saved=SaveDC(h);
        RECT r;
        GetClientRect(w,&r);
        FillRect(h,&r,bg);
        RECT box{px(12),px(50),r.right-px(60),px(82)};
        FillRect(h,&box,surface);
        std::wstring caption=page==Downloads?L"Windows Downloads":page==Bookmarks&&tabs[active].privateMode?L"Private bookmarks":names[page];
        caption+=L"   \u00B7   "+std::to_wstring(items.size());
        if(page==Downloads&&loading) caption=L"Reading Downloads...";
        else if(page==Downloads&&files.failed) caption=L"Downloads folder unavailable";
        else if(items.empty()) caption+=L"   \u00B7   No items";
        if(page==Downloads&&!downloads::status().empty()) caption=downloads::status()+L"   /   Right-click for options";
        RECT line{px(16),px(84),r.right,px(110)};
        label(h,line,caption.c_str(),small,appearance::color(RGB(195,180,224)));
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
        bg=CreateSolidBrush(appearance::color(RGB(42,34,68)));
        surface=CreateSolidBrush(appearance::color(RGB(34,29,53)));
        WNDCLASS wc{};
        wc.lpfnWndProc=proc; wc.hInstance=GetModuleHandle(nullptr);
        wc.hCursor=LoadCursor(nullptr,IDC_ARROW);
        wc.lpszClassName=L"BrowserLibrary";
        RegisterClass(&wc);
        pane=CreateWindowEx(WS_EX_CONTROLPARENT|WS_EX_COMPOSITED,wc.lpszClassName,L"Library",WS_CHILD|WS_CLIPCHILDREN,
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
    selectPage(p);
    SetWindowPos(pane,HWND_TOP,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_SHOWWINDOW);
    SetFocus(query);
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
        if(m.hwnd==list&&selectedTask()&&(m.wParam==VK_SPACE||m.wParam==VK_DELETE)){action(m.wParam==VK_SPACE?4:5);return true;}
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
