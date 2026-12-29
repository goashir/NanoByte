if(options.starts_with(L"--network=")){
    auto base=L"http://127.0.0.1:"+options.substr(10);
    net::configure(false,L"direct");
    auto get=[&](std::wstring path,bool priv=false){
        auto page=net::fetch(base+path,priv);
        if(!page)return std::wstring();
        for(int i=0;i<500&&!page->done;i++)Sleep(10);
        return page->done?page->body:std::wstring();
    };
    navigate(w,base+L"/preview");
    for(int i=0;i<500&&tabs[active].load;i++){Sleep(10);tickLoads(w,GetTickCount64());}
    auto page=tabs[active].response;
    if(!page||!page->done||page->body!=L"ok"||tabs[active].load)return 160;
    if(get(L"/redirect")!=L"ok") return 161;
    if(get(L"/cookie")!=L"present"||get(L"/cookie",true)!=L"none") return 162;
    if(get(L"/cache")!=L"1"||get(L"/cache")!=L"1")return 163;
    net::configure(true,L"direct");
    if(get(L"/cache")!=L"1"||!get(L"/offline").empty())return 164;
    net::configure(false,L"direct");
    if(!downloads::checkTransfer(base+L"/file")) return 165;
    if(!downloads::checkTransfer(base+L"/changed")) return 166;
    if(get(L"/nostore")!=L"1"||get(L"/nostore")!=L"2")return 167;
    net::configure(false,L"127.0.0.1:"+options.substr(10));
    net::Response proxyTest;
    if(!proxyTest.open(L"http://demo.invalid/proxy",false)||proxyTest.status!=201)return 168;
    net::configure(false,L"direct");
    if(auto port=_wgetenv(L"NANOBYTE_TLS_PORT")){
        net::Response tls;
        if(tls.open(std::wstring(L"https://127.0.0.1:")+port+L"/",false)||
            !tls.error.starts_with(L"TLS"))return 169;
    }
    DestroyWindow(w);return 0;
}
if(options==L"--runtime"){
    if(!downloads::checkDownload()) return 153;
    auto window=browser().uid;
    auto firstId=tabs[0].uid;
    static int crashes=0;
    browser().observers.push_back([](BrowserEvent event){
        if(event.type==EventType::Crashed) ++crashes;
    });
    navigate(w,L"https://first.test/");
    newTab(w);
    navigate(w,L"https://second.test/");
    if(!tabs[0].worker||!tabs[1].worker||tabs[1].uid==firstId) return 141;
    auto killed=OpenProcess(PROCESS_TERMINATE|SYNCHRONIZE,FALSE,tabs[1].worker->pid());
    if(!killed||!TerminateProcess(killed,17)||WaitForSingleObject(killed,3000)!=WAIT_OBJECT_0) return 142;
    CloseHandle(killed);
    maintainEngines(w);
    if(!tabs[1].crashed||!tabs[0].worker->alive()||crashes!=1) return 143;
    reloadPage(w);
    if(tabs[1].crashed||!tabs[1].worker||!tabs[1].worker->alive()) return 144;
    for(int i=0;i<7;++i){newTab(w);navigate(w,L"https://other.test/");}
    if(!tabs[0].sleeping||tabs[0].worker) return 145;
    activate(w,0);
    if(!tabs[0].worker||tabs[0].uid!=firstId) return 146;
    for(auto& tab:tabs) tab.preview.resize(300000);
    maintainEngines(w);
    size_t bytes=0;
    for(auto& tab:tabs) bytes+=tab.preview.capacity()*sizeof(unsigned);
    if(bytes>(8u<<20)) return 147;
    std::ofstream(markFile().parent_path()/L"identity.txt")<<window<<" "<<firstId;
    DestroyWindow(w);return 0;
}
if(options==L"--restore-runtime"){
    Identity window=0,tab=0;
    std::ifstream(markFile().parent_path()/L"identity.txt")>>window>>tab;
    if(!restored||window!=browser().uid||tabs[0].uid!=tab||!tabs[0].worker) return 148;
    DestroyWindow(w);return 0;
}
if(options.starts_with(L"--soak=")){
    auto seconds=std::clamp(_wtoi(options.c_str()+7),5,86400);
    std::ofstream out("build/resources.csv");
    out<<"elapsed_ms,handles,gdi,user,private_bytes,working_set,engine_private_bytes\n";
    auto start=GetTickCount64();
    DWORD initialHandles=0,initialGdi=0,initialUser=0;
    SIZE_T initialPrivate=0;
    for(int i=0;;i++){
        newTab(w);navigate(w,L"https://soak.test/");
        for(int j=0;j<20;j++){Sleep(25);tickLoads(w,GetTickCount64());}
        auto& t=tabs[active];
        if(!t.worker||!t.worker->alive()||!t.worker->progress()) return 149;
        auto child=t.worker->committed();
        closeTab(w,active);
        maintainEngines(w);
        auto self=GetCurrentProcess();
        DWORD handles=0,gdi=GetGuiResources(self,GR_GDIOBJECTS),user=GetGuiResources(self,GR_USEROBJECTS);
        PROCESS_MEMORY_COUNTERS_EX mem{};
        if(!GetProcessHandleCount(self,&handles)||!GetProcessMemoryInfo(self,(PROCESS_MEMORY_COUNTERS*)&mem,sizeof(mem))) return 150;
        auto elapsed=GetTickCount64()-start;
        out<<elapsed<<','<<handles<<','<<gdi<<','<<user<<','<<mem.PrivateUsage<<','<<mem.WorkingSetSize<<','<<child<<std::endl;
        if(!out||mem.PrivateUsage+child>(512ull<<20)) return 151;
        if(i==5){initialHandles=handles;initialGdi=gdi;initialUser=user;initialPrivate=mem.PrivateUsage;}
        if(i>5&&(handles>initialHandles+16||gdi>initialGdi+8||user>initialUser+8||mem.PrivateUsage>initialPrivate+(16ull<<20))) return 152;
        if(elapsed>=1000ull*seconds) break;
    }
    DestroyWindow(w);return 0;
}
