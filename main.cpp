#include <vector>
#include <string>
#include <algorithm>
#include <windows.h>
#include <windowsx.h>
#include <commctrl.h>

constexpr COLORREF page=RGB(28,27,34), field=RGB(45,37,87), accent=RGB(177,111,255);
HBRUSH fieldBrush=CreateSolidBrush(field);
HWND edit;
HFONT ui, icons;
int dpi=96, width, addressEnd, hover=-1;

int px(int n) { return MulDiv(n,dpi,96); }
HFONT font(int size, LPCWSTR face) {
    return CreateFontW(-px(size),0,0,0,400,0,0,0,DEFAULT_CHARSET,0,0,CLEARTYPE_QUALITY,0,face);
}
void layout(HWND window) {
    RECT r;
    GetClientRect(window,&r);
    width=r.right;
    addressEnd=width-px(width>=px(950)?340:164);
    MoveWindow(edit,px(60),px(45),std::max(1,addressEnd-px(70)),px(19),TRUE);
    InvalidateRect(window,nullptr,FALSE);
}
void scale(HWND window) {
    dpi=GetDpiForWindow(window);
    HFONT old=ui;
    ui=font(14,L"Segoe UI");
    SendMessage(edit,WM_SETFONT,(WPARAM)ui,FALSE);
    DeleteObject(old);
    DeleteObject(icons);
    icons=font(14,L"Segoe MDL2 Assets");
    layout(window);
}
std::vector<std::wstring> tabs(1), closed;
int active=0, first=0, pressed=-1;
int count(){ return int(tabs.size()); }

struct Strip {
    int available=std::max(px(100),width-px(225));
    int visible=std::min(count(),available/px(100));
    int step=std::min(px(225),available/visible);
    int plus=px(4)+visible*step;
    Strip(){
        first=std::clamp(first,std::max(0,active-visible+1),std::min(active,count()-visible));
    }
};
void refresh(HWND w){
    RECT r{0,0,width,px(72)};
    InvalidateRect(w,&r,FALSE);
}
void saveAddress(){
    auto& s=tabs[active];
    s.resize(GetWindowTextLength(edit)+1);
    int n=GetWindowText(edit,s.data(),int(s.size()));
    s.resize(n);
}
void activate(HWND w,int index){
    active=index;
    hover=-1;
    SetWindowText(edit,tabs[active].c_str());
    SetFocus(edit);
    SendMessage(edit,EM_SETSEL,0,-1);
    refresh(w);
}
void newTab(HWND w,bool reopen=false){
    if(reopen && closed.empty()) return;
    saveAddress();
    tabs.emplace_back();
    if(reopen){
        tabs.back().swap(closed.back());
        closed.pop_back();
    }
    activate(w,count()-1);
}
void closeTab(HWND w,int index){
    if(count()==1){ PostMessage(w,WM_CLOSE,0,0); return; }
    saveAddress();
    if(closed.size()==20) closed.erase(closed.begin());
    closed.push_back(std::move(tabs[index]));
    tabs.erase(tabs.begin()+index);
    if(index==active) activate(w,std::min(active,count()-1));
    else {
        if(index<active) --active;
        hover=-1;
        refresh(w);
    }
}
constexpr int add=3, menu=4, tabBase=10;
int hit(int x,int y) {
    if(x<0||x>=width||y<0) return -1;
    if(y>=px(37)) return y<px(72)&&x>=width-px(34)?menu:-1;
    if(x>=width-px(138)) return (width-1-x)/px(46);
    Strip s;
    if(x>=s.plus) return x<s.plus+px(32)?add:-1;
    if(x<px(4)) return -1;
    int offset=x-px(4);
    return tabBase+2*(first+offset/s.step)+(offset%s.step>=s.step-px(30));
}
void showMenu(HWND w){
    HMENU m=CreatePopupMenu();
    AppendMenu(m,0,1,L"New tab\tCtrl+T");
    AppendMenu(m,closed.empty()?MF_GRAYED:0,2,L"Reopen closed tab\tCtrl+Shift+T");
    AppendMenu(m,0,3,L"Close tab\tCtrl+W");
    AppendMenu(m,MF_SEPARATOR,0,nullptr);
    AppendMenu(m,0,4,L"Exit\tAlt+F4");
    POINT p{width-px(5),px(72)};
    ClientToScreen(w,&p);
    int command=TrackPopupMenu(m,TPM_RIGHTALIGN|TPM_RETURNCMD,p.x,p.y,0,w,nullptr);
    DestroyMenu(m);
    if(command==1||command==2) newTab(w,command==2);
    if(command==3) closeTab(w,active);
    if(command==4) PostMessage(w,WM_CLOSE,0,0);
}
void paintHeader(HWND window,HDC dc) {
    HDC h=CreateCompatibleDC(dc);
    HBITMAP buffer=CreateCompatibleBitmap(dc,width,px(72));
    auto previous=SelectObject(h,buffer);
    SetBkMode(h,TRANSPARENT);
    auto box=[&](int x,int y,int right,int bottom,COLORREF color,int radius=0,int stroke=0){
        auto brush=CreateSolidBrush(color);
        auto pen=CreatePen(PS_SOLID,px(stroke),stroke?accent:color);
        auto b=SelectObject(h,brush), p=SelectObject(h,pen);
        RoundRect(h,x,px(y),right,px(bottom),px(radius),px(radius));
        SelectObject(h,b); SelectObject(h,p);
        DeleteObject(brush); DeleteObject(pen);
    };
    auto label=[&](int x,int y,LPCWSTR text,HFONT f,COLORREF color=RGB(229,219,255)){
        SelectObject(h,f);
        SetTextColor(h,color);
        RECT r{x-px(40),px(y-12),x+px(40),px(y+12)};
        DrawText(h,text,-1,&r,DT_CENTER|DT_VCENTER|DT_SINGLELINE);
    };
    box(0,0,width,37,RGB(34,20,58));
    box(width-px(138),0,width,37,RGB(48,28,102));
    box(width-px(46),0,width,37,RGB(81,39,161));
    if(hover>=0 && hover<3)
        box(width-px(46*(hover+1)),0,width-px(46*hover),37,hover?RGB(80,53,142):RGB(196,43,59));
    label(width-px(23),19,L"\uE8BB",icons);
    label(width-px(69),19,IsZoomed(window)?L"\uE923":L"\uE922",icons);
    label(width-px(115),19,L"\uE921",icons);
    Strip s;
    for(int j=0;j<s.visible;++j){
        int i=first+j, id=tabBase+2*i;
        int left=px(4)+j*s.step, right=left+s.step-px(3);
        bool selected=i==active, hot=hover==id||hover==id+1;
        if(selected||hot)
            box(left,4,right,34,selected?RGB(64,36,123):RGB(51,34,83),16,selected);
        else box(right,11,right+px(1),27,RGB(72,52,101));
        if(s.step>=px(128))
            label(left+px(17),19,L"\uE774",icons,selected?RGB(211,174,255):RGB(161,141,196));
        RECT title{left+px(s.step>=px(128)?31:7),px(4),right-px(26),px(34)};
        SelectObject(h,ui);
        SetTextColor(h,selected?RGB(255,255,255):RGB(203,193,222));
        DrawText(h,L"New Tab",-1,&title,DT_VCENTER|DT_SINGLELINE|DT_END_ELLIPSIS);
        if(hover==id+1) box(right-px(24),9,right-px(4),29,RGB(104,72,156),11);
        label(right-px(14),19,L"\u00D7",ui);
    }
    if(hover==add) box(s.plus+px(2),5,s.plus+px(30),33,RGB(74,49,116),14);
    label(s.plus+px(16),19,L"\uE710",icons,RGB(218,173,255));

    box(0,37,width,72,RGB(39,29,76));
    box(px(4),40,addressEnd,68,field,21,GetFocus()==edit?2:0);
    box(px(8),44,px(55),65,RGB(70,60,117),14);
    label(px(22),54,L"\uE721",icons);
    label(px(42),53,L"\u2304",ui);
    label(addressEnd+px(19),54,L"\uE72B",icons,RGB(137,101,176));
    label(addressEnd+px(51),54,L"\uE72A",icons,RGB(137,101,176));
    label(addressEnd+px(83),54,L"\uE72C",icons,accent);
    if(width>=px(950)){
        LPCWSTR tools[]={L"\uE74E",L"\uE8F1",L"\uE734",L"\uE77B",L"\uEA18",L"\uE72E",L"\uE713"};
        for(int i=0;i<7;++i) label(width-px(274-32*i),54,tools[i],icons,i==4?RGB(108,210,149):accent);
    }
    if(hover==menu) box(width-px(32),40,width-px(4),68,RGB(72,49,110),12);
    label(width-px(18),54,L"\uE700",icons,accent);
    BitBlt(dc,0,0,width,px(72),h,0,0,SRCCOPY);
    SelectObject(h,previous);
    DeleteObject(buffer);
    DeleteDC(h);
}
LRESULT CALLBACK procedure(HWND w,UINT msg,WPARAM wp,LPARAM lp) {
    switch(msg){
    case WM_NCCALCSIZE:
        if(wp && IsZoomed(w)){
            MONITORINFO mi{};
            mi.cbSize=sizeof(mi);
            GetMonitorInfo(MonitorFromWindow(w,MONITOR_DEFAULTTONEAREST),&mi);
            ((NCCALCSIZE_PARAMS*)lp)->rgrc[0]=mi.rcWork;
        }
        return 0;
    case WM_CREATE:
        edit=CreateWindowEx(0,L"EDIT",L"",WS_CHILD|WS_VISIBLE|ES_AUTOHSCROLL,
                            0,0,0,0,w,nullptr,GetModuleHandle(nullptr),nullptr);
        if(!edit) return -1;
        SendMessage(edit,EM_SETCUEBANNER,TRUE,(LPARAM)L"Search with Google or enter address");
        scale(w);
        return 0;
    case WM_GETMINMAXINFO:
        ((MINMAXINFO*)lp)->ptMinTrackSize={px(480),px(200)};
        return 0;
    case WM_DPICHANGED:{
        RECT r=*(RECT*)lp;
        scale(w);
        SetWindowPos(w,nullptr,r.left,r.top,r.right-r.left,r.bottom-r.top,SWP_NOZORDER);
        return 0;
    }
    case WM_SIZE: if(edit && wp!=SIZE_MINIMIZED) layout(w); return 0;
    case WM_COMMAND:
        if(HIWORD(wp)==EN_SETFOCUS||HIWORD(wp)==EN_KILLFOCUS) refresh(w);
        return 0;
    case WM_CTLCOLOREDIT:
        SetTextColor((HDC)wp,RGB(240,235,255));
        SetBkColor((HDC)wp,field);
        return (LRESULT)fieldBrush;
    case WM_NCHITTEST:{
        POINT p{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)};
        ScreenToClient(w,&p);
        RECT r;
        GetClientRect(w,&r);
        if(!IsZoomed(w)){
            bool left=p.x<px(4),right=p.x>=r.right-px(4);
            if(p.y<px(4)) return left?HTTOPLEFT:right?HTTOPRIGHT:HTTOP;
            if(p.y>=r.bottom-px(4)) return left?HTBOTTOMLEFT:right?HTBOTTOMRIGHT:HTBOTTOM;
            if(left||right) return left?HTLEFT:HTRIGHT;
        }
        return p.y<px(37)&&hit(p.x,p.y)<0?HTCAPTION:HTCLIENT;
    }
    case WM_MOUSEMOVE:
    case WM_MOUSELEAVE:{
        int next=msg==WM_MOUSELEAVE?-1:hit(GET_X_LPARAM(lp),GET_Y_LPARAM(lp));
        if(next!=hover){
            hover=next;
            TRACKMOUSEEVENT track{sizeof(track),TME_LEAVE,w,0};
            if(next>=0) TrackMouseEvent(&track);
            RECT r{0,0,width,px(72)};
            InvalidateRect(w,&r,FALSE);
        }
        return 0;
    }
    case WM_CAPTURECHANGED: pressed=-1; return 0;
    case WM_MBUTTONDOWN:
    case WM_LBUTTONDOWN:{
        int x=GET_X_LPARAM(lp), y=GET_Y_LPARAM(lp);
        pressed=hit(x,y);
        if(pressed>=0) SetCapture(w);
        else if(msg==WM_LBUTTONDOWN) SetFocus(y<px(72)&&x<addressEnd?edit:w);
        return 0;
    }
    case WM_MBUTTONUP:
    case WM_LBUTTONUP:{
        int id=pressed;
        ReleaseCapture();
        if(id<0||id!=hit(GET_X_LPARAM(lp),GET_Y_LPARAM(lp))) return 0;
        if(id>=tabBase){
            int index=(id-tabBase)/2;
            if(msg==WM_MBUTTONUP||id%2) closeTab(w,index);
            else if(index!=active){ saveAddress(); activate(w,index); }
        } else if(msg==WM_LBUTTONUP){
            switch(id){
            case 0: PostMessage(w,WM_CLOSE,0,0); break;
            case 1: ShowWindow(w,IsZoomed(w)?SW_RESTORE:SW_MAXIMIZE); break;
            case 2: ShowWindow(w,SW_MINIMIZE); break;
            case add: newTab(w); break;
            case menu: showMenu(w); break;
            }
        }
        return 0;
    }
    case WM_ERASEBKGND: return 1;
    case WM_PAINT:{
        PAINTSTRUCT ps;
        HDC dc=BeginPaint(w,&ps);
        RECT r=ps.rcPaint;
        if(r.top<px(72)) paintHeader(w,dc);
        r.top=std::max<int>(r.top,px(72));
        if(r.bottom>r.top) FillRect(dc,&r,(HBRUSH)GetClassLongPtr(w,GCLP_HBRBACKGROUND));
        EndPaint(w,&ps);
        return 0;
    }
    case WM_DESTROY: PostQuitMessage(0); return 0;
    }
    return DefWindowProc(w,msg,wp,lp);
}

int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,PWSTR,int show){
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    WNDCLASS wc{};
    wc.hInstance=instance;
    wc.lpszClassName=L"BrowserShell";
    wc.lpfnWndProc=procedure;
    wc.hCursor=LoadCursor(nullptr,IDC_ARROW);
    wc.hbrBackground=CreateSolidBrush(page);
    if(!RegisterClass(&wc)) return 1;
    HWND w=CreateWindow(wc.lpszClassName,L"Browser",WS_OVERLAPPEDWINDOW|WS_CLIPCHILDREN,
                        CW_USEDEFAULT,CW_USEDEFAULT,CW_USEDEFAULT,CW_USEDEFAULT,
                        nullptr,nullptr,instance,nullptr);
    if(!w) return 2;
    ShowWindow(w,show==SW_SHOWNORMAL?SW_MAXIMIZE:show);
    SetFocus(edit);
    MSG m;
    while(GetMessage(&m,nullptr,0,0)>0){
        if(m.message==WM_KEYDOWN && (GetKeyState(VK_CONTROL)&0x8000) &&
           !(GetKeyState(VK_MENU)&0x8000)){
            bool shift=GetKeyState(VK_SHIFT)&0x8000;
            switch(m.wParam){
            case 'T': newTab(w,shift); continue;
            case 'W': case VK_F4: closeTab(w,active); continue;
            case 'L': case 'A':
                SetFocus(edit);
                SendMessage(edit,EM_SETSEL,0,-1);
                continue;
            case VK_TAB: case VK_NEXT: case VK_PRIOR:{
                bool back=m.wParam==VK_PRIOR||(m.wParam==VK_TAB&&shift);
                saveAddress();
                activate(w,(active+count()+(back?-1:1))%count());
                continue;
            }
            }
            if(m.wParam>='1'&&m.wParam<='9'){
                int index=m.wParam=='9'?count()-1:int(m.wParam-'1');
                if(index<count()){ saveAddress(); activate(w,index); }
                continue;
            }
        }
        if(m.message==WM_KEYDOWN && m.wParam==VK_RETURN) continue;
        TranslateMessage(&m);
        DispatchMessage(&m);
    }
    DeleteObject(ui); DeleteObject(icons); DeleteObject(fieldBrush);
    return 0;
}
