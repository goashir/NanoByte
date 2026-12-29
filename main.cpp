#include <vector>
#include <set>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <string>
#include <algorithm>
#include <windows.h>
#include <windowsx.h>
#include <commctrl.h>
#include <gdiplus.h>
#include <dwmapi.h>

constexpr COLORREF page=RGB(28,27,34), field=RGB(25,22,37);
HBRUSH fieldBrush=CreateSolidBrush(field);
HWND edit;
HFONT ui;
int dpi=96, width, addressEnd, hover=-1;

int px(int n) { return MulDiv(n,dpi,96); }
// Firefox uses the platform message-box and menu fonts for browser chrome.
struct Typography {
    LOGFONTW body{}, menu{};
    int bodyPx=12, menuPx=12;
    void update(){
        NONCLIENTMETRICSW metrics{};
        metrics.cbSize=sizeof(metrics);
        if(SystemParametersInfoForDpi(SPI_GETNONCLIENTMETRICS,sizeof(metrics),&metrics,0,dpi)){
            body=metrics.lfMessageFont;
            menu=metrics.lfMenuFont;
        }else{
            body.lfHeight=-px(12);
            body.lfWeight=FW_NORMAL;
            body.lfCharSet=DEFAULT_CHARSET;
            lstrcpynW(body.lfFaceName,L"Segoe UI",LF_FACESIZE);
            menu=body;
        }
        bodyPx=std::max(1,int(std::abs(body.lfHeight)));
        menuPx=std::max(1,int(std::abs(menu.lfHeight)));
    }
    HFONT create(int extra=0) const {
        auto f=body;
        f.lfHeight=-(bodyPx+px(extra));
        return CreateFontIndirectW(&f);
    }
} typeface;
std::wstring profile=L"Default";
std::filesystem::path profileRoot;
bool validProfile(const std::wstring& name){
    return !name.empty()&&name.size()<=42&&std::all_of(name.begin(),name.end(),[](wchar_t c){
        return iswalnum(c)||c=='_'||c=='-';
    });
}
bool privateWindow=false,overflow=false;
std::vector<int> order{0,1,2,3,4,5,6,7};
int mode=0, shown=0, engine=0;
constexpr LPCWSTR modes[]={L"",L"History",L"Tabs",L"Google"};
constexpr LPCWSTR toolNames[]={L"Downloads",L"Protection",L"History",L"Bookmarks",L"New tab",L"Private window",L"Fullscreen",L"Settings"};
constexpr LPCWSTR glyphs[]={L"\uE896",L"\uEA18",L"\uE81C",L"\uE735",L"\uE710",L"\uE72E",L"\uE740",L"\uE713"};
std::vector<int> buttons={0,1};
int toolOffset(int i){return 76+36*(shown-1-i+int(overflow));}
void placeAddress();
void layout(HWND window);
std::filesystem::path markFile();
int status[8]={2,2}; // absent, disabled, enabled
void applyTools(HWND w,bool save){
    buttons.clear();
    for(int i:order) if(status[i]==2) buttons.push_back(i);
    if(save&&!privateWindow){
        std::ofstream out(markFile().parent_path()/L"toolbar.txt");
        for(int value:status) out<<value<<' ';
    }
    hover=-1;
    layout(w);
}
void layout(HWND window) {
    RECT r;
    GetClientRect(window,&r);
    width=r.right;
    shown=std::min(int(buttons.size()),std::max(0,(width-px(490))/px(36)));
    overflow=shown<int(buttons.size());
    if(overflow&&shown) --shown;
    addressEnd=width-px(shown||overflow?175+36*(shown+int(overflow)):164);
    placeAddress();
    InvalidateRect(window,nullptr,FALSE);
}
void scale(HWND window) {
    dpi=GetDpiForWindow(window);
    HFONT old=ui;
    typeface.update();
    ui=typeface.create(2);
    SendMessage(edit,WM_SETFONT,(WPARAM)ui,FALSE);
    DeleteObject(old);
    layout(window);
}
bool full=false, header=true, liveTitles=true;
WINDOWPLACEMENT previousPlacement{};
ULONGLONG noticeStart=0;
constexpr UINT noticeTimer=1, hideTimer=3;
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
void paintNotice(HDC dc,RECT dirty,HBRUSH background){
    RECT area=noticeBounds(), overlap{};
    if(!IntersectRect(&overlap,&area,&dirty)){
        FillRect(dc,&dirty,background);
        return;
    }
    // Never expose the cleared background between frames of the sliding notice.
    int saved=SaveDC(dc);
    ExcludeClipRect(dc,area.left,area.top,area.right,area.bottom);
    FillRect(dc,&dirty,background);
    RestoreDC(dc,saved);
    int W=area.right-area.left,H=area.bottom;
    auto mem=CreateCompatibleDC(dc);
    auto bitmap=CreateCompatibleBitmap(dc,W,H);
    auto old=SelectObject(mem,bitmap);
    RECT bounds{0,0,W,H};
    FillRect(mem,&bounds,background);
    {
        float t=std::clamp((float(GetTickCount64()-noticeStart)-1700)/400,0.f,1.f);
        int y=px(18)-int(px(72)*t*t);
        Gdiplus::Graphics g(mem);
        g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        Gdiplus::SolidBrush bg(0xff393248),fg(0xfff6f1ff);
        int x=px(2);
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
    BitBlt(dc,area.left,0,W,H,mem,0,0,SRCCOPY);
    SelectObject(mem,old);
    DeleteObject(bitmap);
    DeleteDC(mem);
}
void reveal(HWND w,bool show){
    cancelHide(w);
    if(!full||header==show) return;
    if(show) stopNotice(w);
    header=show;
    hover=-1;
    if(!show) SetFocus(w);
    ShowWindow(edit,show?SW_SHOWNA:SW_HIDE);
    RECT r{0,0,width,px(96)};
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
struct Tab {
    std::wstring address;
    bool showSound=false, muted=false, privateMode=false, googleSearch=false;
    int zoom=100;
    bool selected=false;
    int color=0;
    std::wstring group,location;
    std::vector<std::wstring> back,forward;
};
std::vector<Tab> tabs(1), closed;
int active=0, first=0, pressed=-1;
int count(){ return int(tabs.size()); }
bool follow=true;
// Freeze only the geometry. The tab vector always determines the packed order.
int frozenCount=0;
int slotCount(){ return frozenCount?frozenCount:count(); }
struct Strip {
    int available=std::max(px(100),width-px(225));
    bool overflow=slotCount()>available/px(96);
    int left=px(overflow?36:8);
    int visible=overflow?std::max(1,(available-px(56))/px(96)):slotCount();
    int step=std::min(px(225),(available-(overflow?px(56):0))/visible);
    int right=left+visible*step;
    int plus=right+(overflow?px(28):0);
    int index(int j) const { return first+j<count()?first+j:-1; }
    Strip(){
        first=std::clamp(first,0,slotCount()-visible);
        if(follow&&!frozenCount) first=std::clamp(first,active-visible+1,active);
        follow=false;
    }
};
struct Position { float left=0, size=0; };
std::vector<Position> origins;
float oldPlus=0, progress=1;
ULONGLONG started=0;
Position position(const Strip& s,int j){
    float x=float(s.left+j*s.step), size=float(s.step);
    int i=s.index(j);
    if(progress>=1||i<0) return {x,size};
    Position from=origins[i];
    if(!from.size) from={x+size*.12f,size*.88f};
    return {from.left+(x-from.left)*progress,from.size+(size-from.size)*progress};
}
float plusX(const Strip& s){ return oldPlus+(s.plus-oldPlus)*progress; }
void snapshot(){
    Strip s;
    std::vector<Position> current(count());
    for(int j=0;j<s.visible;++j)
        if(s.index(j)>=0) current[s.index(j)]=position(s,j);
    oldPlus=plusX(s);
    origins.swap(current);
}
void animate(HWND w){
    frozenCount=0;
    follow=true;
    origins.resize(count());
    started=GetTickCount64();
    progress=SetTimer(w,2,15,nullptr)?0.f:1.f;
}
bool overStrip(HWND w){
    POINT p;
    GetCursorPos(&p);
    ScreenToClient(w,&p);
    return header&&p.y>=0&&p.y<px(46)&&p.x>=0&&p.x<width-px(138);
}
void releaseSlots(HWND w){
    if(!frozenCount) return;
    snapshot();
    animate(w);
    hover=-1;
    InvalidateRect(w,nullptr,FALSE);
}
namespace session { extern bool dirty; }
void refresh(HWND w){
    session::dirty=true;
    placeAddress();
    RECT r{0,0,width,px(96)};
    InvalidateRect(w,&r,FALSE);
}
std::set<std::wstring> bookmarks, privateMarks;
auto& marks(){ return tabs[active].privateMode?privateMarks:bookmarks; }
// When present, the bookmark star stays at the right edge.
enum class PageKind { Home, Google, Site };
constexpr int goAction=30, globeAction=31, installAction=32, star=7;
constexpr int zoomLess=33, zoomBadge=34, zoomMore=35;
constexpr UINT zoomTimer=8, zoomHoverTimer=9;
bool zoomExpanded=false;
struct AddressIcons {
    PageKind kind=PageKind::Home;
    bool saved=false;
    int primary=goAction, secondary=-1;
    int left=20, zoomRight=0, zoomWidth=0, actionOffset=17;
} icons;
PageKind pageKind(){
    if((mode==3&&engine==0)||tabs[active].googleSearch) return PageKind::Google;
    auto& value=tabs[active].address;
    if(value.empty()||value==L"about:home"||value==L"about:newtab") return PageKind::Home;
    auto protocol=value.find(L"://");
    auto start=protocol==value.npos?0:protocol+3;
    auto domain=value.substr(start,value.find_first_of(L"/:?#",start)-start);
    for(auto& c:domain) c=wchar_t(towlower(c));
    if(domain==L"google.com"||domain.ends_with(L".google.com")||domain==L"google")
        return PageKind::Google;
    if(protocol!=value.npos||domain==L"localhost"||
        (domain.find(L'.')!=domain.npos&&domain.find(L' ')==domain.npos)) return PageKind::Site;
    return PageKind::Home;
}
std::wstring markAddress(){
    auto& value=tabs[active].address;
    if(!value.empty()) return value;
    return mode==3?L"https://www.google.com/":L"about:home";
}
void placeAddress(){
    if(!edit||!addressEnd) return;
    icons.kind=pageKind();
    icons.saved=marks().contains(markAddress());
    int pageAction=icons.kind==PageKind::Home?goAction:
                   icons.kind==PageKind::Google?globeAction:installAction;
    bool showStar=icons.saved||icons.kind==PageKind::Site;
    icons.primary=showStar?star:-1;
    icons.secondary=pageAction;
    icons.zoomRight=showStar?31:7;
    icons.zoomWidth=zoomExpanded?98:tabs[active].zoom!=100?50:0;
    icons.actionOffset=(showStar?41:17)+(icons.zoomWidth?icons.zoomWidth+5:0);
    icons.left=mode?98:GetWindowTextLength(edit)?45:20;
    int left=px(icons.left);
    int W=std::max(1,addressEnd-left-px(icons.actionOffset+20));
    RECT r{};
    GetWindowRect(edit,&r);
    MapWindowPoints(nullptr,GetParent(edit),reinterpret_cast<POINT*>(&r),2);
    if(r.left!=left||r.top!=px(61)||r.right-r.left!=W||r.bottom-r.top!=px(21))
        MoveWindow(edit,left,px(61),W,px(21),TRUE);
}
void changeZoom(HWND w,int delta){
    int& zoom=tabs[active].zoom;
    zoom=delta?std::clamp(zoom+delta,30,300):100;
    if(zoomExpanded) SetTimer(w,zoomTimer,350,nullptr);
    reveal(w,true);
    refresh(w);
}
std::filesystem::path markFile(){
#ifdef BROWSER_SMOKE_TEST
    auto root=_wgetenv(L"BROWSER_TEST_ID");
#else
    auto root=_wgetenv(L"LOCALAPPDATA");
#endif
    if(!root) return {};
    profileRoot=std::filesystem::path(root)/L"BrowserShell";
#ifdef BROWSER_SMOKE_TEST
    profileRoot=std::filesystem::path(L"build")/L"qa"/profileRoot;
#endif
    return (profile==L"Default"?profileRoot:profileRoot/L"Profiles"/profile)/L"bookmarks.txt";
}
void loadMarks(){
    std::ifstream file(markFile(),std::ios::binary);
    if(!file) return;
    bookmarks.clear();
    std::string line;
    while(std::getline(file,line)){
        int n=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,line.data(),line.size(),nullptr,0);
        if(n<=0) continue;
        std::wstring address(n,0);
        MultiByteToWideChar(CP_UTF8,0,line.data(),line.size(),address.data(),n);
        bookmarks.insert(address);
    }
}
void saveMarks(HWND w);
void toggleMark(HWND w){
    const auto address=markAddress();
    auto& list=marks();
    if(!list.erase(address)) list.insert(address);
    refresh(w);
    InvalidateRect(w,nullptr,FALSE);
    saveMarks(w);
}
void saveMarks(HWND w){
    auto& list=marks();
    if(tabs[active].privateMode) return;
    auto path=markFile();
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(),ec);
    if(!ec){
        auto temp=path;
        temp+=L".tmp";
        std::ofstream out(temp,std::ios::binary);
        for(auto& item:list){
            std::string bytes(item.size()*4,0);
            int n=WideCharToMultiByte(CP_UTF8,0,item.data(),item.size(),bytes.data(),bytes.size(),nullptr,nullptr);
            out.write(bytes.data(),n)<<'\n';
        }
        out.close();
        if(out&&MoveFileExW(temp.c_str(),path.c_str(),MOVEFILE_REPLACE_EXISTING)) return;
    }
    MessageBox(w,L"Bookmark changes are only available in this session.",L"Bookmarks",MB_ICONWARNING);
}
std::wstring inputText(){
    std::wstring s;
    s.resize(GetWindowTextLength(edit)+1);
    int n=GetWindowText(edit,s.data(),int(s.size()));
    s.resize(n);
    return s;
}
void saveAddress(){
    if(mode!=2) tabs[active].address=inputText();
}
void activate(HWND,int);
#include "sites.h"
#include <sstream>
#include "nav.h"
#include "suggestions.h"
#include "session.h"
int scrollPage=0;
void changeMode(HWND w,int value){
    mode=value;
    saveAddress();
    layout(w);
    SetFocus(edit);
    suggest(w);
}
void activate(HWND w,int index){
    KillTimer(w,zoomTimer);
    zoomExpanded=false;
    dismiss(w);
    if(mode){ mode=0; layout(w); }
    syncing=true;
    active=index;
    scrollPage=0;
    for(auto& t:tabs) t.selected=false;
    InvalidateRect(w,nullptr,FALSE);
    follow=true;
    reveal(w,true);
    hover=-1;
    auto value=tabs[active].address;
    SetWindowText(edit,value.c_str());
    syncing=false;
    SetFocus(edit);
    SendMessage(edit,EM_SETSEL,0,-1);
    refresh(w);
}
void newTab(HWND w,bool reopen=false,bool priv=false){
    if(reopen && closed.empty()) return;
    saveAddress();
    snapshot();
    tabs.emplace_back().privateMode=priv||privateWindow;
    if(reopen){
        tabs.back()=std::move(closed.back());
        closed.pop_back();
    }
    animate(w);
    activate(w,count()-1);
}
int hit(int x,int y);
void closeTab(HWND w,int index){
    dismiss(w);
    if(count()==1){ PostMessage(w,WM_CLOSE,0,0); return; }
    saveAddress();
    bool freeze=overStrip(w);
    if(freeze){
        if(!frozenCount){
            frozenCount=count();
            KillTimer(w,2);
            progress=1;
        }
        TRACKMOUSEEVENT tracking{sizeof(tracking),TME_LEAVE,w,0};
        TrackMouseEvent(&tracking);
    }else{
        snapshot();
        origins.erase(origins.begin()+index);
    }
    if(!privateWindow&&!tabs[index].privateMode){
        if(closed.size()==20) closed.erase(closed.begin());
        closed.push_back(std::move(tabs[index]));
    }
    tabs.erase(tabs.begin()+index);
    InvalidateRect(w,nullptr,FALSE);
    if(!freeze) animate(w);
    else first=std::min(first,count()-1);
    if(std::none_of(tabs.begin(),tabs.end(),[](auto& t){ return t.privateMode; })) privateMarks.clear();
    if(index==active) activate(w,std::min(active,count()-1));
    else {
        if(index<active) --active;
        hover=-1;
        refresh(w);
    }
    if(freeze){
        POINT p;
        GetCursorPos(&p);
        ScreenToClient(w,&p);
        hover=hit(p.x,p.y);
    }
}
constexpr int add=3, menu=4, prev=5, nextTab=6, back=8, forward=9, reload=10, selector=11, toolBase=12, tabBase=40;
int hit(int x,int y) {
    if(!header||x<0||x>=width||y<0) return -1;
    if(y>=px(46)){
        if(abs(y-px(71))>px(16)) return -1;
        if(icons.primary==star&&abs(x-addressEnd+px(17))<=px(12)) return star;
        int offset=addressEnd-x-px(icons.zoomRight);
        if(icons.zoomWidth&&offset>=0&&offset<px(icons.zoomWidth)){
            if(zoomExpanded&&offset<px(24)) return zoomMore;
            if(zoomExpanded&&offset>=px(74)) return zoomLess;
            return zoomBadge;
        }
        if(abs(x-addressEnd+px(icons.actionOffset))<=px(12)) return icons.secondary;
        for(int i=0;i<3;i++)
            if(abs(x-addressEnd-px(22+i*34))<=px(16)) return back+i;
        if(icons.left>20&&x>=px(10)&&x<px(mode?94:42)) return selector;
        if(overflow&&abs(x-width+px(76))<=px(16)) return 36;
        for(int i=0;i<shown;i++) if(abs(x-width+px(toolOffset(i)))<=px(16)) return toolBase+i;
        return abs(x-width+px(27))<=px(16)?menu:-1;
    }
    if(x>=width-px(138)) return (width-1-x)/px(46);
    Strip s;
    if(x>=plusX(s)&&x<plusX(s)+px(32)) return add;
    for(int j=0;j<s.visible;++j){
        int i=s.index(j);
        if(i<0) continue;
        auto p=position(s,j);
        float gap=p.left+p.size-x;
        if(x>=p.left&&gap>0)
            return tabBase+3*i+(gap<=px(31)?1:tabs[i].showSound&&gap<=px(55)?2:0);
    }
    if(s.overflow&&x<s.left) return prev;
    if(s.overflow&&x>=s.right&&x<s.plus) return nextTab;
    return -1;
}
void scrollTabs(HWND w,int amount){
    frozenCount=0; progress=1; KillTimer(w,2);
    Strip s;
    first=std::clamp(first+amount,0,count()-s.visible);
    hover=-1;
    refresh(w);
}
#include "tab_drag.h"
void transfer(HWND w,bool importing){
    wchar_t path[MAX_PATH]{};
    OPENFILENAME of{};
    of.lStructSize=sizeof(of);
    of.hwndOwner=w;
    of.lpstrFile=path;
    of.nMaxFile=MAX_PATH;
    of.lpstrFilter=L"Tab addresses (UTF-8)\0*.txt\0\0";
    of.lpstrDefExt=L"txt";
    of.Flags=OFN_NOCHANGEDIR|OFN_PATHMUSTEXIST|(importing?OFN_FILEMUSTEXIST:OFN_OVERWRITEPROMPT);
    if(!(importing?GetOpenFileName(&of):GetSaveFileName(&of))) return;
    bool ok=false;
    if(importing){
        std::ifstream file{std::filesystem::path(path),std::ios::binary};
        std::vector<Tab> incoming;
        std::string line;
        file.seekg(0,std::ios::end);
        if(file && file.tellg()<=1024*1024){
            file.seekg(0);
            while(std::getline(file,line)){
                if(line.starts_with("\xef\xbb\xbf")) line.erase(0,3);
                if(!line.empty()&&line.back()=='\r') line.pop_back();
                if(line.empty()) continue;
                int n=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,line.data(),line.size(),nullptr,0);
                if(!n||n>32767||line.find('\0')!=line.npos||incoming.size()>=1000){
                    incoming.clear(); break;
                }
                auto& s=incoming.emplace_back().address;
                s.resize(n);
                MultiByteToWideChar(CP_UTF8,0,line.data(),line.size(),s.data(),n);
            }
            if(!incoming.empty()&&!file.bad()){
                snapshot();
                if(privateWindow) for(auto& t:incoming) t.privateMode=true;
                tabs.insert(tabs.end(),incoming.begin(),incoming.end());
                animate(w);
                activate(w,count()-1);
                ok=true;
            }
        }
    }else{
        std::ofstream file{std::filesystem::path(path),std::ios::binary};
        for(auto& tab:tabs){
            if(tab.privateMode||tab.address.empty()) continue;
            auto& s=tab.address;
            std::string bytes(s.size()*4,0);
            int n=WideCharToMultiByte(CP_UTF8,0,s.data(),s.size(),bytes.data(),bytes.size(),nullptr,nullptr);
            file.write(bytes.data(),n)<<"\r\n";
        }
        file.close();
        ok=bool(file);
    }
    if(!ok) MessageBox(w,importing?L"Use a UTF-8 text file with one address per line (up to 1 MB and 1000 tabs).":L"Could not save tab addresses.",L"Browser",MB_ICONWARNING);
}
#include "action_menu.h"
#include "library.h"
#include "features.h"
#include "pages.h"
#include "context_menu.h"
void showMenu(HWND w){
    POINT p{width-px(4),px(92)};
    ClientToScreen(w,&p);
    int command=trackActions(w,p);
    if(command==13) library::show(w,library::History);
    if(command==14) library::show(w,library::Bookmarks);
    if(command==15) library::show(w,library::Downloads);
    if(command==16) toggleMark(w);
    if(command==1||command==2) newTab(w,command==2);
    if(command==3) closeTab(w,active);
    if(command==5) launchWindow(w,L"--private");
    if(command==17) recentMenu(w,p);
    if(command==18){SetFocus(edit);SendMessage(edit,EM_SETSEL,0,-1);changeMode(w,2);}
    if(command==19) openPage(w,10);
    if(command==20) openPage(w,0);
    if(command==7&&std::none_of(tabs.begin(),tabs.end(),[](const Tab& t){
        return !t.privateMode&&!t.address.empty();
    })) MessageBox(w,L"No non-private addresses to export.",L"Export Data",MB_OK);
    else if(command==6||command==7) transfer(w,command==6);
    if(command==8) openPage(w,2);
    if(command==9) openPage(w,9);
    if(command==10) openPage(w,6);
    if(command==11) MessageBox(w,L"Browser  /  Native Windows preview\nOffline tab and interface testing",L"About",MB_OK);
    if(command==12) fullscreen(w);
    if(command==4) PostMessage(w,WM_CLOSE,0,0);
}
// All geometry below uses device-independent pixels.
void drawChrome(HDC dc,HWND window){
    using namespace Gdiplus;
    Graphics g(dc);
    float scale=dpi/96.f, W=width/scale, end=addressEnd/scale;
    g.ScaleTransform(scale,scale);
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.SetTextRenderingHint(TextRenderingHintClearTypeGridFit);
    LinearGradientBrush sky(PointF(0,0),PointF(W,0),Color(0xff211833),Color(0xff15131f));
    g.FillRectangle(&sky,0.f,0.f,W,46.f);
    auto pill=[&](float x,float y,float w,float h,float r,ARGB color,ARGB edge=0){
        GraphicsPath p;
        float d=2*r;
        p.AddArc(x,y,d,d,180,90);
        p.AddArc(x+w-d,y,d,d,270,90);
        p.AddArc(x+w-d,y+h-d,d,d,0,90);
        p.AddArc(x,y+h-d,d,d,90,90);
        p.CloseFigure();
        SolidBrush b(color);
        g.FillPath(&b,&p);
        if(edge){ Pen pen(Color(edge),1.2f); g.DrawPath(&pen,&p); }
    };
    constexpr ARGB ink=0xffded8ed, muted=0xff948da8, lavender=0xffc7a6ff;
    Pen pen(Color(ink),1.55f);
    pen.SetLineCap(LineCapRound,LineCapRound,DashCapRound);
    auto line=[&](float x,float y,float a,float b){g.DrawLine(&pen,x,y,a,b);};
    auto cross=[&](float x,float y,float r){
        line(x-r,y-r,x+r,y+r); line(x+r,y-r,x-r,y+r);
    };
    Strip s;
    Font title(typeface.body.lfFaceName,typeface.bodyPx/scale,FontStyleRegular,UnitPixel);
    StringFormat format;
    format.SetLineAlignment(StringAlignmentCenter);
    format.SetFormatFlags(StringFormatFlagsNoWrap);
    format.SetTrimming(StringTrimmingEllipsisCharacter);
    bool moving=drag::state.moving&&!drag::state.outside;
    int floating=moving?drag::state.target-first:-1;
    for(int pass=0;pass<s.visible+(moving?1:0);++pass){
        if(pass==floating) continue;
        bool lifted=pass==s.visible;
        int j=lifted?floating:pass;
        if(j<0||j>=s.visible) continue;
        int i=drag::preview(s.index(j));
        if(i<0||i>=count()) continue;
        int id=tabBase+3*i;
        auto pos=position(s,j);
        float x=pos.left/scale, w=pos.size/scale-4;
        if(lifted){
            pill(x,6,w,34,10,0xff392856);
            x=std::clamp((drag::state.point.x-drag::state.offset)/scale,s.left/scale,(s.right-s.step)/scale);
        }
        bool selected=tabs[i].selected||lifted||(drag::state.moving?drag::state.index==i:i==active), hot=hover>=id&&hover<=id+2;
        if(selected||hot)
            pill(x,6,w,34,10,lifted?0xff654497:selected?0xff493472:0xff312944,selected?0xff8962cd:0);
        else {pen.SetColor(0xff494057); line(x+w+2,15,x+w+2,31);}
        float inset=32;
        {
            float cx=x+19;
            LinearGradientBrush globe(PointF(cx-6,16),PointF(cx+6,30),Color(0xffe6c6ff),Color(tabs[i].privateMode?0xff00c8ac:0xff8653ff));
            g.FillEllipse(&globe,cx-7,16.f,14.f,14.f);
            pen.SetColor(0xfff0deff);
            auto state=g.Save();
            g.TranslateTransform(cx,23);
            g.RotateTransform(-26);
            g.DrawArc(&pen,-10.f,-3.f,20.f,6.f,-25.f,230.f);
            g.Restore(state);

        }
        SolidBrush text(selected?0xffffffff:0xffc5bcd7);
        auto& tab=tabs[i];
        bool detaching=drag::state.moving&&drag::state.outside&&drag::state.index==i;
        LPCWSTR label=detaching?(count()>1?L"New Window":L"Move Window"):liveTitles&&!tab.address.empty()?tab.address.c_str():tab.privateMode?L"Private":L"New Tab";
        std::wstring grouped;
        if(!tab.group.empty()){
            grouped=tab.group+L"  /  "+label;
            label=grouped.c_str();
            pill(x+8,37,w-16,3,1,colors[tab.color]);
        }
        float reserved=tab.showSound?55:30;
        if(w-inset-reserved>25) g.DrawString(label,-1,&title,RectF(x+inset,6,w-inset-reserved,34),&format,&text);
        if(tab.showSound){
            float a=x+w-39;
            if(hover==id+2) pill(a-10,13,20,20,6,0x33ffffff);
            pen.SetColor(0xffb0a9be);
            pen.SetWidth(1.35f);
            PointF speaker[]={{a-7,21},{a-4,21},{a,17},{a,29},{a-4,25},{a-7,25}};
            g.DrawPolygon(&pen,speaker,6);
            if(tab.muted) line(a-7,16,a+7,30);
            else {
                g.DrawArc(&pen,a-3,19.f,7.f,8.f,-50.f,100.f);
                g.DrawArc(&pen,a-5,16.f,12.f,14.f,-48.f,96.f);
            }
            pen.SetWidth(1.55f);
        }
        float close=x+w-16;
        if(hover==id+1) pill(close-10,13,20,20,6,0x33ffffff);
        pen.SetColor(selected?ink:muted);
        cross(close,23,3.6f);
    }
    if(s.overflow){
        for(int dir:{-1,1}){
            float x=dir<0?s.left/scale-14:s.right/scale+14;
            if(hover==(dir<0?prev:nextTab)) pill(x-12,9,24,28,8,0x22ffffff);
            pen.SetColor((dir<0?first>0:first+s.visible<count())?ink:muted);
            line(x+dir*2,23,x-dir*2,18);
            line(x+dir*2,23,x-dir*2,28);
        }
    }
    float plus=plusX(s)/scale+16;
    if(hover==add) pill(plus-15,8,30,30,9,0x25ffffff);
    pen.SetColor(ink);
    line(plus-6,23,plus+6,23); line(plus,17,plus,29);
    if(hover>=0&&hover<3) pill(W-46*(hover+1)+2,4,42,37,8,hover?0x22ffffff:0xffc53651);
    pen.SetWidth(1.25f);
    cross(W-23,23,5);
    line(W-120,23,W-110,23);
    if(full||IsZoomed(window)){
        g.DrawRectangle(&pen,W-75,20.f,9.f,9.f);
        line(W-72,17,W-63,17); line(W-63,17,W-63,26);
    }else g.DrawRectangle(&pen,W-74,18.f,10.f,10.f);

    SolidBrush toolbar(0xff282339);
    g.FillRectangle(&toolbar,0.f,46.f,W,50.f);
    pen.SetColor(0xff443956); line(0,95,W,95);
    pen.SetWidth(1.65f);
    if(hover>=back&&hover<=reload) pill(end+6+(hover-back)*34,55,32,32,9,0x22ffffff);
    pen.SetColor(muted);
    for(int dir:{-1,1}){
        float x=end+39+dir*17;
        line(x-6,71,x+6,71);
        line(x+dir*6,71,x,65); line(x+dir*6,71,x,77);
    }
    const float reloadX=end+90;
    pen.SetColor(lavender);
    g.DrawArc(&pen,reloadX-7,64.f,14.f,14.f,15.f,313.f);
    line(reloadX+6,62,reloadX+6,67.5f);
    line(reloadX+6,67.5f,reloadX+0.5f,67.5f);
    bool focus=GetFocus()==edit;
    if(focus) pill(6,51,end-4,40,14,0x338f61ff);
    pill(8,53,end-8,36,12,0xff191625,focus?0xffb58aff:0xff524663);
    pen.SetColor(lavender);
    if(mode){
        pill(13,57,79,28,8,hover==selector?0xff634797:0xff483472);
        SolidBrush fg(0xffefe6ff);
        g.DrawString(mode==3?(engine==2?L"DDG":engines[engine]):modes[mode],-1,&title,RectF(21,57,55,28),&format,&fg);
        line(77,70,80,73); line(80,73,83,70);
    }else if(icons.left>20){
        if(hover==selector) pill(12,57,29,28,8,0x22ffffff);
        g.DrawEllipse(&pen,21.f,64.f,11.f,11.f);
        line(31,74,36,79);
    }
    auto actionIcon=[&](int id,float x){
        if(id<0) return;
        if(hover==id) pill(x-12,58,24,26,7,0x24ffffff);
        pen.SetWidth(1.4f);
        pen.SetColor(ink);
        if(id==goAction){
            line(x-7,71,x+6,71);
            line(x+1,66,x+6,71); line(x+1,76,x+6,71);
        }else if(id==globeAction){
            pen.SetColor(0xff3df2bd);
            pen.SetWidth(1.2f);
            g.DrawEllipse(&pen,x-7,64.f,14.f,14.f);
            g.DrawEllipse(&pen,x-3.2f,64.f,6.4f,14.f);
            line(x-7,71,x+7,71);
        }else if(id==installAction){
            line(x-4,65,x-7,65); line(x+4,65,x+7,65);
            line(x-7,65,x-7,77); line(x+7,65,x+7,77);
            line(x-7,77,x+7,77); line(x-7,74,x+7,74);
            line(x,63,x,71); line(x-3,68,x,71); line(x+3,68,x,71);
        }else{
            PointF points[10];
            for(int k=0;k<10;++k){
                float a=k*0.62831853f, r=k%2?4.f:7.7f;
                points[k]={x+r*std::sin(a),71-r*std::cos(a)};
            }
            if(icons.saved){
                SolidBrush gold(0xffffce66);
                g.FillPolygon(&gold,points,10);
            }else g.DrawPolygon(&pen,points,10);
        }
    };
    actionIcon(icons.primary,end-17);
    actionIcon(icons.secondary,end-icons.actionOffset);
    if(icons.zoomWidth){
        float right=end-icons.zoomRight, left=right-icons.zoomWidth;
        pill(left,59,icons.zoomWidth,24,8,hover==zoomBadge?0xff594481:0xff403461);
        if(zoomExpanded){
            pen.SetColor(ink);
            pen.SetWidth(1.5f);
            for(int dir:{-1,1}){
                float x=dir<0?left+12:right-12;
                if(hover==(dir<0?zoomLess:zoomMore)) pill(x-10,61,20,20,6,0x33ffffff);
                line(x-4,71,x+4,71);
                if(dir>0) line(x,67,x,75);
            }
        }
        Font number(typeface.body.lfFaceName,typeface.bodyPx/scale,FontStyleBold,UnitPixel);
        SolidBrush fg(0xfff0eaff);
        auto label=std::to_wstring(tabs[active].zoom)+L"%";
        format.SetAlignment(StringAlignmentCenter);
        g.DrawString(label.c_str(),-1,&number,RectF((left+right)/2-25,59,50,24),&format,&fg);
    }
    pen.SetWidth(1.65f);
    if(overflow){
        if(hover==36) pill(W-92,55,32,32,9,0x22ffffff);
        for(float x:{W-80,W-74}){line(x-2,66,x+3,71);line(x+3,71,x-2,76);}
    }
    if(shown){
        Font symbols(L"Segoe MDL2 Assets",16.f,FontStyleRegular,UnitPixel);
        format.SetAlignment(StringAlignmentCenter);
        for(int i=0;i<shown;i++){
            float x=W-toolOffset(i);
            if(hover==toolBase+i||(movingTool>=0&&dropTool>=0&&order[dropTool]==buttons[i])) pill(x-16,55,32,32,9,0x22ffffff);
            SolidBrush fg(buttons[i]==1?0xff85dec4:ink);
            g.DrawString(glyphs[buttons[i]],-1,&symbols,RectF(x-16,55,32,32),&format,&fg);
        }
        pen.SetColor(0xff51475f); line(W-51,62,W-51,80);
    }
    if(hover==menu) pill(W-43,55,32,32,9,0x22ffffff);
    pen.SetColor(ink);
    for(int y:{66,71,76}) line(W-34,y,W-20,y);
}
void paintHeader(HWND window,HDC dc){
    HDC h=CreateCompatibleDC(dc);
    HBITMAP buffer=CreateCompatibleBitmap(dc,width,px(96));
    auto previous=SelectObject(h,buffer);
    drawChrome(h,window);
    BitBlt(dc,0,0,width,px(96),h,0,0,SRCCOPY);
    SelectObject(h,previous);
    DeleteObject(buffer);
    DeleteDC(h);
}

LRESULT CALLBACK addressProc(HWND w,UINT msg,WPARAM wp,LPARAM lp,UINT_PTR,DWORD_PTR){
    if(msg==WM_CONTEXTMENU){
        POINT pt{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)};
        if(pt.x==-1){pt={px(24),px(20)};ClientToScreen(w,&pt);}
        addressMenu(GetParent(w),pt);return 0;
    }
    if(msg==WM_MOUSEMOVE&&full) cancelHide(GetParent(w));
    if(msg==WM_MOUSEWHEEL||msg==WM_MOUSEHWHEEL)
        return SendMessage(GetParent(w),msg,wp,lp);
    if(msg==WM_LBUTTONUP) suggest(GetParent(w));
    auto result=DefSubclassProc(w,msg,wp,lp);
    if(msg==WM_CHAR&&wp>=32&&!syncing&&GetFocus()==w) completeInput();
    if(msg==WM_PAINT&&GetFocus()!=w&&GetWindowTextLength(w)>0){
        auto url=inputText();
        size_t start=url.starts_with(L"https://")?8:url.starts_with(L"http://")?7:0;
        size_t end=url.find_first_of(L"/?#",start);
        HDC h=GetDC(w);
        RECT r;GetClientRect(w,&r);
        FillRect(h,&r,fieldBrush);
        auto old=SelectObject(h,ui);
        SetBkMode(h,TRANSPARENT);
        int x=px(2);
        auto draw=[&](std::wstring part,COLORREF color){
            SetTextColor(h,color);TextOutW(h,x,0,part.data(),int(part.size()));
            SIZE size{};GetTextExtentPoint32W(h,part.data(),int(part.size()),&size);x+=size.cx;
        };
        draw(url.substr(0,start),RGB(156,147,178));
        draw(url.substr(start,end-start),RGB(249,245,255));
        if(end!=url.npos) draw(url.substr(end),RGB(156,147,178));
        SelectObject(h,old);ReleaseDC(w,h);
    }
    if((msg==WM_PAINT||msg==WM_PRINTCLIENT)&&!GetWindowTextLength(w)){
        HDC h=wp?(HDC)wp:GetDC(w);
        auto old=SelectObject(h,ui);
        RECT r;
        GetClientRect(w,&r);
        SetTextColor(h,RGB(177,168,198));
        SetBkColor(h,field);
        r.left+=px(3);
        DrawText(h,L"Search or enter address",-1,&r,DT_SINGLELINE|DT_END_ELLIPSIS|DT_VCENTER);
        SelectObject(h,old);
        if(!wp) ReleaseDC(w,h);
    }
    return result;
}
bool firstFrameReady=false;
LRESULT CALLBACK procedure(HWND w,UINT msg,WPARAM wp,LPARAM lp) {
    switch(msg){
    case library::ready:{
        std::unique_ptr<library::Files> data((library::Files*)lp);
        library::files=std::move(*data);
        library::loading=false;
        if(library::visible()&&library::page==library::Downloads) library::filter();
        return 0;
    }
    case WM_NCCALCSIZE:
        if(wp && !full && IsZoomed(w)){
            MONITORINFO mi{};
            mi.cbSize=sizeof(mi);
            GetMonitorInfo(MonitorFromWindow(w,MONITOR_DEFAULTTONEAREST),&mi);
            ((NCCALCSIZE_PARAMS*)lp)->rgrc[0]=mi.rcWork;
        }
        return 0;
    case WM_CREATE:{
        edit=CreateWindowEx(0,L"EDIT",L"",WS_CHILD|WS_VISIBLE|ES_AUTOHSCROLL,
                            0,0,0,0,w,nullptr,GetModuleHandle(nullptr),nullptr);
        if(!edit) return -1;
        SetWindowSubclass(edit,addressProc,1,0);
        HWND tip=CreateWindowEx(WS_EX_TOPMOST,TOOLTIPS_CLASS,nullptr,WS_POPUP|TTS_ALWAYSTIP|TTS_NOPREFIX,0,0,0,0,w,nullptr,GetModuleHandle(nullptr),nullptr);
        TOOLINFO tool{};tool.cbSize=sizeof(tool);tool.uFlags=TTF_IDISHWND|TTF_SUBCLASS;
        tool.hwnd=w;tool.uId=(UINT_PTR)edit;tool.lpszText=LPSTR_TEXTCALLBACK;
        SendMessage(tip,TTM_ADDTOOL,0,(LPARAM)&tool);
        SendMessage(tip,TTM_SETMAXTIPWIDTH,0,px(650));
        scale(w);
        return 0;
    }
    case WM_NOTIFY:
        if(((NMHDR*)lp)->code==TTN_GETDISPINFO){
            static std::wstring tooltip; tooltip=inputText();
            ((NMTTDISPINFO*)lp)->lpszText=tooltip.data();
            return 0;
        }
        break;
    case WM_GETMINMAXINFO:
        ((MINMAXINFO*)lp)->ptMinTrackSize={px(480),px(200)};
        return 0;
    case WM_SETTINGCHANGE:
        if(edit&&wp==SPI_SETNONCLIENTMETRICS){
            scale(w);
            library::arrange();
        }
        break;
    case WM_DPICHANGED:{
        RECT r=*(RECT*)lp;
        scale(w);
        SetWindowPos(w,nullptr,r.left,r.top,r.right-r.left,r.bottom-r.top,SWP_NOZORDER);
        return 0;
    }
    case WM_SIZE:
        session::dirty=true;
        frozenCount=0; progress=1; KillTimer(w,2);
        follow=true; if(edit && wp!=SIZE_MINIMIZED){ layout(w); library::arrange(); } return 0;
    case WM_COMMAND:
        if(HIWORD(wp)==EN_SETFOCUS&&library::visible()) ShowWindow(library::pane,SW_HIDE);
        if(HIWORD(wp)==EN_CHANGE){
            if(!syncing) tabs[active].googleSearch=false;
            saveAddress();
            if(!syncing&&GetFocus()==edit) suggest(w);
            refresh(w);
            static bool empty=true;
            bool next=GetWindowTextLength(edit)==0;
            if(next!=empty) InvalidateRect(edit,nullptr,FALSE);
            empty=next;
        }
        if(HIWORD(wp)==EN_KILLFOCUS) dismiss(w);
        if(HIWORD(wp)==EN_SETFOCUS||HIWORD(wp)==EN_KILLFOCUS){InvalidateRect(edit,nullptr,TRUE);refresh(w);}
        return 0;
    case WM_CTLCOLOREDIT:
        SetTextColor((HDC)wp,RGB(240,235,255));
        SetBkColor((HDC)wp,field);
        return (LRESULT)fieldBrush;
    case WM_ACTIVATE:
        if(LOWORD(wp)!=WA_INACTIVE&&firstFrameReady){
            loadMarks();
            reloadHistory();
            if(library::visible()) library::filter();
            refresh(w);
        }
        break;
    case WM_NCHITTEST:{
        POINT p{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)};
        ScreenToClient(w,&p);
        RECT r;
        GetClientRect(w,&r);
        if(full) return HTCLIENT;
        if(!IsZoomed(w)){
            bool left=p.x<px(4),right=p.x>=r.right-px(4);
            if(p.y<px(4)) return left?HTTOPLEFT:right?HTTOPRIGHT:HTTOP;
            if(p.y>=r.bottom-px(4)) return left?HTBOTTOMLEFT:right?HTBOTTOMRIGHT:HTBOTTOM;
            if(left||right) return left?HTLEFT:HTRIGHT;
        }
        return p.y<px(46)&&hit(p.x,p.y)<0?HTCAPTION:HTCLIENT;
    }
    case WM_MOVE: session::dirty=true; break;
    case WM_TIMER:
        if(wp==22){if(session::dirty) session::save(w);return 0;}
        if(wp==zoomHoverTimer){
            KillTimer(w,zoomHoverTimer);
            if(hover==zoomBadge&&pressed<0&&icons.zoomWidth){
                zoomExpanded=true;
                refresh(w);
            }
            return 0;
        }
        if(wp==zoomTimer){
            KillTimer(w,zoomTimer);
            if(hover>=zoomLess&&hover<=zoomMore) return 0;
            zoomExpanded=false;
            refresh(w);
            return 0;
        }
        if(wp==drag::scrollTimer){ drag::scroll(w); return 0; }
        if(wp==windows::checkTimer){ windows::check(w); return 0; }
        if(wp==2){
            float remaining=1-std::min(1.f,(GetTickCount64()-started)/145.f);
            progress=1-remaining*remaining*remaining;
            if(progress>=1) KillTimer(w,2);
            refresh(w);
            return 0;
        }
        if(wp==noticeTimer){
            if(!noticeStart||header||!full) return 0;
            auto elapsed=GetTickCount64()-noticeStart;
            if(elapsed>=2100) stopNotice(w);
            else SetTimer(w,noticeTimer,elapsed<1700?UINT(1700-elapsed):16,nullptr);
            RECT area=noticeBounds();
            InvalidateRect(w,&area,FALSE);
            return 0;
        }
        if(wp==hideTimer){
            if(!hidePending) return 0;
            cancelHide(w);
            POINT p;
            GetCursorPos(&p);
            ScreenToClient(w,&p);
            if(full&&!dropdown&&pressed<0&&GetCapture()!=w&&
               (p.x<0||p.x>=width||p.y<0||p.y>=px(104))) reveal(w,false);
            return 0;
        }
        break;
    case WM_MOUSEWHEEL:
        if(GetKeyState(VK_CONTROL)&0x8000){changeZoom(w,GET_WHEEL_DELTA_WPARAM(wp)>0?10:-10);return 0;}
        if(!dropdown&&internal()>=0&&maxScroll>0){
            scrollPage=std::clamp(scrollPage+(GET_WHEEL_DELTA_WPARAM(wp)>0?-px(88):px(88)),0,maxScroll);
            InvalidateRect(w,nullptr,FALSE);return 0;
        }
        [[fallthrough]];
    case WM_MOUSEHWHEEL:{
        if(drag::state.moving) return 0;
        POINT p{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)};
        ScreenToClient(w,&p);
        if(dropdown&&p.y>=px(96)){
            if(GET_WHEEL_DELTA_WPARAM(wp)>0) topRow=std::max(0,topRow-1);
            else if(bottomRow(w)<int(results.size())) ++topRow;
            chosen=-1;
            invalidateResults(w);
            return 0;
        }
        if(header&&p.y>=0&&p.y<px(46)){
            static int delta=0;
            delta+=GET_WHEEL_DELTA_WPARAM(wp)*(msg==WM_MOUSEWHEEL?-1:1);
            if(abs(delta)>=WHEEL_DELTA){
                scrollTabs(w,delta/WHEEL_DELTA);
                delta%=WHEEL_DELTA;
            }
        }
        return 0;
    }
    case WM_NCMOUSEMOVE:{
        if(frozenCount){
            if(!overStrip(w)) releaseSlots(w);
            else{
                TRACKMOUSEEVENT t{sizeof(t),TME_NONCLIENT|TME_LEAVE,w,0};
                TrackMouseEvent(&t);
            }
        }
        break;
    }
    case WM_NCMOUSELEAVE:
        if(frozenCount&&!overStrip(w)) releaseSlots(w);
        break;
    case WM_MOUSEMOVE:
        if(movingTool>=0){
            int id=toolTarget(GET_X_LPARAM(lp),GET_Y_LPARAM(lp));
            int target=id>=100&&id<108?id-100:-1;
            if(dropTool!=target){dropTool=target;InvalidateRect(w,nullptr,FALSE);}
            SetCursor(LoadCursor(nullptr,IDC_SIZEALL));return 0;
        }
        if(drag::state.index>=0){
            drag::move(w,GET_X_LPARAM(lp),GET_Y_LPARAM(lp));
            return 0;
        }
        if(dropdown&&GET_Y_LPARAM(lp)>=px(96)){
            int row=rowAt(w,GET_X_LPARAM(lp),GET_Y_LPARAM(lp));
            if(row!=chosen){ chosen=row; invalidateResults(w); }
            if(row>=0) return 0;
        }
        if(full&&!dropdown&&pressed<0){
            int y=GET_Y_LPARAM(lp);
            RECT area=noticeBounds();
            POINT point{GET_X_LPARAM(lp),y};
            if(y<px(104)) cancelHide(w);
            if(!header&&(y<px(8)||(noticeStart&&PtInRect(&area,point)))){
                reveal(w,true);
                TRACKMOUSEEVENT track{sizeof(track),TME_LEAVE,w,0};
                TrackMouseEvent(&track);
            }
            if(y>=px(104)) scheduleHide(w);
        }
        [[fallthrough]];
    case WM_MOUSELEAVE:{
        if(full&&!dropdown&&msg==WM_MOUSELEAVE&&pressed<0){
            POINT p;
            GetCursorPos(&p);
            ScreenToClient(w,&p);
            if(p.x<0||p.x>=width||p.y<0||p.y>=px(104)) scheduleHide(w);
            else cancelHide(w);
        }
        if(frozenCount&&!overStrip(w)) releaseSlots(w);
        int next=msg==WM_MOUSELEAVE?-1:hit(GET_X_LPARAM(lp),GET_Y_LPARAM(lp));
        if(next==zoomBadge&&!zoomExpanded&&hover!=zoomBadge)
            SetTimer(w,zoomHoverTimer,180,nullptr);
        if(zoomExpanded){
            if(next>=zoomLess&&next<=zoomMore) KillTimer(w,zoomTimer);
            else if(hover>=zoomLess&&hover<=zoomMore) SetTimer(w,zoomTimer,350,nullptr);
        }
        if(next!=hover){
            hover=next;
            TRACKMOUSEEVENT track{sizeof(track),TME_LEAVE,w,0};
            if(next>=0||full) TrackMouseEvent(&track);
            RECT r{0,0,width,px(96)};
            InvalidateRect(w,&r,FALSE);
        }
        return 0;
    }
    case WM_RBUTTONUP:{
        int x=GET_X_LPARAM(lp),y=GET_Y_LPARAM(lp);
        if(header&&y<px(46)){
            int id=hit(x,y);
            if(id>=tabBase){
                dismiss(w); POINT pt{x,y}; ClientToScreen(w,&pt);
                tabMenu(w,(id-tabBase)/3,pt);
            }
            return 0;
        }
        if(!header||y>=px(96)){
            dismiss(w);
            POINT pt{x,y};
            ClientToScreen(w,&pt);
            pageMenu(w,pt);
        }else if(y>=px(46)&&x>addressEnd+px(106)){
            dismiss(w);
            POINT pt{x,y};
            ClientToScreen(w,&pt);
            int id=hit(x,y);
            customize(w,pt,id>=toolBase&&id<toolBase+shown?id-toolBase:-1);
        }
        return 0;
    }
    case WM_CANCELMODE:
        if(GetCapture()==w) ReleaseCapture();
        break;
    case WM_CAPTURECHANGED:
        movingTool=dropTool=-1;
        drag::cancel(w);
        pressed=-1;
        return 0;
    case WM_MBUTTONDOWN:
    case WM_LBUTTONDOWN:{
        int x=GET_X_LPARAM(lp), y=GET_Y_LPARAM(lp);
        if(drag::state.index>=0) return 0;
        if(library::visible()) library::hide();
        int row=rowAt(w,x,y);
        if(row>=0){ chosen=row; accept(w); return 0; }
        dismiss(w);
        if(msg==WM_LBUTTONDOWN&&header&&y>=px(96)){
            for(auto& a:links) if(PtInRect(&a.r,{x,y})){
                if(internal()==10&&a.id>=100&&a.id<108){
                    movingTool=a.id-100;SetCapture(w);
                }else pageClick(w,a.id,a.value);
                return 0;
            }
        }
        pressed=hit(x,y);
        if(internal()==10&&msg==WM_LBUTTONDOWN&&pressed>=toolBase&&pressed<toolBase+shown){
            movingTool=toolTarget(x,y)-100;
            pressed=-1;SetCapture(w);return 0;
        }
        if(pressed>=tabBase&&(pressed-tabBase)%3==0&&msg==WM_LBUTTONDOWN&&(wp&(MK_CONTROL|MK_SHIFT))){
            selectTabs(w,(pressed-tabBase)/3,wp&MK_SHIFT); pressed=-1;return 0;
        }
        if(msg==WM_LBUTTONDOWN&&pressed>=tabBase&&(pressed-tabBase)%3==0)
            drag::begin((pressed-tabBase)/3,x,y);
        if(pressed>=0) SetCapture(w);
        else if(msg==WM_LBUTTONDOWN) SetFocus(header&&y<px(96)&&x>=px(8)&&x<addressEnd?edit:w);
        return 0;
    }
    case WM_MBUTTONUP:
    case WM_LBUTTONUP:{
        if(movingTool>=0){
            int from=movingTool,to=toolTarget(GET_X_LPARAM(lp),GET_Y_LPARAM(lp))-100;
            ReleaseCapture();
            if(to==from) pageClick(w,100+from,L"");
            else if(to>=0&&to<8){
                int v=order[from];order.erase(order.begin()+from);order.insert(order.begin()+to,v);
                preferences(w);
            }
            InvalidateRect(w,nullptr,FALSE);return 0;
        }
        int id=pressed;
        if(msg==WM_MBUTTONUP&&drag::state.index>=0) return 0;
        if(msg==WM_LBUTTONUP&&drag::state.moving){
            drag::move(w,GET_X_LPARAM(lp),GET_Y_LPARAM(lp));
            auto gesture=drag::state;
            ReleaseCapture();
            drag::finish(w,gesture);
            return 0;
        }
        ReleaseCapture();
        if(id<0||id!=hit(GET_X_LPARAM(lp),GET_Y_LPARAM(lp))) return 0;
        if(id>=tabBase){
            int index=(id-tabBase)/3, part=(id-tabBase)%3;
            if(index>=count()) return 0;
            if(msg==WM_MBUTTONUP||part==1) closeTab(w,index);
            else if(part==2){ tabs[index].muted=!tabs[index].muted; refresh(w); }
            else {saveAddress();activate(w,index);}
        } else if(msg==WM_LBUTTONUP){
            if(id>=toolBase&&id<toolBase+shown){
                toolAction(w,buttons[id-toolBase]);return 0;
            }
            switch(id){
            case 36:{ POINT p{width-px(76),px(92)};ClientToScreen(w,&p);overflowMenu(w,p);break; }
            case back: travel(w,true); break;
            case forward: travel(w,false); break;
            case reload: showInternal(w);break;
            case selector: changeMode(w,(mode+1)%4); break;
            case 0: PostMessage(w,WM_CLOSE,0,0); break;
            case prev: case nextTab: scrollTabs(w,id==prev?-1:1); break;
            case 1: if(full){ fullscreen(w); break; } ShowWindow(w,IsZoomed(w)?SW_RESTORE:SW_MAXIMIZE); break;
            case 2: ShowWindow(w,SW_MINIMIZE); break;
            case add: newTab(w); break;
            case goAction: SetFocus(edit); accept(w); break;
            case globeAction: SetFocus(edit); suggest(w); break;
            case installAction:
                MessageBox(w,L"PWA installation is unavailable in this offline build.",L"Install app",MB_OK);
                break;
            case zoomLess: changeZoom(w,-10); break;
            case zoomMore: changeZoom(w,10); break;
            case zoomBadge:
                zoomExpanded=true;
                SetTimer(w,zoomTimer,2000,nullptr);
                refresh(w);
                break;
            case star: toggleMark(w); break;
            case menu: showMenu(w); break;
            }
        }
        return 0;
    }
    case WM_ERASEBKGND:{
        // Before the first paint, the compositor may request a background only.
        // Later paints already cover their dirty region, including overlays.
        if(!firstFrameReady) return DefWindowProc(w,msg,wp,lp);
        return 1;
    }
    case WM_PAINT:{
        PAINTSTRUCT ps;
        HDC dc=BeginPaint(w,&ps);
        RECT r=ps.rcPaint;
        if(header){
            if(r.top<px(96)) paintHeader(w,dc);
            r.top=std::max<int>(r.top,px(96));
        }
        if(r.bottom>r.top){
            auto bg=(HBRUSH)GetClassLongPtr(w,GCLP_HBRBACKGROUND);
            if(noticeStart&&!header) paintNotice(dc,r,bg);
            else {
                // Keep the old list intact until the new offscreen bitmap is ready.
                RECT next=resultBounds(w), overlap{};
                if(IntersectRect(&overlap,&r,&next)){
                    int saved=SaveDC(dc);
                    ExcludeClipRect(dc,next.left,next.top,next.right,next.bottom);
                    FillRect(dc,&r,bg);
                    drawPage(w,dc);
                    RestoreDC(dc,saved);
                    drawResults(w,dc);
                }else {FillRect(dc,&r,bg);drawPage(w,dc);}
                lastResults=next;
            }
        }
        EndPaint(w,&ps);
        if(!IsRectEmpty(&ps.rcPaint)) firstFrameReady=true;
        return 0;
    }
    case WM_ENDSESSION: if(wp) session::save(w,true); return 0;
    case WM_DESTROY: session::save(w,true); PostQuitMessage(0); return 0;
    }
    return DefWindowProc(w,msg,wp,lp);
}

int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,PWSTR args,int show){
    Gdiplus::GdiplusStartupInput input;
    ULONG_PTR token;
    if(Gdiplus::GdiplusStartup(&token,&input,nullptr)!=Gdiplus::Ok) return 3;
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    std::wstring options=args;
    auto nameAt=options.find(L"--profile=");
    if(nameAt!=options.npos){
        auto name=options.substr(nameAt+10);
        if(validProfile(name)) profile=name;
    }
    if(!windows::receive(args)) return 4;
    privateWindow=options.starts_with(L"--private")||tabs[0].privateMode;
    tabs[0].privateMode=privateWindow;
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
    std::wstring caption=privateWindow?L"Browser  /  Private":L"Browser";
    if(profile!=L"Default") caption+=L"  /  "+profile;
    SetWindowText(w,caption.c_str());
    // Let DWM round restored windows and handle snapping/maximization.
    const DWORD roundCorners=2; // DWMWCP_ROUND on Windows 11
    DwmSetWindowAttribute(w,33,&roundCorners,sizeof(roundCorners));
    const BOOL dark=TRUE;
    DwmSetWindowAttribute(w,DWMWA_USE_IMMERSIVE_DARK_MODE,&dark,sizeof(dark));
    DwmSetWindowAttribute(w,DWMWA_CAPTION_COLOR,&page,sizeof(page));
    OleInitialize(nullptr);
    loadMarks();
    if(!loadSites()) MessageBox(w,L"Site history unavailable.",L"Browser",MB_ICONWARNING);
    std::error_code dirError;
    std::filesystem::create_directories(markFile().parent_path()/L"favicons",dirError);
    std::ifstream config(markFile().parent_path()/L"toolbar.txt");
    for(auto& state:status){
        int value;
        if(config>>value&&value>=0&&value<=2) state=value;
    }
    readPreferences();
    applyTools(w,false);
    bool explicitRestore=options.starts_with(L"--restore");
    int restored=session::start(w,options.empty()||explicitRestore,explicitRestore);
    if(restored<0){ MessageBox(w,L"No closed window to restore.",L"Session restore",MB_OK);return 0; }
    if(windows::incoming){
        auto r=windows::placement(windows::incoming->point);
        SetWindowPos(w,nullptr,r.left,r.top,r.right-r.left,r.bottom-r.top,SWP_NOZORDER|SWP_NOACTIVATE);
        activate(w,0);
    }
    // Resolve the final window size and paint the edit control and chrome
    // before allowing DWM to present the first frame.
    BOOL cloak=TRUE;
    bool cloaked=SUCCEEDED(DwmSetWindowAttribute(w,DWMWA_CLOAK,&cloak,sizeof(cloak)));
    ShowWindow(w,windows::incoming?SW_SHOWNORMAL:restored?restored:show==SW_SHOWNORMAL?SW_MAXIMIZE:show);
    if(IsWindowVisible(w)&&!IsIconic(w)){
        SetFocus(edit);
        RedrawWindow(w,nullptr,nullptr,RDW_INVALIDATE|RDW_ERASE|RDW_ALLCHILDREN|RDW_UPDATENOW);
        GdiFlush();
    }
    if(cloaked){
        cloak=FALSE;
        DwmSetWindowAttribute(w,DWMWA_CLOAK,&cloak,sizeof(cloak));
    }
    if(windows::incoming){
        InterlockedExchange(&windows::incoming->ready,1);
        UnmapViewOfFile(windows::incoming);
        windows::incoming=nullptr;
    }
    if(restored&&internal()>=3&&internal()<=5) showInternal(w);
    if(!privateWindow&&!session::enabled) MessageBox(w,L"Session storage unavailable. Changes may not be restored.",L"Browser",MB_ICONWARNING);
    session::save(w);
#ifdef BROWSER_SMOKE_TEST
#include "tests/smoke.inc"
#endif
    MSG m;
    while(GetMessage(&m,nullptr,0,0)>0){
        if(drag::state.index>=0&&(m.message==WM_KEYDOWN||m.message==WM_SYSKEYDOWN)){
            ReleaseCapture();
            if(m.wParam==VK_ESCAPE) continue;
        }
        if(movingTool>=0&&m.message==WM_KEYDOWN){ReleaseCapture();InvalidateRect(w,nullptr,FALSE);if(m.wParam==VK_ESCAPE) continue;}
        if(m.message==WM_SYSKEYDOWN&&(GetKeyState(VK_MENU)&0x8000)){
            if(m.wParam=='D'){reveal(w,true);SetFocus(edit);SendMessage(edit,EM_SETSEL,0,-1);continue;}
            if(m.wParam==VK_LEFT||m.wParam==VK_RIGHT){travel(w,m.wParam==VK_LEFT);continue;}
            if(m.wParam>='1'&&m.wParam<='9'){
                int i=m.wParam=='9'?count()-1:int(m.wParam-'1');
                if(i<count()) activate(w,i);
                continue;
            }
        }
        if(m.message==WM_KEYDOWN){
            bool ctrl=GetKeyState(VK_CONTROL)&0x8000,shift=GetKeyState(VK_SHIFT)&0x8000;
            if(m.wParam==VK_F6){
                if(GetFocus()==edit) SetFocus(w);
                else {reveal(w,true);SetFocus(edit);SendMessage(edit,EM_SETSEL,0,-1);}
                continue;
            }
            if(ctrl&&shift){
                if(m.wParam=='N'){launchWindow(w,L"--restore");continue;}
                if(m.wParam=='P'){launchWindow(w,L"--private");continue;}
                if(m.wParam=='B'){bookmarksBar=!bookmarksBar;preferences(w);continue;}
                if(m.wParam=='A'){openPage(w,6);continue;}
                if(m.wParam=='K'){reveal(w,true);SetFocus(edit);SendMessage(edit,EM_SETSEL,0,-1);changeMode(w,2);continue;}
                if(m.wParam==VK_NEXT||m.wParam==VK_PRIOR){
                    int to=std::clamp(active+(m.wParam==VK_NEXT?1:-1),0,count()-1);
                    std::swap(tabs[active],tabs[to]);activate(w,to);continue;
                }
            }
            if(ctrl&&m.wParam=='N'){launchWindow(w,privateWindow?L"--private":L"--new");continue;}
            if(m.hwnd==edit&&shift&&m.wParam==VK_DELETE&&dropdown){removeSuggestion(w);continue;}
            if(m.hwnd==edit&&ctrl&&m.wParam==VK_RETURN){
                auto q=inputText();
                DWORD a=0,b=0;SendMessage(edit,EM_GETSEL,(WPARAM)&a,(LPARAM)&b);
                if(a&&b==q.size()) q.resize(a);
                if(!q.empty()) navigate(w,L"https://www."+q+L".com/");
                continue;
            }
        }
        if(library::keys(m)) continue;
        if(m.message==WM_KEYDOWN&&!(GetKeyState(VK_MENU)&0x8000)){
            if(GetKeyState(VK_CONTROL)&0x8000){
                if(library::visible()&&(wcschr(L"DTWPL123456789",wchar_t(m.wParam))||
                   m.wParam==VK_TAB||m.wParam==VK_NEXT||m.wParam==VK_PRIOR||
                   (m.wParam>=VK_NUMPAD1&&m.wParam<=VK_NUMPAD9))) library::hide();
            }
            if(library::visible()&&m.wParam==VK_F11) library::hide();
        }
        if(m.message==WM_KEYDOWN&&m.hwnd==w&&(GetKeyState(VK_CONTROL)&0x8000)&&m.wParam==VK_DOWN&&internal()>=0){
            scrollPage=maxScroll;InvalidateRect(w,nullptr,FALSE);continue;
        }
        if(m.message==WM_KEYDOWN&&m.hwnd==edit){
            bool ctrl=GetKeyState(VK_CONTROL)&0x8000;
            if(m.wParam==VK_DOWN||m.wParam==VK_UP){
                int direction=m.wParam==VK_DOWN?1:-1;
                if(ctrl) changeMode(w,(mode+direction+4)%4);
                else moveChoice(w,direction);
                continue;
            }
            if(m.wParam==VK_ESCAPE){
                if(dropdown) dismiss(w);
                else if(mode){ activate(w,active); }
                continue;
            }
            if(m.wParam==VK_RETURN){ accept(w); continue; }
        }
        if(m.message==WM_KEYDOWN && m.wParam==VK_F11){
            if(!(m.lParam&(1L<<30))) fullscreen(w);
            continue;
        }
        if(m.message==WM_KEYDOWN && (GetKeyState(VK_CONTROL)&0x8000) &&
           !(GetKeyState(VK_MENU)&0x8000)){
            bool shift=GetKeyState(VK_SHIFT)&0x8000;
            switch(m.wParam){
            case VK_OEM_PLUS: case VK_ADD: changeZoom(w,10); continue;
            case VK_OEM_MINUS: case VK_SUBTRACT: changeZoom(w,-10); continue;
            case '0': case VK_NUMPAD0: changeZoom(w,0); continue;
            case 'D': toggleMark(w); continue;
            case 'T': newTab(w,shift); continue;
            case 'W': case VK_F4: closeTab(w,active); continue;
            case 'L': case 'A':
                reveal(w,true);
                SetFocus(edit);
                SendMessage(edit,EM_SETSEL,0,-1);
                if(m.wParam=='L') suggest(w);
                continue;
            case VK_TAB: case VK_NEXT: case VK_PRIOR:{
                bool back=m.wParam==VK_PRIOR||(m.wParam==VK_TAB&&shift);
                saveAddress();
                activate(w,(active+count()+(back?-1:1))%count());
                continue;
            }
            }
            auto key=m.wParam;
            if(key>=VK_NUMPAD1&&key<=VK_NUMPAD9) key=key-VK_NUMPAD1+'1';
            if(key>='1'&&key<='9'){
                int index=key=='9'?count()-1:int(key-'1');
                if(index<count()){ saveAddress(); activate(w,index); }
                continue;
            }
        }
        if(m.message==WM_KEYDOWN && m.wParam==VK_RETURN) continue;
        TranslateMessage(&m);
        DispatchMessage(&m);
    }
    OleUninitialize();
    if(db) sqlite3_close(db);
    DeleteObject(ui);  DeleteObject(fieldBrush);
    favicons.clear();
    Gdiplus::GdiplusShutdown(token);
    return 0;
}
