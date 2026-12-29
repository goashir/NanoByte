    if(options==L"--permissions"){
        SetWindowPos(w,nullptr,0,0,px(820),px(600),SWP_NOACTIVATE);
        navigate(w,L"https://plain.test/");
        if(permissions::visible()||permissions::indicated()) return 121;
        auto awaitRequest=[&]{
            for(int i=0;i<200&&!permissions::pending();++i){Sleep(10);tickLoads(w,GetTickCount64());}
        };
        navigate(w,L"https://meet.test/");
        awaitRequest();
        if(!permissions::visible()||!permissions::pending()||hit(px(58),px(71))!=permissions::button) return 122;
        auto popup=[](){
            HWND panel=nullptr;
            while((panel=FindWindowEx(nullptr,panel,L"BrowserPermissionPanel",nullptr))){
                DWORD pid=0;GetWindowThreadProcessId(panel,&pid);
                if(pid==GetCurrentProcessId()) return panel;
            }
            return HWND(nullptr);
        };
        auto click=[&](int x,int y){
            HWND h=popup();
            auto pt=MAKELPARAM(px(x),px(y));
            SendMessage(h,WM_LBUTTONDOWN,MK_LBUTTON,pt);
            SendMessage(h,WM_LBUTTONUP,0,pt);
        };
        if(!popup()) return 123;
        click(265,104);
        if(!permissions::visible()||tabs[active].permissions[0].answer!=1) return 124;
        for(int i=0;i<100&&!tabs[active].worker->granted(0);++i) Sleep(10);
        if(!tabs[active].worker->granted(0)||tabs[active].worker->granted(1)) return 133;
        Surface canvas;
        auto screen=GetDC(w);
        auto h=canvas.acquire(screen,width,px(600));
        ReleaseDC(w,screen);
        paintHeader(w,h);
        paintContent(w,h,{0,px(96),width,px(600)});
        SetViewportOrgEx(h,px(icons.left),px(61),nullptr);
        SendMessage(edit,WM_PRINTCLIENT,(WPARAM)h,PRF_CLIENT);
        SetViewportOrgEx(h,px(12),px(92),nullptr);
        auto clip=CreateRectRgn(0,0,0,0);
        GetWindowRgn(popup(),clip);
        OffsetRgn(clip,px(12),px(92));
        SelectClipRgn(h,clip);
        DeleteObject(clip);
        SendMessage(popup(),WM_PRINTCLIENT,(WPARAM)h,PRF_CLIENT);
        SelectClipRgn(h,nullptr);
        SetViewportOrgEx(h,0,0,nullptr);
        if(!preview(h,L"build/permissions.png",px(340))) return 125;
        click(336,148);
        if(permissions::visible()||permissions::pending()||tabs[active].permissions[1].answer!=2) return 126;
        permissions::toggle(w);
        newTab(w);
        if(permissions::visible()||permissions::indicated()) return 127;
        activate(w,0);
        if(!permissions::indicated()||permissions::pending()) return 128;
        navigate(w,L"about:permissions");
        if(!permissions::visible()||tabs[active].permissions.size()!=40) return 129;
        MSG esc{};esc.message=WM_KEYDOWN;esc.wParam=VK_ESCAPE;
        if(!permissions::relay(w,esc)||permissions::visible()||!permissions::pending()) return 130;
        navigate(w,L"https://push.test/");
        awaitRequest();
        if(tabs[active].permissions.size()!=1||tabs[active].permissions.front().kind!=2) return 131;
        click(331,104);
        if(permissions::visible()) return 132;
        DestroyWindow(w);return 0;
    }
    if(options==L"--peer-host"){
        navigate(w,L"https://remote.example/");
        newTab(w,false,true);navigate(w,L"https://secret.example/");
        activate(w,0);
        auto until=GetTickCount64()+10000;
        while(count()<3&&GetTickCount64()<until){
            MSG msg{};
            while(PeekMessage(&msg,nullptr,0,0,PM_REMOVE)) DispatchMessage(&msg);
            MsgWaitForMultipleObjects(0,nullptr,FALSE,15,QS_ALLINPUT);
        }
        bool ok=count()==3&&tabs[active].location==L"https://moved.example/"&&tabs[active].zoom==130;
        DestroyWindow(w);return ok?0:105;
    }
    if(options==L"--peer-client"){
        std::vector<Result> found;
        for(int i=0;i<80;i++){
            found.clear();peerTabs(w,found,L".example/");
            if(!found.empty()) break;
            Sleep(40);
        }
        if(found.size()!=1||found.front().site.url!=L"https://remote.example/") return 106;
        newTab(w);navigate(w,L"https://moved.example/");tabs[active].zoom=130;
        extern bool transferCheck(HWND,HWND);
        if(!transferCheck(w,found[0].peer)||count()!=1||!closed.empty()) return 107;
        DestroyWindow(w);return 0;
    }
    extern bool treeCheck(HWND);
    if(options==L"--workspace"){
        if(!treeCheck(w)) return 108;
        navigate(w,L"https://first.test/");
        newTab(w);navigate(w,L"https://second.test/");
        tabs[active].pinned=true;activate(w,active);
        if(active!=0||!tabs[0].pinned) return 91;
        newTab(w);activate(w,0);activate(w,2);closeTab(w,2);
        if(active!=0) return 92;
        tabs[0].group=tabs[1].group=L"Test";
        tabs[0].collapsed=tabs[1].collapsed=true;
        mapTabs();
        if(displayed()!=1) return 93;
        activate(w,1);
        if(displayed()!=2) return 94;
        sleepTab(w,0);
        if(!tabs[0].sleeping) return 95;
        activate(w,0);
        if(tabs[0].sleeping) return 96;
        remember({L"Frequent",L"https://frequent.test/"});
        remember({L"Frequent",L"https://frequent.test/"});
        auto site=findSite(L"https://frequent.test/");
        if(!site||site->score<1.9||site->day.empty()) return 97;
        for(auto q:{L"@tabs first",L"@history frequent"}){
            SetWindowText(edit,q);SendMessage(edit,EM_SETSEL,0,0);suggest(w);
            if(results.empty()) return 98;
        }
        appearance::providers.push_back({L"Example",L"https://test.local/?q=%s"});
        engine=3;
        if(searchUrl(L"two words")!=L"https://test.local/?q=two%20words") return 99;
        appearance::theme=1;appearance::accent=1;appearance::apply(w);appearance::save();
        SetWindowPos(w,nullptr,0,0,px(1060),px(830),SWP_NOACTIVATE);
        openPage(w,2);
        Surface canvas;
        auto screen=GetDC(w);
        auto h=canvas.acquire(screen,width,px(830));
        ReleaseDC(w,screen);
        paintHeader(w,h);paintContent(w,h,{0,px(96),width,px(830)});
        if(tabs[active].preview.empty()||!preview(h,L"build/light.png",px(830))) return 100;
        pageClick(w,65,L"");
        SendMessage(w,WM_CHAR,L't',0);
        if(settingsQuery!=L"t") return 101;
        DestroyWindow(w);return 0;
    }
    if(options==L"--restore-layout"){
        if(!restored||count()!=2||!tabs[0].pinned||tabs[0].zoom!=100) return 110;
        DestroyWindow(w);return 0;
    }
    if(options==L"--persistence"){
        if(appearance::theme!=1||!appearance::light||engine!=3) return 102;
        if(!findSite(L"https://frequent.test/")) return 103;
        if(!treeCheck(w)) return 109;
        DestroyWindow(w);return 0;
    }
    if(options==L"--close-last"){
        navigate(w,L"https://closed-last.test/");
        closeTab(w,0);
        DestroyWindow(w);
        return 0;
    }
    if(options==L"--restore-check"){
        if(!restored||count()!=1||!tabs[0].address.empty()||closed.size()!=1) return 87;
        newTab(w,true);
        if(tabs[active].location!=L"https://closed-last.test/") return 88;
        DestroyWindow(w);
        return 0;
    }
if(options.starts_with(L"--private")){
        if(!privateWindow||session::enabled()||!tabs[0].privateMode) return 41;
        newTab(w);
        navigate(w,L"https://private.invalid/");
        if(!tabs.back().privateMode) return 42;
        DestroyWindow(w);return 0;
    }
    if(options.empty()){
        if(count()!=3||active!=1||closed.size()!=1) return 11;
        if(tabs[1].zoom!=140||tabs[1].color!=2||tabs[1].group!=L"\u062a\u0633\u062a") return 12;
        if(tabs[0].address!=L"https://a.test"||tabs[2].address!=L"https://c.test") return 13;
        if(!restored) return 14;
        WINDOWPLACEMENT wp{};wp.length=sizeof(wp);GetWindowPlacement(w,&wp);
        if(wp.rcNormalPosition.right-wp.rcNormalPosition.left!=850) return 15;
        DestroyWindow(w);return 0;
    }
    if(options.starts_with(L"--feature")){
        if(cleanUrl(L"https://x/?utm_source=z&a=1&fbclid=2#p")!=L"https://x/?a=1#p") return 21;
        if(searchUrl(L"!d a b")!=L"https://duckduckgo.com/?q=a%20b") return 22;
        for(int i=0;i<11;++i){
            openPage(w,i);
            if(internal()!=i) return 23;
            UpdateWindow(w);
        }
        travel(w,true); if(internal()!=9) return 24;
        travel(w,false); if(internal()!=10) return 25;
        SetWindowText(edit,L"zoo");SendMessage(edit,EM_SETSEL,3,3);
        suggest(w);completeInput();
        if(inputText().size()<=3||LOWORD(SendMessage(edit,EM_GETSEL,0,0))!=3) return 26;
        newTab(w);newTab(w);selectTabs(w,0,true);
        if(!tabs[0].selected||!tabs[1].selected) return 27;
        SetWindowPos(w,nullptr,0,0,px(820),px(670),SWP_NOACTIVATE);
        activate(w,0);
        openPage(w,10);
        bookmarksBar=true;
        progress=1;
        HDC h=CreateCompatibleDC(nullptr);
        BITMAPINFO bi{};
        int H=px(670);
        bi.bmiHeader={sizeof(BITMAPINFOHEADER),width,-H,1,32,BI_RGB,0,0,0,0,0};
        void* data;
        auto bm=CreateDIBSection(h,&bi,DIB_RGB_COLORS,&data,nullptr,0);
        auto old=SelectObject(h,bm);
        RECT r{0,0,width,H};
        FillRect(h,&r,(HBRUSH)GetClassLongPtr(w,GCLP_HBRBACKGROUND));
        drawChrome(h,w);
        drawPage(w,h);
        SetViewportOrgEx(h,px(icons.left),px(61),nullptr);
        SendMessage(edit,WM_PRINTCLIENT,(WPARAM)h,PRF_CLIENT);
        GdiFlush();
        if(auto file=fopen("build/customize.bmp","wb")){
            int size=width*H*4;
            BITMAPFILEHEADER hdr{0x4d42,DWORD(size+54),0,0,54};
            fwrite(&hdr,14,1,file);fwrite(&bi,40,1,file);fwrite(data,size,1,file);
            fclose(file);
        }
        SelectObject(h,old);DeleteObject(bm);DeleteDC(h);
        auto point=[](int id){
            for(auto& a:links) if(a.id==id) return MAKELPARAM(a.r.left+5,a.r.top+5);
            return LPARAM(0);
        };
        auto original=order[0];
        SendMessage(w,WM_LBUTTONDOWN,MK_LBUTTON,point(100));
        SendMessage(w,WM_MOUSEMOVE,MK_LBUTTON,point(102));
        SendMessage(w,WM_LBUTTONUP,0,point(102));
        if(order[2]!=original) return 28;
        SetWindowPos(w,nullptr,0,0,px(480),px(600),SWP_NOACTIVATE);
        if(!overflow||hit(width-px(76),px(71))!=36) return 29;
        activate(w,0);
        SetWindowText(edit,L"zoomit");
        changeMode(w,1);
        chosen=0;
        auto initial=results.size();
        if(!initial) return 32;
        removeSuggestion(w);
        if(results.size()+1!=initial) return 33;
        auto saved=tabs[active].address;
        changeMode(w,2);
        SetWindowText(edit,L"find-a-tab");
        if(tabs[active].address!=saved) return 34;
        activate(w,1);
        PostMessage(w,WM_KEYDOWN,VK_DOWN,0);
        PostMessage(w,WM_KEYDOWN,VK_DOWN,0);
        PostMessage(w,WM_KEYDOWN,VK_RETURN,0);
        int start=count();
        tabMenu(w,1,{100,100});
        if(count()!=start+1) return 35;
        SetWindowText(edit,L"about:settings");
        accept(w);
        if(internal()!=2) return 36;
        if(!privateWindow&&session::enabled()){
            auto path=markFile().parent_path()/L"sites.sqlite";
            if(path.wstring().find(L"test-profile")==std::wstring::npos&&path.wstring().find(L"qa")==std::wstring::npos) return 37;
        }
        DestroyWindow(w);return 0;
    }
    if(!session::enabled()) return 31;
    SetWindowPos(w,nullptr,20,20,850,590,SWP_NOACTIVATE);
    navigate(w,L"https://a.test");
    newTab(w);navigate(w,L"about:settings");
    tabs[1].group=L"\u062a\u0633\u062a"; tabs[1].color=2;tabs[1].zoom=140;
    newTab(w);navigate(w,L"https://c.test");
    newTab(w);navigate(w,L"https://closed.test");
    closeTab(w,3);
    activate(w,1);
    newTab(w,false,true);navigate(w,L"https://private.invalid/");
    closeTab(w,3);activate(w,1);
    if(options.starts_with(L"--crash")){
        session::save(w);Sleep(700);ExitProcess(0);
    }
    DestroyWindow(w);
    return 0;
