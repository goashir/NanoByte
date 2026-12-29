#pragma once
struct MenuRow { int command; LPCWSTR name; LPCWSTR shortcut; };
constexpr MenuRow actions[]={
    {1,L"New Tab",L"Ctrl+T"},
    {5,L"New Private Tab",L"Ctrl+Shift+P"},
    {2,L"Reopen Closed Tab",L"Ctrl+Shift+T"},
    {3,L"Close Tab",L"Ctrl+W"},
    {0,L"",L""},
    {13,L"History",L"Ctrl+H"},
    {16,L"Toggle Bookmark",L"Ctrl+D"},
    {14,L"Bookmarks",L"Ctrl+B"},
    {15,L"Downloads",L"Ctrl+J"},
    {10,L"Extensions",L"\u203A"},
    {0,L"",L""},
    {6,L"Import Data...",L""},
    {7,L"Export Data...",L""},
    {12,L"Fullscreen",L"F11"},
    {0,L"",L""},
    {8,L"Settings",L""},
    {9,L"Advanced",L"\u203A"},
    {11,L"About",L""},
    {0,L"",L""},
    {4,L"Exit",L"Alt+F4"}
};
namespace actionMenu {
constexpr int count=int(std::size(actions));
struct Layout {
    int edge[count+1]{};
    int width=px(302),height;
    Layout(){
        int y=5;
        for(int i=0;i<count;++i){
            edge[i]=px(y);
            y+=actions[i].command?28:9;
        }
        edge[count]=px(y);
        height=px(y+5);
    }
    bool enabled(int i) const {
        return i>=0&&i<count&&actions[i].command&&(actions[i].command!=2||!closed.empty());
    }
    int hit(int x,int y) const {
        if(x<0||x>=width) return -1;
        for(int i=0;i<count;++i)
            if(y>=edge[i]&&y<edge[i+1]&&enabled(i)) return i;
        return -1;
    }
};
struct Popup {
    Layout layout;
    int hot=-1,pressed=-1,result=0;
    bool done=false;
    void paint(HDC target){
        using namespace Gdiplus;
        int W=layout.width,H=layout.height;
        HDC h=CreateCompatibleDC(target);
        HBITMAP buffer=CreateCompatibleBitmap(target,W,H);
        auto old=SelectObject(h,buffer);
        {
            Graphics g(h);
            g.SetSmoothingMode(SmoothingModeAntiAlias);
            g.SetTextRenderingHint(TextRenderingHintClearTypeGridFit);
            g.Clear(Color(0xff2d2456));
            auto rounded=[&](int x,int y,int w,int ht,int radius,bool border){
                GraphicsPath path;
                int d=px(2*radius);
                path.AddArc(x,y,d,d,180.f,90.f);
                path.AddArc(x+w-d,y,d,d,270.f,90.f);
                path.AddArc(x+w-d,y+ht-d,d,d,0.f,90.f);
                path.AddArc(x,y+ht-d,d,d,90.f,90.f);
                path.CloseFigure();
                if(border){
                    Pen outline(0xff706493);
                    g.DrawPath(&outline,&path);
                }else{
                    SolidBrush fill(0xff493d73);
                    g.FillPath(&fill,&path);
                }
            };
            rounded(0,0,W-1,H-1,8,true);
            Font face(L"Segoe UI",float(px(12)),FontStyleRegular,UnitPixel);
            StringFormat fmt;
            fmt.SetLineAlignment(StringAlignmentCenter);
            fmt.SetFormatFlags(StringFormatFlagsNoWrap);
            for(int i=0;i<count;++i){
                auto& item=actions[i];
                int top=layout.edge[i],bottom=layout.edge[i+1],cy=(top+bottom)/2;
                if(!item.command){
                    SolidBrush line(i==4?0xffbe80ef:0xff594e81);
                    g.FillRectangle(&line,px(5),cy,W-2*px(5),1);
                    continue;
                }
                if(i==hot) rounded(px(5),top,W-2*px(5),bottom-top,5,false);
                RectF rect(float(px(13)),float(top),float(W-2*px(13)),float(bottom-top));
                SolidBrush fg(layout.enabled(i)?0xfffaf8ff:0xffa097ba);
                SolidBrush hint(layout.enabled(i)?0xffc2b9ec:0xffa097ba);
                fmt.SetAlignment(StringAlignmentNear);
                g.DrawString(item.command==12&&full?L"Exit Fullscreen":item.name,-1,&face,rect,&fmt,&fg);
                if(item.shortcut[0]==L'\u203A'){
                    Pen arrow(0xffaaa1ca,1.2f);
                    int x=W-px(23);
                    g.DrawLine(&arrow,x,cy-px(5),x+px(5),cy);
                    g.DrawLine(&arrow,x+px(5),cy,x,cy+px(5));
                }else{
                    fmt.SetAlignment(StringAlignmentFar);
                    g.DrawString(item.shortcut,-1,&face,rect,&fmt,&hint);
                }
            }
        }
        BitBlt(target,0,0,W,H,h,0,0,SRCCOPY);
        SelectObject(h,old);
        DeleteObject(buffer);
        DeleteDC(h);
    }
};
LRESULT CALLBACK proc(HWND window,UINT msg,WPARAM wp,LPARAM lp){
    if(msg==WM_NCCREATE)
        SetWindowLongPtr(window,GWLP_USERDATA,(LONG_PTR)((CREATESTRUCT*)lp)->lpCreateParams);
    auto p=(Popup*)GetWindowLongPtr(window,GWLP_USERDATA);
    if(!p) return DefWindowProc(window,msg,wp,lp);
    switch(msg){
    case WM_ERASEBKGND: return 1;
    case WM_PAINT:{
        PAINTSTRUCT ps;
        auto h=BeginPaint(window,&ps);
        p->paint(h);
        EndPaint(window,&ps);
        return 0;
    }
    case WM_MOUSEMOVE:
    case WM_LBUTTONDOWN:
    case WM_LBUTTONUP:{
        int x=GET_X_LPARAM(lp),y=GET_Y_LPARAM(lp);
        int i=p->layout.hit(x,y);
        if(p->hot!=i){p->hot=i; InvalidateRect(window,nullptr,FALSE);}
        if(msg==WM_LBUTTONDOWN){
            p->pressed=i;
            if(x<0||y<0||x>=p->layout.width||y>=p->layout.height) p->done=true;
        }
        if(msg==WM_LBUTTONUP&&i>=0&&i==p->pressed){
            p->result=actions[i].command;
            p->done=true;
        }
        return 0;
    }
    case WM_CAPTURECHANGED: case WM_CANCELMODE: case WM_RBUTTONDOWN: case WM_DESTROY:
        p->done=true; return 0;
    }
    return DefWindowProc(window,msg,wp,lp);
}
}
int trackActions(HWND owner,POINT anchor){
    using namespace actionMenu;
    WNDCLASS wc{};
    wc.hInstance=GetModuleHandle(nullptr);
    wc.lpszClassName=L"BrowserActions";
    wc.lpfnWndProc=proc;
    wc.hCursor=LoadCursor(nullptr,IDC_ARROW);
    RegisterClass(&wc);
    Popup popup;
    auto& l=popup.layout;
    MONITORINFO mi{};
    mi.cbSize=sizeof(mi);
    GetMonitorInfo(MonitorFromWindow(owner,MONITOR_DEFAULTTONEAREST),&mi);
    auto area=full?mi.rcMonitor:mi.rcWork;
    int x=std::max<int>(area.left,anchor.x-l.width);
    int y=std::max<int>(area.top,std::min(anchor.y,area.bottom-l.height));
    HWND window=CreateWindowEx(WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE,wc.lpszClassName,L"Menu",WS_POPUP,
                               x,y,l.width,l.height,owner,nullptr,wc.hInstance,&popup);
    if(!window) return 0;
    auto region=CreateRoundRectRgn(0,0,l.width+1,l.height+1,px(16),px(16));
    if(!SetWindowRgn(window,region,FALSE)) DeleteObject(region);
    ShowWindow(window,SW_SHOWNOACTIVATE);
    UpdateWindow(window);
    SetCapture(window);
    MSG m{};
    while(!popup.done&&GetCapture()==window){
        int status=GetMessage(&m,nullptr,0,0);
        if(status<=0){if(!status) PostQuitMessage(int(m.wParam)); break;}
        if(m.message==WM_KEYDOWN||m.message==WM_SYSKEYDOWN){
            if(m.wParam==VK_ESCAPE||m.message==WM_SYSKEYDOWN) break;
            if(m.wParam==VK_RETURN&&l.enabled(popup.hot)){
                popup.result=actions[popup.hot].command;
                break;
            }
            if(m.wParam==VK_UP||m.wParam==VK_DOWN){
                int dir=m.wParam==VK_UP?-1:1;
                if(popup.hot<0&&dir<0) popup.hot=0;
                do popup.hot=(popup.hot+dir+actionMenu::count)%actionMenu::count;
                while(!l.enabled(popup.hot));
                InvalidateRect(window,nullptr,FALSE);
            }
            continue;
        }
        DispatchMessage(&m);
    }
    if(GetCapture()==window) ReleaseCapture();
    DestroyWindow(window);
    if(IsWindow(owner)) refresh(owner);
    return popup.result;
}
