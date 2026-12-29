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
        if(!privateWindow||session::enabled||!tabs[0].privateMode) return 41;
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
        if(!privateWindow&&session::enabled){
            auto path=markFile().parent_path()/L"sites.sqlite";
            if(path.wstring().find(L"test-profile")==std::wstring::npos&&path.wstring().find(L"qa")==std::wstring::npos) return 37;
        }
        DestroyWindow(w);return 0;
    }
    if(!session::enabled) return 31;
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
