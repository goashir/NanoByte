if(options.starts_with(L"--compare=")){
    // Online comparisons use an explicit list of public test documents.
    static constexpr std::pair<std::wstring_view,std::wstring_view> sites[]={
        {L"wikipedia",L"https://www.wikipedia.org/"},
        {L"wiki-pc",L"https://en.wikipedia.org/wiki/Personal_computer"},
        {L"wiki-en",L"https://en.wikipedia.org/wiki/HTML"},
        {L"wiki-fa",L"https://fa.wikipedia.org/wiki/%D8%A7%DB%8C%D8%B1%D8%A7%D9%86"},
        {L"zoomit",L"https://www.zoomit.ir/"},
        {L"digiato",L"https://digiato.com/"},
        {L"github",L"https://github.com/"},
        {L"mdn",L"https://developer.mozilla.org/en-US/docs/Web/HTML"},
        {L"stackoverflow",L"https://stackoverflow.com/"},
        {L"nobatinjast",L"https://nobatinjast.ir/"},
        {L"wordpress",L"https://fa.wordpress.org/"}
    };
    auto port=options.substr(10);
    std::wstring url;
    for(auto [name,address]:sites)if(port==name)url=address;
    const bool live=!url.empty();
    if(!live&&(port.empty()||port.size()>5||port.find_first_not_of(L"0123456789")!=port.npos))return 211;
    net::setBackend(_wgetenv(L"NANOBYTE_TEST_WINHTTP")?net::Backend::WinHttp:net::Backend::Curl);
    net::configure(false,L"direct");
    int viewportWidth=960,viewportHeight=584;
    if(auto raw=_wgetenv(L"NANOBYTE_VIEWPORT")){
        std::wstring_view preset(raw);
        if(preset==L"narrow"){viewportWidth=480;viewportHeight=720;}
        else if(preset==L"wide"){viewportWidth=1440;viewportHeight=900;}
        else if(preset!=L"standard")return 230;
    }
    SetWindowPos(w,nullptr,0,0,px(viewportWidth),px(viewportHeight+96),SWP_NOACTIVATE);
    navigate(w,live?url:L"http://127.0.0.1:"+port+L"/fixture");
    Surface image;
    auto screen=GetDC(w);
    const int top=px(96),bottom=px(viewportHeight+96);
    auto dc=image.acquire(screen,width,bottom);
    ReleaseDC(w,screen);
    if(!dc)return 212;
    unsigned stable=0;
    ULONGLONG waitStart=0;
    for(unsigned attempt=0;attempt<(live?7000u:1500u);++attempt){
        tickLoads(w,GetTickCount64());
        auto& tab=tabs[active];
        auto page=tab.response;
        if(!page||tab.crashed)return 213;
        if(page->done&&page->failed){
            std::ofstream("build/comparison-error.txt")<<web::markup::utf8(page->title);
            return 217;
        }
        if(live&&page->done&&page->httpStatus!=200){
            std::ofstream("build/comparison-error.txt")<<"HTTP "<<page->httpStatus;
            return 218;
        }
        if(page->document&&page->document->meta.complete&&!tab.load){
            if(!waitStart)waitStart=GetTickCount64();
            maintainEngines(w);
            if(tab.crashed||!tab.response)return 213;
            paintContent(w,dc,{0,top,width,bottom});
            auto pending=[](auto& resources){
                return std::any_of(resources.begin(),resources.end(),[](auto& r){return !r.consumed;});
            };
            bool loading;
            {
                std::scoped_lock lock(page->imageGuard,page->fontGuard);
                loading=pending(page->images)||pending(page->fonts);
            }
            if(loading&&GetTickCount64()-waitStart<10000){stable=0;Sleep(50);continue;}
            if(!page->eagerImagesPending&&++stable>=5){
                if(live){
                    if(page->sourceLimited||page->source.empty())return 219;
                    std::ofstream html("build/comparison.html.bin",std::ios::binary);
                    html.write(page->source.data(),page->source.size());
                    std::ofstream info("build/comparison-source.txt");
                    info<<web::markup::utf8(page->url)<<"\n"<<web::markup::utf8(page->mime);
                    if(!html||!info)return 215;
                }
                const auto& doc=*page->document;
                std::ofstream metrics("build/comparison-layout.txt");
                metrics<<"style_us "<<doc.meta.styleMicros<<" layout_us "<<doc.layoutMicros
                       <<" paint_us "<<doc.paintMicros<<" items "<<doc.items.size()
                       <<" text_units "<<doc.meta.used<<" packet_bytes "<<sizeof(web::Packet)<<" dom_nodes "<<doc.meta.domCount<<" fonts "<<doc.webFonts.size()
                       <<" css_bytes "<<web::stylesheetBudget-doc.meta.styleBytesLeft
                       <<" document_height "<<(doc.layout?int(std::lround(doc.layout->height)):0)<<"\n";
                std::ofstream words("build/comparison-text.txt",std::ios::binary);
                if(doc.layout)for(const auto& line:doc.layout->lines)for(const auto& run:line.runs){
                    if(!run.item||!run.item->visible||run.object()||run.textMarker)continue;
                    if(run.range.startPosition>line.text.size())continue;
                    words<<web::markup::utf8(std::wstring_view(line.text).substr(run.range.startPosition,run.range.length))<<" ";
                }
                if(!words)return 215;
                for(const auto& [key,asset]:doc.images)if(asset)
                    metrics<<"asset "<<asset->width<<" "<<asset->height<<" "<<std::count_if(
                        asset->pixels.begin(),asset->pixels.end(),[](auto p){return p>>24;})<<"\n";
                if(doc.layout)for(const auto& box:doc.layout->boxes){
                    auto& s=*box.style;
                    metrics<<"box "<<s.domNodeId<<" "<<box.x<<" "<<box.y<<" "<<box.width<<" "<<box.height
                           <<" "<<s.backgroundImage.length<<" "<<s.backgroundOffsetX<<" "<<s.backgroundOffsetY<<"\n";
                }
                if(!preview(dc,L"build/comparison.png",bottom))return 214;
                std::ofstream meta("build/comparison.txt");
                meta<<width<<" "<<top<<" "<<bottom<<" "<<dpi<<" "<<page->document->meta.limited<<" "<<loading<<" "<<page->document->images.size();
                return meta?0:215;
            }
        }else stable=0;
        Sleep(10);
    }
    return 216;
}
