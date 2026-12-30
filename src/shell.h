#pragma once
#include "tabs.h"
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

#include <map>
#include <sstream>

inline COLORREF page=RGB(28,27,34), field=RGB(25,22,37);
extern HBRUSH fieldBrush;
extern HWND edit;
extern HFONT ui, headingFont;
extern int dpi,width,addressEnd,hover;
inline int px(int n) { return MulDiv(n,dpi,96); }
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
};
extern Typography typeface;
std::filesystem::path profileRoot();
inline bool pagePrintingEnabled=false;
extern bool privateWindow,overflow,bookmarksBar,full,header,liveTitles;
inline constexpr bool animations=true;
extern WINDOWPLACEMENT previousPlacement;
extern std::vector<int> order,buttons;
extern int status[8],mode,shown,engine;
constexpr LPCWSTR modes[]={L"",L"History",L"Tabs",L"Google"};
constexpr LPCWSTR toolNames[]={L"Downloads",L"Protection",L"History",L"Bookmarks",L"New tab",L"Private window",L"Fullscreen",L"Settings"};
constexpr LPCWSTR glyphs[]={L"\uE896",L"\uEA18",L"\uE81C",L"\uE735",L"\uE710",L"\uE72E",L"\uE740",L"\uE713"};
constexpr LPCWSTR engines[]={L"Google",L"Bing",L"DuckDuckGo"};
enum class PageKind { Home, Google, Site };
constexpr int goAction=30, globeAction=31, installAction=32, star=7;
constexpr int zoomLess=33, zoomBadge=34, zoomMore=35;
constexpr UINT zoomTimer=8, zoomHoverTimer=9;
struct AddressIcons {
    PageKind kind=PageKind::Home;
    bool saved=false;
    int primary=goAction, secondary=-1;
    int left=20, zoomRight=0, zoomWidth=0, actionOffset=17;
};
extern AddressIcons icons;
extern bool zoomExpanded;
inline auto& marks(){ return tabs[active].privateMode?browser().privateMarks:browser().bookmarks; }
constexpr int add=3, menu=4, prev=5, nextTab=6, back=8, forward=9, reload=10, selector=11, toolBase=12, tabBase=40;
constexpr unsigned colors[]={0xffaf8aff,0xff51c8ff,0xff6eddb1,0xffffbd62,0xffff7e98,0xffcf84ec};
extern int first,pressed,frozenCount;
extern bool follow;
inline std::vector<int> stripMap;
inline int displayed(){return stripMap.empty()?count():int(stripMap.size());}
inline int slotCount(){ return frozenCount?frozenCount:displayed(); }
void mapTabs();
void sleepTab(HWND,int);
int mostRecent(int fallback);
struct Strip {
    int available=std::max(px(100),width-px(225));
    bool overflow=slotCount()>available/px(96);
    int left=px(overflow?36:8);
    int visible=overflow?std::max(1,(available-px(56))/px(96)):slotCount();
    int step=std::min(px(225),(available-(overflow?px(56):0))/visible);
    int right=left+visible*step;
    int plus=right+(overflow?px(28):0);
    int index(int j) const { if(first+j>=displayed()) return -1;
        return stripMap.empty()?first+j:stripMap[first+j]; }
    Strip(){
        first=std::clamp(first,0,slotCount()-visible);
        if(follow&&!frozenCount){
            int focus=stripMap.empty()?active:int(std::find(stripMap.begin(),stripMap.end(),active)-stripMap.begin());
            if(focus<displayed()) first=std::clamp(first,focus-visible+1,focus);
        }
        follow=false;
    }
};
struct Position { float left=0, size=0; };
extern std::vector<Position> origins;
extern float progress;
extern ULONGLONG started;
extern ULONGLONG noticeStart;
constexpr UINT noticeTimer=1, hideTimer=3;
extern bool hidePending;
inline int logWidth(){return width>=px(640)?110:0;}
inline int toolOffset(int i){return logWidth()+76+36*(shown-1-i+int(overflow));}
void placeAddress();
void layout(HWND window);
std::filesystem::path markFile();

bool validProfile(const std::wstring& name);
void applyTools(HWND,bool);
void scale(HWND);
void refresh(HWND);
RECT noticeBounds();
void stopNotice(HWND);
void cancelHide(HWND);
void scheduleHide(HWND);
void reveal(HWND,bool);
void fullscreen(HWND);
PageKind pageKind();
std::wstring markAddress();
void changeZoom(HWND,int);
void loadMarks();
void saveMarks(HWND);
void toggleMark(HWND);
void transfer(HWND,bool);
std::wstring inputText();
void saveAddress();
void changeMode(HWND,int);
void activate(HWND,int);
void switchTab(HWND,int);
void newTab(HWND,bool reopen=false,bool priv=false);
void closeTab(HWND,int);
int hit(int,int);
void scrollTabs(HWND,int);
Position position(const Strip&,int);
float plusX(const Strip&);
void snapshot();
void animate(HWND);
bool overStrip(HWND);
void releaseSlots(HWND);
void showInternal(HWND);
int internal();
void openPage(HWND,int);
void preferences(HWND);
void readPreferences();
void launchWindow(HWND,std::wstring,std::wstring name=L"");
void selectTabs(HWND,int,bool);

namespace session {
    bool enabled();
    constexpr UINT timer=22;
    void mark(HWND);
    void save(HWND,bool done=false);
    int start(HWND,bool restore,bool explicitRequest);
}
void moveToPeer(HWND,int,POINT);
bool dropOnPeer(HWND,int,POINT);
LRESULT peerMessage(HWND,HWND,const COPYDATASTRUCT*);

namespace appearance {
extern int theme,accent;
extern bool light;
COLORREF color(COLORREF);
unsigned paint(unsigned);
void apply(HWND);
void load();
void save();
void manage(HWND);
void site(HWND);
extern std::vector<std::pair<std::wstring,std::wstring>> providers;
LPCWSTR provider();
}
