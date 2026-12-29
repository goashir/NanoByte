#include "permissions.h"
#include "controls.h"
#include "surface.h"
#include "../navigation.h"

namespace permissions {
namespace {
struct Permission { LPCWSTR name,icon; };
constexpr Permission catalogue[]={
    {L"Microphone",L"\uE720"},{L"Camera",L"\uE722"},
    {L"Push notifications",L"\uEA8F"},{L"Location",L"\uE707"},
    {L"Screen sharing",L"\uE7F4"},{L"Notifications",L"\uE7F4"},
    {L"Audio output",L"\uE767"},{L"Autoplay media",L"\uE768"},
    {L"Read clipboard",L"\uE77F"},{L"Write clipboard",L"\uE8C8"},
    {L"Pop-up windows",L"\uE8A7"},{L"Switch to this tab",L"\uE8A7"},
    {L"Override shortcuts",L"\uE765"},{L"Install add-ons",L"\uE74C"},
    {L"Install web apps",L"\uE896"},{L"Cookies",L"\uE72E"},
    {L"Persistent storage",L"\uE74E"},{L"Site storage access",L"\uE8B7"},
    {L"Top-level storage access",L"\uE8B7"},{L"Bluetooth",L"\uE702"},
    {L"MIDI devices",L"\uE8D6"},{L"Virtual reality",L"\uE7F4"},
    {L"Local network",L"\uE701"},{L"Loopback network",L"\uE774"},
    {L"Local fonts",L"\uE8D2"},{L"Keep screen awake",L"\uE706"},
    {L"Control shared surface",L"\uE7F4"},{L"Payment handler",L"\uE8C7"},
    {L"Background sync",L"\uE895"},{L"Periodic sync",L"\uE895"},
    {L"Accelerometer",L"\uE9D9"},{L"Gyroscope",L"\uE9D9"},
    {L"Magnetometer",L"\uE9D9"},{L"Ambient light",L"\uE706"},
    {L"Compute pressure",L"\uE9D9"},{L"USB devices",L"\uE88E"},
    {L"Serial ports",L"\uE88E"},{L"Human interface devices",L"\uE765"},
    {L"File system access",L"\uE8B7"},{L"Window management",L"\uE8A7"}
};
HWND panel=nullptr;
int firstRow=0,rows=0,hot=-1,down=-1,focus=-1;
ULONGLONG started=0;
constexpr int top=82,rowHeight=43;
auto& requests(){return tabs[active].permissions;}
int size(){return int(requests().size());}
int footer(){return top+rows*rowHeight;}
RECT bounds(int x,int y,int width,int height){return {px(x),px(y),px(x+width),px(y+height)};}
RECT control(int id){
    if(id==0) return bounds(341,13,28,28);
    if(id==1||id==2) return bounds(id==1?298:336,footer()+6,32,28);
    return bounds(id%2?305:239,top+((id-4)/2-firstRow)*rowHeight+6,59,30);
}
int hit(POINT p){
    for(int id:{0,1,2}){
        if((id==1&&!firstRow)||(id==2&&firstRow+rows>=size())) continue;
        RECT r=control(id);if(PtInRect(&r,p)) return id;
    }
    for(int id=4+2*firstRow;id<4+2*std::min(firstRow+rows,size());id++){
        RECT r=control(id);if(PtInRect(&r,p)) return id;
    }
    return -1;
}
void paint(HDC target){
    static Surface surface;
    int W=px(380),H=px(footer()+42);
    HDC dc=surface.acquire(target,W,H);
    if(!dc) return;
    int saved=SaveDC(dc);
    SelectObject(dc,GetStockObject(DC_BRUSH));
    SelectObject(dc,GetStockObject(NULL_PEN));
    SetBkMode(dc,TRANSPARENT);
    auto color=appearance::color;
    auto ink=color(RGB(245,242,255)),sub=color(RGB(185,175,209)),accent=color(RGB(201,165,255));
    auto fill=[&](RECT r,COLORREF c,int radius=0){
        SetDCBrushColor(dc,c);
        if(radius) RoundRect(dc,r.left,r.top,r.right,r.bottom,px(radius*2),px(radius*2));
        else FillRect(dc,&r,(HBRUSH)GetStockObject(DC_BRUSH));
    };
    auto label=[&](RECT r,LPCWSTR text,COLORREF c,bool center=false,HFONT font=nullptr){
        SelectObject(dc,font?font:ui);SetTextColor(dc,c);
        DrawTextW(dc,text,-1,&r,DT_SINGLELINE|DT_VCENTER|DT_END_ELLIPSIS|DT_NOPREFIX|(center?DT_CENTER:DT_LEFT));
    };
    HFONT symbols=CreateFontW(-px(17),0,0,0,FW_NORMAL,0,0,0,DEFAULT_CHARSET,0,0,CLEARTYPE_QUALITY,0,L"Segoe MDL2 Assets");
    fill({0,0,W,H},color(RGB(110,92,151)));
    fill({1,1,W-1,H-1},color(RGB(42,35,65)),11);
    fill(bounds(16,14,42,42),color(RGB(77,55,119)),12);
    label(bounds(16,14,42,42),L"\uEA18",ink,true,symbols);
    auto& location=tabs[active].location;
    auto origin=location==L"about:permissions"?std::wstring(L"Permission preview"):host(location);
    label(bounds(70,9,264,25),origin.c_str(),ink);
    label(bounds(70,33,268,22),L"Allow these permissions?",sub);
    label(control(0),L"\u00D7",hot==0?ink:sub,true);
    fill(bounds(16,71,348,1),color(RGB(75,62,99)));
    for(int i=firstRow;i<std::min(firstRow+rows,size());i++){
        auto item=requests()[i];
        auto& spec=catalogue[item.kind];
        int y=top+(i-firstRow)*rowHeight;
        label(bounds(14,y,30,rowHeight),spec.icon,accent,true,symbols);
        label(bounds(51,y,182,rowHeight),spec.name,ink);
        for(int j=0;j<2;j++){
            int id=4+i*2+j;
            bool selected=item.answer==j+1;
            auto r=control(id);
            if(focus==id){fill(r,accent,10);InflateRect(&r,-px(2),-px(2));}
            if(down==id) InflateRect(&r,-px(2),-px(2));
            fill(r,selected?(j?RGB(159,52,84):RGB(23,118,92)):
                 hot==id?color(RGB(86,65,136)):color(RGB(61,52,88)),8);
            label(r,j?(selected?L"✓ No":L"No"):(selected?L"✓ Yes":L"Yes"),selected?RGB(255,255,255):ink,true);
        }
    }
    fill(bounds(16,footer(),348,1),color(RGB(75,62,99)));
    label(bounds(18,footer()+4,190,32),L"Offline simulation",sub);
    if(size()>rows){
        auto range=std::to_wstring(firstRow+1)+L"–"+std::to_wstring(firstRow+rows)+L" / "+std::to_wstring(size());
        label(bounds(187,footer()+5,106,30),range.c_str(),sub,true);
        if(firstRow) label(control(1),L"\uE70E",hot==1?ink:accent,true,symbols);
        if(firstRow+rows<size()) label(control(2),L"\uE70D",hot==2?ink:accent,true,symbols);
    }
    RestoreDC(dc,saved);
    DeleteObject(symbols);
    BitBlt(target,0,0,W,H,dc,0,0,SRCCOPY);
}
void scroll(int delta){
    firstRow=std::clamp(firstRow+delta,0,std::max(0,size()-rows));
    hot=down=focus=-1;
    InvalidateRect(panel,nullptr,FALSE);
}
void choose(int id){
    if(id==0){dismiss();return;}
    if(id==1||id==2){scroll(id==1?-rows:rows);return;}
    int index=(id-4)/2;
    if(id<4||index>=size()) return;
    auto& decision=requests()[index];
    decision.answer=1+id%2;
    browser().events.emit({EventType::Permission,tabs[active].uid,decision.kind});
    refresh(GetWindow(panel,GW_OWNER));
    if(!pending()){dismiss();return;}
    InvalidateRect(panel,nullptr,FALSE);
}
LRESULT CALLBACK proc(HWND h,UINT msg,WPARAM wp,LPARAM lp){
    switch(msg){
    case WM_PRINTCLIENT: if(size()) paint((HDC)wp);return 0;
    case WM_MOUSEACTIVATE:return MA_NOACTIVATE;
    case WM_ERASEBKGND:return 1;
    case WM_PAINT:{
        PAINTSTRUCT ps{};HDC dc=BeginPaint(h,&ps);
        if(size()) paint(dc);
        EndPaint(h,&ps);return 0;
    }
    case WM_TIMER:{
        float t=std::min(1.f,float(GetTickCount64()-started)/145);
        SetLayeredWindowAttributes(h,0,BYTE(255*(1-(1-t)*(1-t))),LWA_ALPHA);
        if(t>=1) KillTimer(h,1);
        return 0;
    }
    case WM_MOUSEMOVE:case WM_LBUTTONDOWN:case WM_LBUTTONUP:{
        int id=hit({GET_X_LPARAM(lp),GET_Y_LPARAM(lp)});
        if(msg==WM_LBUTTONDOWN){down=id;SetCapture(h);}
        if(msg==WM_LBUTTONUP){
            int was=down;down=-1;
            if(GetCapture()==h) ReleaseCapture();
            if(id>=0&&was==id) choose(id);
            if(!panel) return 0;
        }
        if(hot!=id||msg!=WM_MOUSEMOVE){hot=id;InvalidateRect(h,nullptr,FALSE);}
        return 0;
    }
    case WM_CAPTURECHANGED:down=-1;return 0;
    case WM_MOUSEWHEEL:scroll(GET_WHEEL_DELTA_WPARAM(wp)>0?-1:1);return 0;
    case WM_NCDESTROY:panel=nullptr;break;
    }
    return DefWindowProc(h,msg,wp,lp);
}
void open(HWND w){
    if(!size()) return;
    dismiss();tooltip::hide(w);::dismiss(w);
    if(library::visible()) library::hide();
    reveal(w,true);cancelHide(w);SetFocus(w);
    WNDCLASS wc{};
    wc.lpszClassName=L"BrowserPermissionPanel";wc.hInstance=GetModuleHandle(nullptr);
    wc.style=CS_DROPSHADOW;wc.lpfnWndProc=proc;wc.hCursor=LoadCursor(nullptr,IDC_ARROW);
    RegisterClass(&wc);
    POINT p{px(12),px(92)};ClientToScreen(w,&p);
    MONITORINFO mi{};mi.cbSize=sizeof(mi);
    GetMonitorInfo(MonitorFromWindow(w,MONITOR_DEFAULTTONEAREST),&mi);
    auto area=mi.rcWork;
    rows=std::min(size(),std::clamp((int(area.bottom-area.top)-px(138))/px(rowHeight),1,7));
    int W=px(380),H=px(footer()+42);
    p.x=std::max<LONG>(area.left,std::min(p.x,area.right-W));
    p.y=std::max<LONG>(area.top,std::min(p.y,area.bottom-H));
#ifdef BROWSER_SMOKE_TEST
    p.x=p.y=-32000;
#endif
    panel=CreateWindowEx(WS_EX_LAYERED|WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE,wc.lpszClassName,L"Site permissions",
        WS_POPUP,p.x,p.y,W,H,w,nullptr,wc.hInstance,nullptr);
    if(!panel) return;
    firstRow=0;focus=hot=down=-1;
    auto region=CreateRoundRectRgn(0,0,W+1,H+1,px(22),px(22));
    if(!SetWindowRgn(panel,region,FALSE)) DeleteObject(region);
    started=GetTickCount64();
    SetLayeredWindowAttributes(panel,0,SetTimer(panel,1,15,nullptr)?0:255,LWA_ALPHA);
    ShowWindow(panel,SW_SHOWNOACTIVATE);
    UpdateWindow(panel);
}
}
bool visible(){return panel!=nullptr;}
bool indicated(){return !mode&&size()&&tabs[active].address==tabs[active].location;}
bool pending(){return std::any_of(requests().begin(),requests().end(),[](auto& r){return !r.answer;});}
LPCWSTR glyph(){
    for(auto& r:requests()) if(!r.answer) return catalogue[r.kind].icon;
    return L"\uEA18";
}
void dismiss(){
    if(panel) DestroyWindow(panel);
}
void toggle(HWND w){
    if(visible()) dismiss();
    else open(w);
}
void simulate(HWND w){
    auto& list=requests();
    list.clear();
    for(int i=0;i<int(std::size(catalogue));++i) list.push_back({i});
    refresh(w);open(w);
}
void navigated(HWND w){
    dismiss();
    auto& list=requests();
    list.clear();
    auto& url=tabs[active].location;
    if(url==L"about:permissions"){simulate(w);return;}
    refresh(w);
}
void receive(HWND w,int index,Identity mask){
    auto& t=tabs[index];
    if(!mask||!t.permissions.empty()||!t.worker) return;
    for(unsigned i=0;i<std::size(catalogue);i++)
        if(mask&(1ull<<i)) t.permissions.push_back({int(i)});
    if(index==active&&indicated()){
        refresh(w);
        #ifdef BROWSER_SMOKE_TEST
        open(w);
#else
        if(!dropdown&&!GetCapture()&&GetForegroundWindow()==w) open(w);
#endif
    }
}
bool relay(HWND w,const MSG& m){
    if(!visible()) return false;
    if(m.message==WM_MOUSEWHEEL&&m.hwnd!=panel){
        scroll(GET_WHEEL_DELTA_WPARAM(m.wParam)>0?-1:1);return true;
    }
    if(m.hwnd!=panel&&(m.message==WM_LBUTTONDOWN||m.message==WM_RBUTTONDOWN||m.message==WM_MBUTTONDOWN||m.message==WM_NCLBUTTONDOWN)){
        if(m.hwnd!=w||m.message!=WM_LBUTTONDOWN||::hit(GET_X_LPARAM(m.lParam),GET_Y_LPARAM(m.lParam))!=button) dismiss();
    }
    if(m.message==WM_KEYDOWN){
        int key=int(m.wParam);
        if(key==VK_ESCAPE){dismiss();return true;}
        if(key==VK_TAB||key==VK_UP||key==VK_DOWN||key==VK_RIGHT||key==VK_LEFT){
            if(GetKeyState(VK_CONTROL)&0x8000){dismiss();return false;}
            int d=key==VK_UP?-2:key==VK_DOWN?2:key==VK_LEFT||(key==VK_TAB&&(GetKeyState(VK_SHIFT)&0x8000))?-1:1;
            focus=focus<4?4+2*firstRow+1:4+(focus-4+d+2*size())%(2*size());
            firstRow=std::clamp(firstRow,(focus-4)/2-rows+1,(focus-4)/2);
            InvalidateRect(panel,nullptr,FALSE);return true;
        }
        if(key==VK_RETURN||key==VK_SPACE){
            if(focus>=4&&!(m.lParam&(1L<<30))) choose(focus);
            return true;
        }
        dismiss();
    }
    return false;
}
}
