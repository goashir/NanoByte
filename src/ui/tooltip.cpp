#include "permissions.h"
#include "../navigation.h"
#include "controls.h"
#include "surface.h"
#include "../engine/network.h"

namespace tooltip {
namespace {
constexpr int address=39;
int pending=-1;
int previewIndex(){
    int index=(pending-tabBase)/3;
    return pending>=tabBase&&(pending-tabBase)%3==0&&index<count()?index:-1;
}
HWND tip=nullptr;

std::wstring caption;
constexpr UINT style=DT_WORDBREAK|DT_NOPREFIX|DT_EDITCONTROL|DT_END_ELLIPSIS;

std::wstring describe(HWND owner,int id){
    if(id==address) return inputText();
    if(id>=tabBase){
        int i=(id-tabBase)/3;
        if(i>=count()) return {};
        auto& tab=tabs[i];
        if((id-tabBase)%3==1) return L"Close tab   Ctrl+W";
        if((id-tabBase)%3==2) return tab.muted?L"Unmute tab":L"Mute tab";
        auto title=tab.address.empty()?std::wstring(tab.privateMode?L"Private Tab":L"New Tab"):tab.address;
        if(tab.response&&tab.response->document&&!tab.response->document->title.empty())
            title=tab.response->document->title+L"\n"+title;
        if(!tab.group.empty()) title=tab.group+L"\n"+title;
        if(!tab.location.empty()&&std::any_of(tabs.begin(),tabs.end(),[&](auto& other){
            return &tab!=&other&&other.location==tab.location&&other.privateMode==tab.privateMode;
        })) title+=L"\nDuplicate tab";
        return title;
    }
    if(id>=toolBase&&id<toolBase+shown) return toolNames[buttons[id-toolBase]];
    switch(id){
    case 0: return L"Close window";
    case 1: return full?L"Exit fullscreen   F11":IsZoomed(owner)?L"Restore window":L"Maximize";
    case 2: return L"Minimize";
    case add: return L"New tab   Ctrl+T";
    case menu: return L"NanoByte menu";
    case prev: return L"Scroll tabs left";
    case nextTab: return L"Scroll tabs right";
    case star: return icons.saved?L"Remove bookmark   Ctrl+D":L"Bookmark this page   Ctrl+D";
    case back: return L"Back   Alt+Left";
    case forward: return L"Forward   Alt+Right";
    case reload: return L"Reload   Ctrl+R";
    case permissions::button:return permissions::pending()?L"Permission requested":L"Site permissions";
    case selector: return L"Switch search mode   Ctrl+Down";
    case goAction: return L"Go   Enter";
    case globeAction: return L"Show suggestions";
    case installAction: return L"Install app";
    case zoomLess: return L"Zoom out   Ctrl+-";
    case zoomMore: return L"Zoom in   Ctrl++";
    case zoomBadge: return L"Zoom controls";
    case 38: return L"Recent HTTP cache activity";
    case 36: return L"More tools";
    default: return {};
    }
}

LRESULT CALLBACK proc(HWND window,UINT msg,WPARAM wp,LPARAM lp){
    if(msg==WM_NCHITTEST) return HTTRANSPARENT;
    if(msg==WM_ERASEBKGND) return 1;
    if(msg==WM_NCDESTROY) tip=nullptr;
    if(msg!=WM_PAINT) return DefWindowProc(window,msg,wp,lp);
    PAINTSTRUCT ps{};
    HDC dc=BeginPaint(window,&ps);
    RECT r{};
    GetClientRect(window,&r);
    static Surface buffer;
    if(auto h=buffer.acquire(dc,r.right,r.bottom)){
        int saved=SaveDC(h);
        SelectObject(h,GetStockObject(DC_BRUSH));
        SelectObject(h,GetStockObject(DC_PEN));
        SetDCPenColor(h,appearance::color(RGB(102,90,133)));
        SetDCBrushColor(h,appearance::color(RGB(36,31,49)));
        RoundRect(h,0,0,r.right,r.bottom,px(12),px(12));
        SelectObject(h,ui);
        SetBkMode(h,TRANSPARENT);
        SetTextColor(h,appearance::color(RGB(244,239,255)));
        RECT text=r;
        InflateRect(&text,-px(10),-px(6));
        if(int i=previewIndex();i>=0){
            auto& tab=tabs[i];
            RECT card{text.left,text.top,text.right,text.top+px(128)};
            if(!tab.preview.empty()){
                BITMAPINFO info{};
                info.bmiHeader={sizeof(BITMAPINFOHEADER),240,-128,1,32,BI_RGB,0,0,0,0,0};
                StretchDIBits(h,card.left,card.top,card.right-card.left,px(128),0,0,240,128,tab.preview.data(),&info,DIB_RGB_COLORS,SRCCOPY);
            }else{
                SetDCBrushColor(h,appearance::color(RGB(53,42,79)));
                FillRect(h,&card,(HBRUSH)GetStockObject(DC_BRUSH));
                auto name=tab.sleeping?L"Sleeping":tab.location.empty()?L"New Tab":host(tab.location);
                DrawTextW(h,name.c_str(),-1,&card,DT_SINGLELINE|DT_CENTER|DT_VCENTER|DT_END_ELLIPSIS|DT_NOPREFIX);
            }
            text.top+=px(134);
        }
        DrawTextW(h,caption.c_str(),-1,&text,style);
        RestoreDC(h,saved);
        BitBlt(dc,0,0,r.right,r.bottom,h,0,0,SRCCOPY);
    }
    EndPaint(window,&ps);
    return 0;
}
}

void hide(HWND w){
    if(pending>=0) KillTimer(w,timer);
    pending=-1;
    if(tip&&IsWindowVisible(tip)) ShowWindow(tip,SW_HIDE);
    caption.clear();
}

void show(HWND w,POINT point,std::wstring text){
    if(text.empty()) return;
    if(!tip){
        WNDCLASS wc{};
        wc.hInstance=GetModuleHandle(nullptr);
        wc.lpfnWndProc=proc;
        wc.style=CS_DROPSHADOW;
        wc.lpszClassName=L"BrowserTooltip";
        RegisterClass(&wc);
        tip=CreateWindowEx(WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE|WS_EX_TRANSPARENT,
            wc.lpszClassName,L"",WS_POPUP,0,0,0,0,w,nullptr,wc.hInstance,nullptr);
        if(!tip) return;
    }
    caption=std::move(text);
    MONITORINFO mi{};
    mi.cbSize=sizeof(mi);
    GetMonitorInfo(MonitorFromPoint(point,MONITOR_DEFAULTTONEAREST),&mi);
    auto area=mi.rcWork;
    int maxW=std::min<int>(px(620),area.right-area.left-px(28));
    if(previewIndex()>=0) maxW=std::min(maxW,px(240));
    HDC dc=GetDC(w);
    auto old=SelectObject(dc,ui);
    RECT r{0,0,maxW,0};
    DrawTextW(dc,caption.c_str(),-1,&r,DT_CALCRECT|DT_WORDBREAK|DT_NOPREFIX);
    SelectObject(dc,old);
    ReleaseDC(w,dc);
    int W=std::min<int>(maxW,r.right)+px(20);
    int H=std::min<int>(px(180),r.bottom)+px(12);
    if(previewIndex()>=0){W=maxW+px(20);H+=px(134);}
    int x=std::clamp<int>(point.x+px(10),area.left,area.right-W);
    int y=point.y+px(22);
    if(y+H>area.bottom) y=point.y-H-px(8);
    auto region=CreateRoundRectRgn(0,0,W+1,H+1,px(12),px(12));
    if(!SetWindowRgn(tip,region,FALSE)) DeleteObject(region);
#ifdef BROWSER_SMOKE_TEST
    x=y=-32000;
#endif
    SetWindowPos(tip,HWND_TOP,x,y,W,H,SWP_NOACTIVATE|SWP_SHOWWINDOW);
    RedrawWindow(tip,nullptr,nullptr,RDW_INVALIDATE|RDW_UPDATENOW);
}

void fire(HWND w){
    KillTimer(w,timer);
    POINT p{};
    GetCursorPos(&p);
    HWND source=WindowFromPoint(p);
    POINT client=p;
    ScreenToClient(w,&client);
    int id=source==edit?address:source==w?hit(client.x,client.y):-1;
    if(id!=pending||id<0||GetForegroundWindow()!=w||GetCapture()||!header){ hide(w);return; }
    show(w,p,describe(w,id));
}

void watch(HWND w,int id){
    if(pending==id) return;
    hide(w);
    if(id>=0&&SetTimer(w,timer,520,nullptr)) pending=id;
}

void relay(HWND w,const MSG& m){
    if(m.message==WM_MOUSEMOVE&&(m.hwnd==w||m.hwnd==edit)&&!GetCapture()&&header){
        int id=m.hwnd==edit?address:hit(GET_X_LPARAM(m.lParam),GET_Y_LPARAM(m.lParam));
        if(id>=0&&pending!=id){
            TRACKMOUSEEVENT t{sizeof(t),TME_LEAVE,m.hwnd,0};
            TrackMouseEvent(&t);
        }
        watch(w,id);
    }else if(m.message==WM_MOUSELEAVE||m.message==WM_NCMOUSEMOVE||
             (m.message>=WM_MOUSEFIRST&&m.message<=WM_MOUSELAST)||
             (m.message>=WM_KEYFIRST&&m.message<=WM_KEYLAST)) hide(w);
}
}
