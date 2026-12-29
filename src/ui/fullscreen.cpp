#include "controls.h"

bool full=false, header=true, liveTitles=true;
WINDOWPLACEMENT previousPlacement{};
ULONGLONG noticeStart=0;
bool hidePending=false;
RECT noticeBounds(){
    int left=(width-px(288))/2;
    return {left,0,left+px(288),px(66)};
}
void stopNotice(HWND w){
    KillTimer(w,noticeTimer);
    noticeStart=0;
}
void cancelHide(HWND w){
    if(hidePending) KillTimer(w,hideTimer);
    hidePending=false;
}
void scheduleHide(HWND w){
    if(full&&header&&!hidePending)
        hidePending=SetTimer(w,hideTimer,180,nullptr)!=0;
}
void drawNotice(HDC dc,int left,int top){
    float t=!animations?0.f:std::clamp((float(GetTickCount64()-noticeStart)-1700)/400,0.f,1.f);
    int y=top+px(18)-int(px(72)*t*t);
    Gdiplus::Graphics g(dc);
    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    Gdiplus::SolidBrush bg(appearance::paint(0xff393248)),fg(appearance::paint(0xfff6f1ff));
    int x=left+px(2);
    Gdiplus::GraphicsPath path;
    path.AddArc(x,y,px(44),px(44),90.f,180.f);
    path.AddArc(x+px(240),y,px(44),px(44),270.f,180.f);
    path.CloseFigure();
    g.FillPath(&bg,&path);
    Gdiplus::Font f(typeface.body.lfFaceName,float(typeface.bodyPx+px(3)),0,Gdiplus::UnitPixel);
    Gdiplus::StringFormat fmt;
    fmt.SetAlignment(Gdiplus::StringAlignmentCenter);
    fmt.SetLineAlignment(Gdiplus::StringAlignmentCenter);
    g.DrawString(L"Press F11 to exit full screen",-1,&f,Gdiplus::RectF(x,y,px(284),px(44)),&fmt,&fg);
}
void reveal(HWND w,bool show){
    cancelHide(w);
    if(!full||header==show) return;
    if(show) stopNotice(w);
    header=show;
    hover=-1;
    if(!show) SetFocus(w);
    ShowWindow(edit,show?SW_SHOWNA:SW_HIDE);
    RECT r{0,0,width,px(bookmarksBar?128:96)};
    InvalidateRect(w,&r,FALSE);
}
void fullscreen(HWND w){
    if(!full){
        previousPlacement.length=sizeof(previousPlacement);
        GetWindowPlacement(w,&previousPlacement);
        MONITORINFO mi{};
        mi.cbSize=sizeof(mi);
        GetMonitorInfo(MonitorFromWindow(w,MONITOR_DEFAULTTONEAREST),&mi);
        full=true;
        reveal(w,false);
        SetWindowLongPtr(w,GWL_STYLE,WS_VISIBLE|WS_POPUP|WS_CLIPCHILDREN);
        RECT r=mi.rcMonitor;
        SetWindowPos(w,HWND_TOP,r.left,r.top,r.right-r.left,r.bottom-r.top,SWP_FRAMECHANGED);
        noticeStart=GetTickCount64();
        if(!SetTimer(w,noticeTimer,1700,nullptr)) noticeStart=0;
    }else{
        stopNotice(w);
        reveal(w,true);
        full=false;
        SetWindowLongPtr(w,GWL_STYLE,WS_VISIBLE|WS_OVERLAPPEDWINDOW|WS_CLIPCHILDREN);
        SetWindowPlacement(w,&previousPlacement);
        SetWindowPos(w,nullptr,0,0,0,0,SWP_FRAMECHANGED|SWP_NOMOVE|SWP_NOSIZE|SWP_NOZORDER);
    }
    InvalidateRect(w,nullptr,FALSE);
}
