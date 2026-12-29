// Deterministic offscreen loop. Run only with an isolated smoke-test profile.
if(options==L"--stress"){
    SetWindowPos(w,nullptr,0,0,px(1100),px(720),SWP_NOACTIVATE);
    std::ofstream out("build/stress.csv");
    out<<"cycle,gdi,user,handles,private_bytes,working_set,render_p50_us,render_p95_us,filter_p50_us\n";
    for(int i=0;i<1000;i++){
        auto url=L"https://example"+std::to_wstring(i)+L".test";
        browser().history.rows.push_back({L"Website "+std::to_wstring(i),url});
        if(i%2==0) browser().bookmarks.insert(url);
    }
    indexHistory();
    tabs.resize(100);
    layout(w);
    HDC screen=GetDC(w), dc=CreateCompatibleDC(screen);
    HBITMAP image=CreateCompatibleBitmap(screen,width,px(720));
    auto old=SelectObject(dc,image);
    ReleaseDC(w,screen);
    LARGE_INTEGER freq{};
    QueryPerformanceFrequency(&freq);
    auto now=[](){ LARGE_INTEGER t{}; QueryPerformanceCounter(&t); return t.QuadPart; };
    DWORD startGdi=0,startUser=0,startHandles=0;
    SIZE_T startBytes=0;
    bool grew=false;
    for(int block=0;block<20;block++){
        std::vector<int> draw,filterTimes;
        for(int i=0;i<50;i++){
            library::show(w,i%2?library::History:library::Bookmarks);
            SetWindowText(library::query,L"exam");
            library::hide();
            SetWindowText(edit,i%2?L"exam":L"example2");
            auto t=now();
            suggest(w);
            filterTimes.push_back(int((now()-t)*1000000/freq.QuadPart));
            t=now();
            paintHeader(w,dc);
            drawResults(w,dc);
            GdiFlush();
            draw.push_back(int((now()-t)*1000000/freq.QuadPart));
            dismiss(w);
            paintTestMenu(dc);
            newTab(w);
            closeTab(w,count()-1);
        }
        GdiFlush();
        std::sort(draw.begin(),draw.end()); std::sort(filterTimes.begin(),filterTimes.end());
        auto process=GetCurrentProcess();
        PROCESS_MEMORY_COUNTERS_EX mem{};
        GetProcessMemoryInfo(process,(PROCESS_MEMORY_COUNTERS*)&mem,sizeof(mem));
        DWORD handles=0;GetProcessHandleCount(process,&handles);
        auto gdi=GetGuiResources(process,GR_GDIOBJECTS);
        auto users=GetGuiResources(process,GR_USEROBJECTS);
        if(!block){
            startGdi=gdi; startUser=users; startBytes=mem.PrivateUsage; startHandles=handles;
        }
        if(gdi>startGdi+2||users>startUser+2||handles>startHandles+8||
           mem.PrivateUsage>startBytes+4*1024*1024||mem.WorkingSetSize>1024*1024*1024) grew=true;
        out<<50*(block+1)<<','<<gdi<<','<<users
           <<','<<handles<<','<<mem.PrivateUsage<<','<<mem.WorkingSetSize<<','<<draw[25]<<','<<draw[47]<<','<<filterTimes[25]<<std::endl;
    }
    SelectObject(dc,old); DeleteObject(image); DeleteDC(dc);
    DestroyWindow(w);
    return !out?70:grew?71:0;
}
