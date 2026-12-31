if(options.starts_with(L"--http3=")){
    if(net::backend()!=net::Backend::Curl)return 210;
    net::configure(false,L"direct");
    const auto base=L"https://127.0.0.1:"+options.substr(8);
    if(!_wgetenv(L"NANOBYTE_TEST_CA")){
        net::Response untrusted;
        if(untrusted.open(base+L"/untrusted",false))return 211;
        DestroyWindow(w);return 0;
    }
    auto page=net::fetch(base+L"/preview",false);
    if(!page)return 212;
    for(int i=0;i<1200&&!page->done;i++)Sleep(10);
    if(!page->done||!page->title.starts_with(L"HTTP/3 200")||page->bytes!="over quic"){
        if(page->done)fwprintf(stderr,L"%ls\n",page->title.c_str());
        return 213;
    }
    net::Response transfer;
    if(!transfer.open(base+L"/range",false,L"Range: bytes=1234-\r\nAccept-Encoding: identity\r\n",true)||
       !transfer.http3||transfer.http2||transfer.status!=206)return 214;
    char buffer[7651];
    size_t pos=1234;
    for(;;){
        DWORD n=0;
        if(!transfer.read(buffer,sizeof(buffer),n))return 215;
        if(!n)break;
        for(DWORD i=0;i<n;++i)if((unsigned char)buffer[i]!=pos++%251)return 216;
    }
    if(pos!=251*1024)return 217;
    auto port=_wgetenv(L"NANOBYTE_TCP_PORT");
    net::Response fallback;
    if(!port||!fallback.open(std::wstring(L"https://127.0.0.1:")+port+L"/tcp",false)||
       fallback.status!=204||fallback.http3||fallback.http2)return 218;
    auto proxy=_wgetenv(L"NANOBYTE_PROXY_PORT");
    if(!proxy)return 219;
    net::configure(false,std::wstring(L"127.0.0.1:")+proxy);
    net::Response denied;
    if(denied.open(base+L"/via-proxy",false))return 220;
    DestroyWindow(w);return 0;
}
if(options==L"--live-https"||options.starts_with(L"--network=")){
    if(net::backend()!=net::Backend::Curl)return 180;
    if(_wgetenv(L"NANOBYTE_TEST_WINHTTP"))net::setBackend(net::Backend::WinHttp);
}
if(options==L"--live-https"){
    bool ok=downloads::checkHttps();
    if(ok){
        net::Response probe;
        if(probe.open(L"https://raw.githubusercontent.com/goashir/NanoByte/master/README.md",false))
            std::wofstream("build/https.log",std::ios::app)<<L" HTTP/2: "<<probe.http2<<L" HTTP/3: "<<probe.http3;
    }
    DestroyWindow(w);return ok?0:170;
}
if(options.starts_with(L"--network=")){
    auto base=L"http://127.0.0.1:"+options.substr(10);
    net::configure(false,L"direct");
    {
        net::WebSocket ws;
        auto endpoint=L"ws://127.0.0.1:"+options.substr(10)+L"/socket";
        std::string data;
        bool binary=false;
        if(!ws.connect(endpoint)||!ws.send("hello")||!ws.receive(data,binary)||binary||data!="hello")return 194;
        if(!ws.send(std::string("a\0b",3),true)||!ws.receive(data,binary)||!binary||data!=std::string("a\0b",3))return 195;
        ws.close();
        if(ws.send("closed"))return 196;
    }
    auto get=[&](std::wstring path,bool priv=false){
        auto page=net::fetch(base+path,priv);
        if(!page)return std::wstring();
        for(int i=0;i<500&&!page->done;i++)Sleep(10);
        return page->done?std::wstring(page->bytes.begin(),page->bytes.end()):std::wstring();
    };
    if(_wgetenv(L"NANOBYTE_CACHE_RESTART")){
        net::configure(true,L"direct");
        if(get(L"/persist")!=L"ok"||!get(L"/private-only").empty()||
           !get(L"/modified").empty()||!get(L"/persist",true).empty())return 200;
        DestroyWindow(w);return 0;
    }
    navigate(w,base+L"/preview");
    for(int i=0;i<500&&tabs[active].load;i++){Sleep(10);tickLoads(w,GetTickCount64());}
    auto page=tabs[active].response;
    if(!page||!page->done||page->body!=L"ok"||tabs[active].load)return 160;
    navigate(w,base+L"/scroll");
    for(int i=0;i<500&&tabs[active].load;i++){Sleep(10);tickLoads(w,GetTickCount64());}
    {
        auto original=tabs[active].response;
        if(!original||tabs[active].load||original->body.empty())return 221;
        Surface image;
        RECT area;GetClientRect(w,&area);
        HDC screen=GetDC(w);
        HDC dc=image.acquire(screen,width,area.bottom);
        ReleaseDC(w,screen);
        if(!dc)return 222;
        area.top=px(96);
        paintContent(w,dc,area);
        SendMessage(w,WM_MOUSEWHEEL,MAKEWPARAM(0,-WHEEL_DELTA),0);
        auto& scroll=tabs[active].viewport;
        if(!scroll.scrollStarted||scroll.scrollTarget<=0)return 223;
        scroll.scrollStarted=GetTickCount64()-200;
        SendMessage(w,WM_TIMER,94,0);
        int offset=scroll.offset,index=active;
        if(!offset)return 223;
        newTab(w);
        if(tabs[active].viewport.offset||tabs[active].viewport.limit)return 224;
        int other=active;
        activate(w,index);
        paintContent(w,dc,area);
        if(tabs[active].viewport.offset!=offset||tabs[active].response!=original||tabs[active].load)return 225;
        closeTab(w,other);
        navigate(w,L"about:newtab");
        if(tabs[active].viewport.offset||tabs[active].viewport.limit)return 226;
    }
    {
        auto initial=net::stats(false);
        if(get(L"")!=L"1"||get(L"/")!=L"1")return 227;
        net::trimCaches();
        if(get(L"/#fragment")!=L"1")return 228;
        auto validated=net::stats(false);
        if(validated.misses!=initial.misses+1||validated.hits!=initial.hits+2)return 229;
        if(get(L"/")!=L"4"||net::stats(false).misses!=initial.misses+2)return 230;
        if(get(L"/vary")!=L"1"||get(L"/vary")!=L"2")return 231;
    }
    if(get(L"/redirect")!=L"ok") return 161;
    if(get(L"/cookie")!=L"present"||get(L"/cookie",true)!=L"none") return 162;
    if(get(L"/cache")!=L"1"||get(L"/cache")!=L"1")return 163;
    net::configure(true,L"direct");
    if(get(L"/cache")!=L"1"||!get(L"/offline").empty())return 164;
    net::configure(false,L"direct");
    if(!downloads::checkTransfer(base+L"/file")) return 165;
    if(!downloads::checkTransfer(base+L"/changed")) return 166;
    if(!downloads::checkTransfer(base+L"/drop",downloads::TransferCheck::Disconnect))return 190;
    if(!get(L"/loop").empty())return 191;
    if(get(L"/nostore")!=L"1"||get(L"/nostore")!=L"2")return 167;
    if(get(L"/renew")!=L"ok"||get(L"/renew")!=L"ok"||get(L"/renew")!=L"ok")return 171;
    if(get(L"/conflict")!=L"1"||get(L"/conflict")!=L"2")return 172;
    if(get(L"/gzip")!=L"uncompressed")return 181;
    if(net::backend()==net::Backend::Curl&&
       (get(L"/br")!=L"uncompressed"||get(L"/zstd")!=L"uncompressed"))return 193;
    if(get(L"/big").size()!=65536)return 182;
    {
        net::Response transfer;
        if(!transfer.open(base+L"/big",false,L"",true))return 183;
        // Fill the reader's buffer. Another request must still complete.
        Sleep(80);
        if(get(L"/parallel")!=L"ok")return 184;
        char buffer[7651];
        size_t total=0;
        for(;;){
            DWORD n=0;
            if(!transfer.read(buffer,sizeof(buffer),n))return 185;
            if(!n)break;
            for(DWORD i=0;i<n;++i)if((unsigned char)buffer[i]!=(total+i)%251)return 186;
            total+=n;
        }
        if(total!=251*8192)return 187;
    }
    net::trimCaches();
    for(int i=0;i<32;++i)if(get(L"/lru/"+std::to_wstring(i))!=L"1")return 173;
    if(get(L"/lru/0")!=L"1"||get(L"/lru/32")!=L"1"||get(L"/lru/0")!=L"1"||get(L"/lru/1")!=L"1")return 174;
    if(net::stats(false).entries!=33||net::stats(true).entries)return 175;
    for(int i=0;i<17;++i)if(get(L"/budget/"+std::to_wstring(i)).size()!=65536)return 176;
    auto cache=net::stats(false);
    if(cache.bytes<=1048576||cache.entries!=50||!cache.hits||!cache.misses)return 177;
    net::adapt((budget::pressure-1)*budget::MiB);
    if(net::stats(false).entries!=cache.entries)return 197;
    net::adapt(budget::pressure*budget::MiB);
    if(net::stats(false).entries)return 197;
    net::adapt(0);
    net::configure(true,L"direct");
    if(get(L"/cache")!=L"1"||!get(L"/cache",true).empty())return 198;
    net::configure(false,L"direct");
    net::clearCache(false);
    if(net::stats(false).bytes||get(L"/cookie")!=L"present")return 178;
    net::clear(false);
    if(net::stats(false).bytes||get(L"/cookie")!=L"none")return 179;
    net::configure(false,L"127.0.0.1:"+options.substr(10));
    net::Response proxyTest;
    if(!proxyTest.open(L"http://demo.invalid/proxy",false)||proxyTest.status!=201)return 168;
    net::configure(false,L"direct");
    if(auto port=_wgetenv(L"NANOBYTE_TLS_PORT")){
        net::Response tls;
        if(tls.open(std::wstring(L"https://127.0.0.1:")+port+L"/",false)||
            !tls.error.starts_with(L"TLS"))return 169;
    }
    if(get(L"/set")!=L"ok"||get(L"/cookie")!=L"present")return 188;
    if(get(L"/encoding")!=L"1"||get(L"/encoding")!=L"1")return 232;
    if(!downloads::checkTransfer(base+L"/switch",downloads::TransferCheck::Switch))return 192;
    if(get(L"/cookie")!=L"none")return 189;
    if(get(L"/encoding")!=L"2"||get(L"/encoding")!=L"2")return 233;
    // Give the same server two origins, then verify the other origin survives the purge.
    const auto sibling=L"http://localhost:"+options.substr(10)+L"/hard-reload-sibling";
    if(get(L"/hard-reload-page")!=L"1"||get(L"/hard-reload-resource")!=L"1")return 209;
    auto siblingPage=net::fetch(sibling,false);
    for(int i=0;i<500&&!siblingPage->done;++i)Sleep(10);
    if(!siblingPage->done||siblingPage->bytes!="1")return 210;
    net::clearSiteCache(base+L"/hard-reload-page",false);
    net::trimCaches();
    net::configure(true,L"direct");
    if(!get(L"/hard-reload-page").empty()||!get(L"/hard-reload-resource").empty())return 211;
    siblingPage=net::fetch(sibling,false);
    for(int i=0;i<500&&!siblingPage->done;++i)Sleep(10);
    if(!siblingPage->done||siblingPage->bytes!="1")return 212;
    net::configure(false,L"direct");
    auto fresh=net::fetch(base+L"/hard-reload-page",false,{},{},L"GET",{},true);
    for(int i=0;i<500&&!fresh->done;++i)Sleep(10);
    if(!fresh->done||fresh->bytes!="2")return 213;
    // Seed restart data only after the site-wide purge.
    if(get(L"/persist")!=L"ok"||get(L"/private-only",true)!=L"ok")return 201;
    if(get(L"/modified")!=L"ok"||get(L"/modified")!=L"ok")return 202;
    if(get(L"/promote")!=L"ok"||get(L"/promote")!=L"ok")return 203;
    net::trimCaches();
    net::configure(true,L"direct");
    if(!get(L"/promote").empty())return 204;
    net::configure(false,L"direct");
    if(get(L"/promote")!=L"ok"||get(L"/promote")!=L"ok")return 205;
    DestroyWindow(w);return 0;
}
if(options==L"--runtime"){
    {
        LruCache<int> cache(2,128);
        cache.put(L"a",1,16);cache.put(L"b",2,16);
        if(!cache.find(L"a"))return 206;
        cache.put(L"c",3,16);
        if(cache.find(L"b")||!cache.find(L"a"))return 207;
        cache.resize(24);
        if(cache.size()!=1||!cache.find(L"a"))return 208;
    }
    if(!downloads::checkDownload()) return 153;
    Events bus;
    int seen=0;
    Events::Token self=0;
    self=bus.subscribe(EventType::Ready,[&](BrowserEvent){
        ++seen;bus.unsubscribe(self);
        bus.subscribe(EventType::Ready,[&](BrowserEvent){seen+=10;});
    });
    bus.emit({EventType::Started,0});
    bus.emit({EventType::Ready,0});
    bus.emit({EventType::Ready,0});
    if(seen!=11)return 154;
    auto window=browser().uid;
    auto firstId=tabs[0].uid;
    static int crashes=0;
    browser().events.subscribe(EventType::Crashed,[](BrowserEvent){
        ++crashes;
    });
    navigate(w,L"https://first.test/");
    newTab(w);
    navigate(w,L"https://second.test/");
    if(!tabs[0].worker||!tabs[1].worker||tabs[1].uid==firstId) return 141;
    auto checkToken=[](DWORD pid){
        auto process=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pid);
        HANDLE token=nullptr;
        DWORD isolated=0,n=0;
        bool ok=process&&OpenProcessToken(process,TOKEN_QUERY,&token)&&
            GetTokenInformation(token,TokenIsAppContainer,&isolated,sizeof(isolated),&n)&&isolated;
        if(token)CloseHandle(token);
        if(process)CloseHandle(process);
        return ok;
    };
    if(!checkToken(tabs[0].worker->pid())||!checkToken(tabs[1].worker->pid()))return 155;
    auto priority=[](web::Worker& worker){
        auto h=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,worker.pid());
        auto value=GetPriorityClass(h);
        CloseHandle(h);return value;
    };
    if(priority(*tabs[0].worker)!=BELOW_NORMAL_PRIORITY_CLASS)return 158;
    if(tabs[0].worker->cpuLimit()!=2)return 180;
    tabs[0].worker->background(false);
    if(priority(*tabs[0].worker)!=NORMAL_PRIORITY_CLASS||tabs[0].worker->cpuLimit())return 159;
    tabs[0].worker->background(true);
    auto killed=OpenProcess(PROCESS_TERMINATE|SYNCHRONIZE,FALSE,tabs[1].worker->pid());
    if(!killed||!TerminateProcess(killed,17)||WaitForSingleObject(killed,3000)!=WAIT_OBJECT_0) return 142;
    CloseHandle(killed);
    maintainEngines(w);
    if(!tabs[1].crashed||!tabs[0].worker->alive()||crashes!=1) return 143;
    reloadPage(w);
    if(tabs[1].crashed||!tabs[1].worker||!tabs[1].worker->alive()) return 144;
    tabs[0].load={};
    tabs[0].pinned=true;
    scheduleEngines(w,GetTickCount64()+2701000);
    if(!tabs[0].worker||!tabs[1].worker)return 156;
    tabs[0].pinned=false;
    scheduleEngines(w,GetTickCount64()+301000);
    if(!tabs[0].worker)return 199;
    scheduleEngines(w,GetTickCount64()+2701000);
    if(!tabs[0].sleeping||tabs[0].worker||!tabs[1].worker)return 157;
    activate(w,0);activate(w,1);
    for(size_t i=0;i<=budget::workers;++i){newTab(w);navigate(w,L"https://other.test/");}
    if(!tabs[0].sleeping||tabs[0].worker) return 145;
    activate(w,0);
    if(!tabs[0].worker||tabs[0].uid!=firstId) return 146;
    for(auto& tab:tabs) tab.preview.resize(600000);
    maintainEngines(w);
    size_t bytes=0;
    for(auto& tab:tabs) bytes+=tab.preview.capacity()*sizeof(unsigned);
    if(bytes>budget::previews*budget::MiB) return 147;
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
        if(!out||mem.PrivateUsage+child>(net::windowBudgetMiB<<20)) return 151;
        if(i==5){initialHandles=handles;initialGdi=gdi;initialUser=user;initialPrivate=mem.PrivateUsage;}
        if(i>5&&(handles>initialHandles+16||gdi>initialGdi+8||user>initialUser+8||mem.PrivateUsage>initialPrivate+(16ull<<20))) return 152;
        if(elapsed>=1000ull*seconds) break;
    }
    DestroyWindow(w);return 0;
}
