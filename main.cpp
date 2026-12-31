#include "src/ui/controls.h"
#include "src/drag.h"
#include "src/navigation.h"
#include "src/engine/network.h"
#include "src/storage/download.h"
#ifdef BROWSER_SMOKE_TEST
#include <psapi.h>
#include "src/ui/surface.h"
#include "src/ui/document_layout.h"
#include "src/ui/permissions.h"
#include "src/engine/websocket.h"
#include "src/engine/markup_text.h"
#include "src/storage/lru.h"
#include "tests/graphics.inc"
void paintTestMenu(HDC);
int runChecks(HWND w,const std::wstring& options,int restored){
    if(options==L"--graphics") return graphicsChecks(w);
    if(options==L"--scroll") return scrollChecks(w);
#include "tests/runtime.inc"
#include "tests/compare.inc"
#include "tests/markup.inc"
#include "tests/stress.inc"
#include "tests/smoke.inc"
}
#endif

static int runBrowser(HINSTANCE instance,PWSTR args,int show){
    std::wstring options=args;
    auto nameAt=options.find(L"--profile=");
    if(nameAt!=options.npos){
        auto name=options.substr(nameAt+10);
        if(validProfile(name)) browser().profile=name;
    }
    if(!windows::receive(args)) return 4;
    privateWindow=options.starts_with(L"--private")||tabs[0].privateMode;
    tabs[0].privateMode=privateWindow;
    appearance::load();
    WNDCLASS wc{};
    wc.hInstance=instance;
    wc.lpszClassName=L"BrowserShell";
    wc.lpfnWndProc=procedure;
    wc.hCursor=LoadCursor(nullptr,IDC_ARROW);
    wc.hbrBackground=CreateSolidBrush(page);
    if(!RegisterClass(&wc)){ DeleteObject(wc.hbrBackground); return 1; }
    HWND w=CreateWindow(wc.lpszClassName,L"NanoByte",WS_OVERLAPPEDWINDOW|WS_CLIPCHILDREN,
                        CW_USEDEFAULT,CW_USEDEFAULT,CW_USEDEFAULT,CW_USEDEFAULT,
                        nullptr,nullptr,instance,nullptr);
    if(!w) return 2;
    std::wstring caption=privateWindow?L"NanoByte  /  Private":L"NanoByte";
    if(browser().profile!=L"Default") caption+=L"  /  "+browser().profile;
    SetWindowText(w,caption.c_str());
    // Let DWM round restored windows and handle snapping/maximization.
    const DWORD roundCorners=2; // DWMWCP_ROUND on Windows 11
    DwmSetWindowAttribute(w,33,&roundCorners,sizeof(roundCorners));
    const BOOL dark=!appearance::light;
    DwmSetWindowAttribute(w,DWMWA_USE_IMMERSIVE_DARK_MODE,&dark,sizeof(dark));
    DwmSetWindowAttribute(w,DWMWA_CAPTION_COLOR,&page,sizeof(page));
    loadMarks();readTree();
    if(!loadSites()) MessageBox(w,L"Site history unavailable.",L"NanoByte",MB_ICONWARNING);
    std::error_code dirError;
    std::filesystem::create_directories(markFile().parent_path()/L"favicons",dirError);
    if(!privateWindow&&!dirError)net::diskPath((markFile().parent_path()/L"http-cache.sqlite").wstring());
    std::ifstream config(markFile().parent_path()/L"toolbar.txt");
    for(auto& state:status){
        int value;
        if(config>>value&&value>=0&&value<=2) state=value;
    }
    if(engine<3) readPreferences();
    else {int selected=engine;readPreferences();engine=selected;}
    applyTools(w,false);
    bool explicitRestore=options.starts_with(L"--restore");
    int restored=session::start(w,options.empty()||explicitRestore,explicitRestore);
    if(restored<0){
        MessageBox(w,L"No closed window to restore.",L"Session restore",MB_OK);
        DestroyWindow(w);
        return 0;
    }
    downloads::restore();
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
    if(!privateWindow&&!session::enabled()) MessageBox(w,L"Session storage unavailable. Changes may not be restored.",L"NanoByte",MB_ICONWARNING);
    session::save(w);
    int result=0;
#ifdef BROWSER_SMOKE_TEST
    result=runChecks(w,options,restored);
    if(IsWindow(w)) DestroyWindow(w);
#else
    runLoop(w);
#endif
    return result;
}

int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,PWSTR args,int show){
    if(!wcsncmp(args,L"--engine=",9)) return web::runWorker(args+9);
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    Gdiplus::GdiplusStartupInput input;
    ULONG_PTR token;
    if(Gdiplus::GdiplusStartup(&token,&input,nullptr)!=Gdiplus::Ok) return 3;
    HRESULT ole=OleInitialize(nullptr);
    int result=runBrowser(instance,args,show);
    UnregisterClass(L"BrowserShell",instance);
    tabs.clear();closed.clear();
    downloads::shutdown();
    net::shutdown();
    closeSites();
    DeleteObject(ui);
    DeleteObject(headingFont);
    DeleteObject(fieldBrush);
    releaseChromeFonts();releaseIcons();releaseDocumentGraphics();
    Gdiplus::GdiplusShutdown(token);
    if(SUCCEEDED(ole)) OleUninitialize();
    return result;
}
