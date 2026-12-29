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
int hit(int x,int y) {
    if(y>=px(37)) return -1;
    if(x>=width-px(138)) return (width-1-x)/px(46);
    return x>=px(195)&&x<px(222)?3:-1;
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
    box(px(2),4,px(223),33,RGB(60,33,117),14,1);
    label(px(32),19,L"New Tab",ui,RGB(255,255,255));
    label(px(208),19,L"\u00D7",ui);
    label(px(242),19,L"\uE710",icons,accent);

    box(0,37,width,72,RGB(39,29,76));
    box(px(4),40,addressEnd,68,field,21,2);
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
    case WM_SETFOCUS: SetFocus(edit); return 0;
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
            RECT r{0,0,width,px(37)};
            InvalidateRect(w,&r,FALSE);
        }
        return 0;
    }
    case WM_LBUTTONDOWN:
        switch(hit(GET_X_LPARAM(lp),GET_Y_LPARAM(lp))){
        case 0: case 3: PostMessage(w,WM_CLOSE,0,0); break;
        case 1: ShowWindow(w,IsZoomed(w)?SW_RESTORE:SW_MAXIMIZE); break;
        case 2: ShowWindow(w,SW_MINIMIZE); break;
        default: SetFocus(GET_Y_LPARAM(lp)<px(72)?edit:w); break;
        }
        return 0;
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
           (m.wParam=='L'||m.wParam=='A')){
            SetFocus(edit);
            SendMessage(edit,EM_SETSEL,0,-1);
            continue;
        }
        if(m.message==WM_KEYDOWN && m.wParam==VK_RETURN) continue;
        TranslateMessage(&m);
        DispatchMessage(&m);
    }
    DeleteObject(ui); DeleteObject(icons); DeleteObject(fieldBrush);
    return 0;
}

