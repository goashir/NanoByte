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

constexpr COLORREF page=RGB(28,27,34), field=RGB(25,22,37);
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
extern std::wstring profile;
extern std::filesystem::path profileRoot;
extern bool privateWindow,overflow,bookmarksBar,full,header,liveTitles;
extern bool animations;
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
extern std::set<std::wstring> bookmarks,privateMarks;
inline auto& marks(){ return tabs[active].privateMode?privateMarks:bookmarks; }
constexpr int add=3, menu=4, prev=5, nextTab=6, back=8, forward=9, reload=10, selector=11, toolBase=12, tabBase=40;
constexpr unsigned colors[]={0xffaf8aff,0xff51c8ff,0xff6eddb1,0xffffbd62,0xffff7e98,0xffcf84ec};
extern int first,pressed,frozenCount;
extern bool follow;
inline int slotCount(){ return frozenCount?frozenCount:count(); }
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
extern std::vector<Position> origins;
extern float progress;
extern ULONGLONG started;
extern int scrollPage;
extern ULONGLONG noticeStart;
constexpr UINT noticeTimer=1, hideTimer=3;
extern bool hidePending;
inline int toolOffset(int i){return 76+36*(shown-1-i+int(overflow));}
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
    extern bool enabled;
    constexpr UINT timer=22;
    void mark(HWND);
    void save(HWND,bool done=false);
    int start(HWND,bool restore,bool explicitRequest);
}
