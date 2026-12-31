if(options.starts_with(L"--compare=")){
    // Only the loopback test server may select the document.
    auto port=options.substr(10);
    if(port.empty()||port.size()>5||port.find_first_not_of(L"0123456789")!=port.npos)return 211;
    net::configure(false,L"direct");
    SetWindowPos(w,nullptr,0,0,px(960),px(680),SWP_NOACTIVATE);
    navigate(w,L"http://127.0.0.1:"+port+L"/fixture");
    Surface image;
    auto screen=GetDC(w);
    const int top=px(96),bottom=px(680);
    auto dc=image.acquire(screen,width,bottom);
    ReleaseDC(w,screen);
    if(!dc)return 212;
    unsigned stable=0;
    for(unsigned attempt=0;attempt<1500;++attempt){
        tickLoads(w,GetTickCount64());
        auto& tab=tabs[active];
        auto page=tab.response;
        if(!page||tab.crashed||(page->done&&page->failed))return 213;
        if(page->document&&page->document->meta.complete&&!tab.load){
            paintContent(w,dc,{0,top,width,bottom});
            if(!page->eagerImagesPending&&++stable>=5){
                if(!preview(dc,L"build/comparison.png",bottom))return 214;
                std::ofstream meta("build/comparison.txt");
                meta<<width<<" "<<top<<" "<<bottom<<" "<<dpi<<" "<<page->document->meta.limited;
                return meta?0:215;
            }
        }else stable=0;
        Sleep(10);
    }
    return 216;
}
