// Exercise real Win32 paint and menu lifetimes with an isolated hidden owner.
static HWND popupSeen;
static BYTE openedAlpha;
static ULONGLONG menuDeadline;
static void CALLBACK dismissTestMenu(HWND w,UINT,UINT_PTR id,DWORD){

    popupSeen=GetCapture();
    DWORD flags=0;
    GetLayeredWindowAttributes(popupSeen,nullptr,&openedAlpha,&flags);
    if(openedAlpha!=255&&GetTickCount64()<menuDeadline) return;
    KillTimer(w,id);
    PostMessage(w,WM_KEYDOWN,VK_ESCAPE,0);
}

static bool preview(HDC dc,LPCWSTR file,int height){
    // Save the real test pixels for visual inspection, including the native edit.
    Gdiplus::Bitmap preview(width,height,PixelFormat32bppRGB);
    {
        Gdiplus::Graphics graphics(&preview);
        HDC h=graphics.GetHDC();
        BitBlt(h,0,0,width,height,dc,0,0,SRCCOPY);
        graphics.ReleaseHDC(h);
    }
    const CLSID png={0x557cf406,0x1a04,0x11d3,{0x9a,0x73,0,0,0xf8,0x1e,0xf3,0x2e}};
    return preview.Save(file,&png,nullptr)==Gdiplus::Ok;
}

static int graphicsChecks(HWND w){
    auto request=web::offlineEngine().navigate(L"https://sample.test/",false,100);
    if(!request||request->progress(100)<=0||request->progress(700)<=request->progress(100)||
       request->progress(1299)>=1||request->progress(1300)<1) return 50;
    if(web::offlineEngine().navigate(L"about:settings",false,0)) return 51;

    SetWindowPos(w,nullptr,0,0,px(960),px(680),SWP_NOACTIVATE);
    navigate(w,L"https://sample.test/");
    auto firstRequest=tabs[0].load.request.get();
    newTab(w);
    navigate(w,L"https://other.test/");
    if(!firstRequest||!tabs[1].load||tabs[0].load.request.get()!=firstRequest) return 52;
    stopLoading(w);
    std::swap(tabs[0],tabs[1]);
    if(tabs[0].load||tabs[1].load.request.get()!=firstRequest) return 53;
    Tab copy=tabs[1];
    if(copy.load) return 54;
    activate(w,1);
    reloadPage(w);
    for(int i=0;i<300&&tabs[1].load.fraction<.4f;i++){Sleep(10);tickLoads(w,GetTickCount64());}
    if(!tabs[1].load||tabs[1].load.fraction<.4f) return 55;
    KillTimer(w,2);
    progress=1;
    HDC screen=GetDC(w);
    Surface image;
    HDC h=image.acquire(screen,width,px(680));
    ReleaseDC(w,screen);
    if(!h) return 56;
    paintHeader(w,h);
    auto bar=GetPixel(h,px(40),px(94));
    SetWindowText(edit,L"zoo");
    SendMessage(edit,EM_SETSEL,3,3);
    suggest(w);
    paintHeader(w,h);
    paintContent(w,h,{0,px(96),width,px(680)});
    SetViewportOrgEx(h,px(icons.left),px(61),nullptr);
    SendMessage(edit,WM_PRINTCLIENT,(WPARAM)h,PRF_CLIENT);
    SetViewportOrgEx(h,0,0,nullptr);
    if(!preview(h,L"build/loading.png",px(560))) return 67;
    dismiss(w);
    for(int i=0;i<300&&tabs[1].load;i++){Sleep(10);tickLoads(w,GetTickCount64());}
    paintHeader(w,h);
    if(tabs[1].load||bar==CLR_INVALID||bar==GetPixel(h,px(40),px(94))) return 57;
    reloadPage(w);
    closeTab(w,1);
    if(closed.empty()||closed.back().load) return 58;
    newTab(w,true);
    if(tabs[active].load) return 59;
    openPage(w,2);
    if(tabs[active].load) return 60;

    mode=1;
    SetWindowText(edit,L"zoo");
    SendMessage(edit,EM_SETSEL,3,3);
    suggest(w);
    if(!dropdown) return 61;
    RECT content{0,px(96),width,px(680)};
    paintContent(w,h,content);
    auto panel=GetPixel(h,px(16),px(108));
    SetWindowText(edit,L"no-such-address-999999");
    suggest(w);
    paintContent(w,h,content);
    if(dropdown||panel==CLR_INVALID||panel==GetPixel(h,px(16),px(108))) return 62;
    mode=0;
    // A fullscreen overlay must leave internal content at the same position.
    full=true;
    header=false;
    noticeStart=GetTickCount64();
    paintContent(w,h,{0,0,width,px(680)});
    if(links.empty()) return 68;
    auto firstLink=links.front();
    stopNotice(w);
    header=true;
    paintContent(w,h,content);
    // The visible bookmarks toolbar can prepend links of its own.
    if(std::none_of(links.begin(),links.end(),[&](const Link& link){
        return link.id==firstLink.id&&EqualRect(&firstLink.r,&link.r);
    })) return 69;
    full=false;
    // Application motion is independent of the Windows setting.
    static_assert(animations);
    DWORD gdi=0,users=0;
    for(int i=0;i<5;i++){
        tooltip::show(w,{25,25},L"Tooltip   Ctrl+T");
        tooltip::hide(w);
        openedAlpha=0;
        popupSeen=nullptr;
        menuDeadline=GetTickCount64()+1500;
        PostMessage(w,WM_KEYDOWN,VK_DOWN,0);
        if(!SetTimer(w,80,50,dismissTestMenu)) return 63;
        trackActions(w,{px(320),px(96)});
        if(!popupSeen||openedAlpha!=255) return 64;
        ULONGLONG until=GetTickCount64()+1500;
        while(IsWindow(popupSeen)&&GetTickCount64()<until){
            MSG msg{};
            while(PeekMessage(&msg,nullptr,0,0,PM_REMOVE)) DispatchMessage(&msg);
            MsgWaitForMultipleObjects(0,nullptr,FALSE,15,QS_ALLINPUT);
        }
        if(IsWindow(popupSeen)) return 65;
        GdiFlush();
        DWORD g=GetGuiResources(GetCurrentProcess(),GR_GDIOBJECTS);
        DWORD u=GetGuiResources(GetCurrentProcess(),GR_USEROBJECTS);
        if(i==1){gdi=g;users=u;}
        if(i>1&&(g>gdi+1||u>users+1)) return 66;
    }
    SetWindowPos(w,nullptr,0,0,px(960),px(960),SWP_NOACTIVATE);
    SetWindowText(edit,L"about:");
    SendMessage(edit,EM_SETSEL,6,6);
    suggest(w);
    if(!dropdown||results.size()!=12) return 81;
    SetWindowText(edit,L"about:set");
    SendMessage(edit,EM_SETSEL,9,9);
    suggest(w);
    if(results.size()!=1||results.front().source!=InternalPage) return 82;
    chosen=0;accept(w);
    if(internal()!=2) return 83;
    status[0]=status[1]=status[7]=2;
    applyTools(w,false);
    Surface pageImage;
    auto dc=pageImage.acquire(h,width,px(960));
    for(int id:{2,10}){
        openPage(w,id);
        paintHeader(w,dc);
        paintContent(w,dc,{0,px(96),width,px(960)});
        SetViewportOrgEx(dc,px(icons.left),px(61),nullptr);
        SendMessage(edit,WM_PRINTCLIENT,(WPARAM)dc,PRF_CLIENT);
        SetViewportOrgEx(dc,0,0,nullptr);
        if(!preview(dc,id==2?L"build/settings.png":L"build/customize.png",px(960))) return 84;
    }
    if(shown<2) return 89;
    {
        int tool=buttons[0];
        auto pos=[](int i){return MAKELPARAM(width-px(toolOffset(i)),px(71));};
        SendMessage(w,WM_LBUTTONDOWN,MK_LBUTTON,pos(0));
        SendMessage(w,WM_MOUSEMOVE,MK_LBUTTON,pos(1));
        if(!toolDrag::active) return 85;
        SendMessage(w,WM_LBUTTONUP,0,pos(1));
        if(buttons[1]!=tool||toolDrag::active) return 86;
    }
    PostMessage(w,WM_KEYDOWN,VK_ESCAPE,0);
    trackActions(w,{px(320),px(96)});
    return 0;
}
