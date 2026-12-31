if(options.starts_with(L"--markup=")){
    extern bool checkIncrementalLayout();
    if(!checkIncrementalLayout())return 135;
    const auto base=L"http://127.0.0.1:"+options.substr(9);
    if(_wgetenv(L"NANOBYTE_TEST_WINHTTP"))net::setBackend(net::Backend::WinHttp);
    net::configure(false,L"direct");
    SetWindowPos(w,nullptr,0,0,px(960),px(680),SWP_NOACTIVATE);
    auto wait=[&](bool final=true)->std::shared_ptr<web::Document>{
        for(int i=0;i<800;i++){
            tickLoads(w,GetTickCount64());
            auto& t=tabs[active];
            if(t.crashed||!t.response||!t.worker||!t.worker->alive())break;
            auto doc=t.response->document;
            if(doc&&bool(doc->meta.complete)==final&&(!final||!t.load))return doc;
            Sleep(10);
        }
        return {};
    };
    auto text=[](const web::Document& doc){
        std::wstring result;
        for(auto& item:doc.items)if(item.kind==web::Kind::Text)result+=doc.read(item.text);
        return result;
    };
    auto scriptCase=[&](std::wstring_view url,std::string_view code,std::wstring_view expected){
        auto worker=web::launch(777,url,true);
        std::string html="<title>fixture</title><p id='msg'>initial</p><script id='fixture'>";
        html.append(code).append("</script>");
        if(!worker||!worker->submit(html,url,L"text/html",true))return false;
        web::Document result;
        for(int i=0;i<400&&worker->alive();++i){
            if(worker->collect(result))return result.meta.complete&&text(result)==expected;
            Sleep(5);
        }
        return false;
    };
    constexpr auto fixture=L"about:nanobyte-script-test";
    constexpr auto script=R"JS(
        const el=document.getElementById("msg");
        if(window!==globalThis||document.getElementById("absent")!==null||
           el!==document.getElementById("msg"))throw Error();
        document.title="ready";
        el.className="active";
        el.textContent=document.title;
        Promise.resolve().then(()=>el.textContent+="1");
        queueMicrotask(()=>el.textContent+="2");
    )JS";
    if(!scriptCase(fixture,script,L"ready12"))return 226;
    if(!scriptCase(L"https://example.invalid/",script,L"initial"))return 227;
    if(!scriptCase(fixture,"while(true){}",L"initial"))return 228;
    if(!scriptCase(fixture,"throw Error()",L"initial"))return 229;
    {
        auto worker=web::launch(778,fixture,true);
        constexpr auto html=R"HTML(<style>.hot{color:#356789;width:184px}</style><p id=msg>before</p><script id=fixture>
            const el=document.getElementById("msg");
            clearTimeout(setTimeout(()=>el.textContent="canceled",0));
            setTimeout(()=>{throw Error("independent task")},0);
            setTimeout((suffix)=>{
                el.textContent+=suffix;
                Promise.resolve().then(()=>el.textContent+="2");
                setTimeout(()=>{
                    el.className="hot";
                    if(el.className==="hot"){
                        el.prepend("a","b");
                        el.append("3","4");
                        setTimeout(()=>{el.className="";el.prepend("!");},10);
                    }
                },15);
            },10,"1");
        </script>)HTML";
        if(!worker||!worker->submit(html,fixture,L"text/html",true))return 238;
        auto& current=tabs[active];
        auto savedWorker=std::move(current.worker);
        auto savedPage=std::move(current.response);
        current.worker=worker;
        current.response=std::make_shared<net::Page>();
        current.response->document=std::make_shared<web::Document>();
        web::DomNodeId parent=0,lastText=0;
        for(auto expected:{L"before",L"before12",L"abbefore1234",L"!abbefore1234"}){
            auto previous=current.response->document;
            for(int i=0;i<400&&worker->alive()&&current.response->document==previous;++i){
                maintainEngines(w);
                Sleep(5);
            }
            auto updated=current.response->document;
            if(updated==previous||!updated->meta.complete||text(*updated)!=expected)return 239;
            auto run=std::find_if(updated->items.begin(),updated->items.end(),[](auto& item){
                return item.kind==web::Kind::Text&&item.text.length;
            });
            if(run==updated->items.end()||!run->parentDomNodeId||!run->domNodeId)return 240;
            if(parent&&(run->parentDomNodeId!=parent||run->domNodeId==lastText||updated->domMutations.empty()))return 241;
            auto layout=std::make_shared<web::Layout>();
            layout->build(*updated,800,600,1,nullptr);
            updated->layout=layout;
            if(text(*updated)==L"abbefore1234"){
                if(!updated->domNode(lastText))return 244;
                if(run->color!=0xff356789)return 242;
                if(!std::any_of(layout->boxes.begin(),layout->boxes.end(),[&](const auto& box){
                    return box.style->domNodeId==parent&&box.width==184;
                }))return 243;
            }
            if(text(*updated)==L"!abbefore1234"&&(run->color==0xff356789||
                !updated->domNode(lastText)))return 245;
            parent=run->parentDomNodeId;
            lastText=run->domNodeId;
        }
        current.response=std::move(savedPage);
        current.worker=std::move(savedWorker);
    }
    navigate(w,base+L"/start");
    auto partial=wait(false);
    if(!partial||partial->title!=L"آزمایش & NanoByte"||text(*partial).find(L"سلام")==std::wstring::npos)return 101;
    tabs[active].worker->background(true);
    if(tabs[active].worker->cpuLimit())return 128;
    net::Response resume;
    if(!resume.open(base+L"/continue",false))return 102;
    auto doc=wait();
    if(!doc||!doc->meta.html||doc->meta.limited||doc->icon!=base+L"/mark.png")return 103;
    tabs[active].worker->background(false);
    if(tabs[active].worker->cpuLimit())return 129;
    auto body=text(*doc);
    if(body.find(L"سایت \U0001F680 © 2026")==body.npos||body.find(L"hidden_text")!=body.npos||
       body.find(L"bad_script")!=body.npos||body.find(L"سلام & درود")==body.npos)return 104;
    bool inherited=false,box=false,heading=false,linkColor=false,externalStyle=false;
    for(auto& s:doc->items){
        if(s.kind==web::Kind::Open&&s.padding[1]==17&&s.size==28)externalStyle=true;
        if(doc->read(s.text)==L"مرورگر نانوبایت")heading=s.size==28&&s.color==0xff4c309e;
        if(!doc->read(s.link).empty()&&s.kind==web::Kind::Text)linkColor=s.color==0xff147967;
        if(doc->read(s.text).ends_with(L"قلم ضخیم"))
            inherited=s.size==18&&s.color==0xff185346&&(s.flags&web::Bold)&&(s.flags&web::Rtl);
        if(s.kind==web::Kind::Open&&s.width.value==80&&s.width.unit==web::SizeUnit::Percent&&s.padding[0]==28&&s.border==2&&
           s.background==0xffffffff&&(s.flags&web::BorderBox))box=true;
        if(doc->read(s.link).starts_with(L"javascript:"))return 105;
    }
    if(!inherited)return 106;
    if(!box)return 114;
    if(!heading||!linkColor)return 115;
    if(!externalStyle)return 161;
    if(!std::any_of(doc->items.begin(),doc->items.end(),[&](const auto& item){
        return doc->read(item.backgroundImage)==base+L"/styles/Tile.png"&&
               item.background==0xffffffff&&item.backgroundRepeat==web::BackgroundRepeat::None&&
               item.backgroundPositionX==.25f&&item.backgroundPositionY==.5f&&
               item.backgroundAttachment==web::BackgroundAttachment::Fixed&&
               item.backgroundSize==web::BackgroundSize::Cover&&
               item.backgroundOrigin==web::BackgroundBox::Padding&&item.backgroundClip==web::BackgroundBox::Content;
    }))return 210;
    for(int i=0;i<200&&tabs[active].response->waitingIcon;i++){Sleep(10);maintainEngines(w);}
    auto& pixels=tabs[active].response->icon;
    if(pixels.size()!=web::iconSide*web::iconSide||pixels[0]!=0xff43b590)return 107;
    HDC screen=GetDC(w);
    Surface image;
    HDC dc=image.acquire(screen,width,px(680));
    ReleaseDC(w,screen);
    if(!dc)return 108;
    paintHeader(w,dc);
    paintContent(w,dc,{0,px(96),width,px(680)});
    if(!preview(dc,L"build/markup.png",px(680)))return 109;
    POINT link{};
    for(int y=px(96);y<px(680)&&!link.y;y+=4)for(int x=20;x<width;x+=6)
        if(documentLink(x,y)==base+L"/docs/article?q=1&lang=fa"){link={x,y};break;}
    if(!link.y)return 110;
    SendMessage(w,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(link.x,link.y));
    SendMessage(w,WM_LBUTTONUP,0,MAKELPARAM(link.x,link.y));
    auto next=wait();
    if(!next||next->title!=L"خبر"||text(*next)!=L"متنسلام")return 111;
    navigate(w,base+L"/bom");
    auto bom=wait();
    if(!bom||text(*bom)!=L"فارسی\ufffd")return 112;
    net::trimCaches();
    net::configure(true,L"direct");
    navigate(w,base+L"/start");
    auto cached=wait();
    if(!cached||cached->title!=doc->title||text(*cached)!=body||!net::stats(false).hits)return 113;
    if(!std::any_of(cached->items.begin(),cached->items.end(),[](auto& item){
        return item.link.length&&item.color==0xff147967;
    }))return 127;
    net::configure(false,L"direct");
    navigate(w,base+L"/large");
    auto large=wait();
    if(!large||!large->meta.limited||large->title!=L"Long"||large->items.size()>web::itemLimit)return 116;
    paintContent(w,dc,{0,px(96),width,px(680)});
    auto layout=large->layout;
    if(!layout||tabs[active].viewport.limit<px(680))return 117;
    SendMessage(w,WM_MOUSEWHEEL,MAKEWPARAM(0,-WHEEL_DELTA),0);
    tabs[active].viewport.scrollStarted=GetTickCount64()-200;
    SendMessage(w,WM_TIMER,94,0);
    paintContent(w,dc,{0,px(600),width,px(680)});
    if(tabs[active].viewport.offset<=0||layout!=large->layout)return 118;
    auto index=active,offset=tabs[active].viewport.offset,zoom=tabs[active].zoom;
    newTab(w);
    auto other=active;
    activate(w,index);
    SendMessage(edit,EM_SETSEL,1,5);
    switchTab(w,other);
    if(GetFocus()!=w||!inputText().empty())return 174;
    switchTab(w,index);
    if(GetFocus()!=w||inputText()!=tabs[active].address)return 175;
    paintContent(w,dc,{0,px(96),width,px(680)});
    if(tabs[active].viewport.offset!=offset||tabs[active].load||large->layout!=layout)return 125;
    closeTab(w,other);
    SendMessage(w,WM_MOUSEWHEEL,MAKEWPARAM(MK_CONTROL,WHEEL_DELTA),0);
    if(tabs[active].zoom!=zoom+10||tabs[active].viewport.offset!=offset)return 126;
    paintContent(w,dc,{0,px(96),width,px(680)});
    if(layout==large->layout)return 119;
    navigate(w,base+L"/css");
    auto css=wait();
    if(!css)return 120;
    if(!std::any_of(css->items.begin(),css->items.end(),[&](const auto& item){
        return item.backgroundKind==web::BackgroundKind::LinearGradient&&
               css->read(item.backgroundImage)==base+L"/mark.png";
    }))return 221;
    bool shorthand=false,recovery=false;
    for(auto& item:css->items)if(item.kind==web::Kind::Text){
        if(css->read(item.text)==L"rules")
            shorthand=item.width.value==123&&item.width.unit==web::SizeUnit::Pixels&&item.color==0xff145879&&item.background==0xff008000&&
                      item.margin[0]==5&&item.size==19&&item.fontStyle==web::FontStyle::Italic&&item.fontWeight==700&&
                      css->read(item.font)==L"Tahoma";
        if(css->read(item.text)==L"second")recovery=item.color==0xff0000ff&&item.padding[0]==8;
    }
    if(!shorthand)return 121;
    if(!recovery)return 122;
    navigate(w,base+L"/unicode");
    auto unicode=wait();
    if(!unicode||text(*unicode)!=L"متن"||
       !std::any_of(unicode->items.begin(),unicode->items.end(),[](auto& item){
           return item.kind==web::Kind::Text&&item.color==0xff287636;
       }))return 123;
    navigate(w,base+L"/bad-utf8");
    auto invalid=wait();
    if(!invalid||text(*invalid)!=L"A\ufffd\ufffdB\ufffd\ufffd\ufffdC\ufffd")return 124;
    navigate(w,base+L"/sizing");
    auto sizing=wait();
    extern bool checkViewportSizing(const web::Document&);
    if(!sizing||!checkViewportSizing(*sizing))return 136;
    navigate(w,base+L"/disclosure");
    auto disclosure=wait();
    if(!disclosure)return 162;
    for(int i=0;i<200&&disclosure->images.empty();++i){Sleep(10);maintainEngines(w);}
    if(!disclosure->images.contains(base+L"/photo.png"))return 163;
    paintContent(w,dc,{0,px(96),width,px(680)});
    bool painted=false;
    for(int y=px(96);y<px(240)&&!painted;y+=3)for(int x=0;x<px(100);x+=3)
        if(GetPixel(dc,x,y)==RGB(0x43,0xb5,0x90)){painted=true;break;}
    if(!painted||!focusDocumentBoundary(w,false))return 164;
    auto summary=disclosure->focusedControl;
    if(summary>=disclosure->items.size()||!disclosure->items[summary].summaryElement||
       !handleDocumentKey(w,VK_TAB,false)||disclosure->focusedControl!=summary)return 165;
    int toggles=0;
    auto details=disclosure->items[summary].parentDomNodeId;
    auto listener=disclosure->events().add(details,web::DomEventType::Toggle,[&](auto&){++toggles;});
    if(!handleDocumentKey(w,VK_RETURN,false)||toggles)return 166;
    paintContent(w,dc,{0,px(96),width,px(680)});
    if(!handleDocumentKey(w,VK_TAB,false)||!disclosure->focusedLink)return 167;
    POINT toggle{};
    for(int y=px(96);y<px(200)&&!toggle.y;y+=3)
        if(formControlAt(px(18),y)==int(summary))toggle={px(18),y};
    if(!toggle.y)return 168;
    SendMessage(w,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(toggle.x,toggle.y));
    SendMessage(w,WM_LBUTTONUP,0,MAKELPARAM(toggle.x,toggle.y));
    paintContent(w,dc,{0,px(96),width,px(680)});
    if(!handleDocumentKey(w,VK_TAB,false)||disclosure->focusedControl!=summary)return 169;
    MSG task{};
    if(toggles||!PeekMessageW(&task,w,WM_APP+48,WM_APP+48,PM_REMOVE))return 224;
    DispatchMessageW(&task);
    disclosure->events().remove(listener);
    if(toggles!=1||PeekMessageW(&task,w,WM_APP+48,WM_APP+48,PM_REMOVE))return 225;
    navigate(w,base+L"/image-submit");
    {
        auto page=wait();
        if(!page)return 258;
        paintContent(w,dc,{0,px(96),width,px(680)});
        int image=formControlAt(px(12),px(96+16));
        int unnamed=formControlAt(px(12),px(96+66));
        if(image<0||unnamed<0||image==unnamed)return 259;
        std::wstring url,method;
        std::string body;
        if(!buildFormRequest(*page,unnamed,url,method,body)||body!="x=0&y=0")return 260;
        // This tab is still zoomed from the earlier shortcut test.
        auto scale=page->layout->scale;
        auto point=MAKELPARAM(int(std::lround(12.5f*scale)),px(96)+int(std::lround(16.5f*scale)));
        SendMessage(w,WM_LBUTTONDOWN,MK_LBUTTON,point);
        SendMessage(w,WM_LBUTTONUP,0,point);
        auto posted=wait();
        if(!posted||text(*posted)!=L"POST: map.x=12&map.y=16")return 261;
    }
    navigate(w,base+L"/inert");
    {
        auto page=wait();
        if(!page)return 252;
        paintContent(w,dc,{0,px(96),width,px(680)});
        if(!focusDocumentBoundary(w,false)||page->focusedControl>=page->items.size()||
           page->items[page->focusedControl].control!=web::Control::Button)return 253;
        extern bool buildFormRequest(const web::Document&,int,std::wstring&,std::wstring&,std::string&);
        std::wstring url,method;
        std::string body;
        if(!buildFormRequest(*page,int(page->focusedControl),url,method,body)||body!="kept=yes")return 254;
        extern bool findDocumentText(HWND,std::wstring,bool,bool);
        paintContent(w,dc,{0,px(96),width,px(680)});
        if(findDocumentText(w,L"InertText",false,true))return 255;
        if(!findDocumentText(w,L"ActiveTarget",false,true))return 257;
        bool seen=false;
        for(auto& item:page->items)if(item.kind==web::Kind::Text&&page->read(item.text)==L"InertText")
            seen=item.visible&&!item.pointerTarget()&&!item.textSelectable;
        if(!seen)return 256;
    }
    navigate(w,base+L"/embed-http");
    {
        auto embedded=wait();
        if(!embedded||text(*embedded)!=L"EmbedChildInline")return 268;
    }
    navigate(w,base+L"/object-http");
    {
        auto object=wait();
        if(!object||text(*object)!=L"ObjectChildDeniedUnsupported")return 267;
    }
    navigate(w,base+L"/frame-http");
    {
        auto framed=wait();
        if(!framed||text(*framed)!=L"NetworkChild")return 262;
    }
    for(auto path:{L"/frame-parent-policy",L"/frame-meta-policy",L"/frame-cross"}){
        navigate(w,base+path);
        auto restricted=wait();
        if(!restricted||text(*restricted)!=L"SecureParent")return 263;
    }
    navigate(w,base+L"/frame");
    {
        auto framed=wait();
        if(!framed||framed->title!=L"Outer"||framed->meta.limited||framed->meta.pendingStyles)return 247;
        bool child=false,outer=false;
        for(const auto& item:framed->items){
            if(item.image.length||item.backgroundImage.length||item.control!=web::Control::None||
               item.formId||item.formAction.length||item.elementId.length)return 248;
            if(item.link.length&&framed->read(item.link)!=base+L"/sizing")return 249;
            if(item.kind!=web::Kind::Text)continue;
            auto run=framed->read(item.text);
            if(run==L"ChildLink")child=!item.domNodeId&&!item.link.length&&!item.pointerTarget();
            if(run==L"OuterLink")outer=item.domNodeId&&item.link.length;
            if(run==L"ScriptText")return 250;
        }
        auto visibleText=text(*framed);
        if(!child||!outer||visibleText.find(L"A+B")==visibleText.npos||
           visibleText.find(L"Encoded")==visibleText.npos||visibleText.find(L"Ignored")!=visibleText.npos||
           visibleText.find(L"ShouldNotRender")!=visibleText.npos||visibleText.find(L"WrongMime")!=visibleText.npos)return 251;
    }
    navigate(w,base+L"/colors");
    {
        auto page=wait();
        if(!page)return 240;
        paintContent(w,dc,{0,px(96),width,px(680)});
        if(!focusDocumentBoundary(w,false)||page->focusedControl>=page->items.size())return 241;
        const auto& field=page->items[page->focusedControl];
        if(field.control!=web::Control::Color||page->read(field.value)!=L"#ab35fe")return 242;
        bool paintedColor=false;
        for(const auto& box:page->layout->boxes)if(box.style==&field){
            auto x=px(int(box.x+box.width/2)),y=px(96+int(box.y+box.height/2));
            paintedColor=GetPixel(dc,x,y)==RGB(0xab,0x35,0xfe)&&formControlAt(x,y)==int(page->focusedControl);
        }
        if(!paintedColor)return 245;
        int submit=-1,reset=-1;
        for(int i=0;i<int(page->items.size());++i){
            const auto& button=page->items[i];
            if(button.kind!=web::Kind::Open||button.control!=web::Control::Button)continue;
            if(button.flags&web::Submit)submit=i;
            if(button.flags&web::Reset)reset=i;
        }
        extern bool buildFormRequest(const web::Document&,int,std::wstring&,std::wstring&,std::string&);
        extern bool resetForm(HWND,int);
        std::wstring url,method;
        std::string body;
        page->formValues[field.domNodeId]=L"#224466";
        if(!buildFormRequest(*page,submit,url,method,body)||body!="c=%23224466&bad=%23000000")return 243;
        if(!resetForm(w,reset)||!buildFormRequest(*page,submit,url,method,body)||
           body!="c=%23ab35fe&bad=%23000000")return 244;
    }
    navigate(w,base+L"/interactive");
    {
        auto page=wait();
        if(!page)return 234;
        extern bool activateFormControl(int);
        std::vector<int> groups,summaries,buttons;
        int panel=-1;
        for(int i=0;i<int(page->items.size());++i){
            auto& field=page->items[i];
            if(field.kind!=web::Kind::Open)continue;
            if(field.detailsElement)groups.push_back(i);
            if(field.summaryElement)summaries.push_back(i);
            if(field.dialogElement)panel=i;
            if(field.control==web::Control::Button)buttons.push_back(i);
        }
        if(groups.size()!=3||summaries.size()!=3||buttons.size()!=3||panel<0||
           summaries[0]!=groups[0]+1)return 235;
        auto open=[&](int i){return page->items[groups[i]].detailsOpen;};
        if(!open(0)||open(1)||!open(2)||!activateFormControl(summaries[1])||
           open(0)||!open(1)||!open(2))return 236;
        if(page->items[buttons[0]].formDialog||!page->items[buttons[0]].formPost||
           !page->items[buttons[1]].formDialog||!page->items[buttons[2]].formDialog)return 237;
        auto cancel=page->events().add(page->items[buttons[2]].domNodeId,web::DomEventType::Click,
                                       [](auto& event){event.preventDefault();});
        if(!activateFormControl(buttons[2])||page->items[panel].dialogClosed)return 246;
        page->events().remove(cancel);
        if(!activateFormControl(buttons[2])||!page->items[panel].dialogClosed)return 238;
        paintContent(w,dc,{0,px(96),width,px(680)});
        if(!page->layout||std::any_of(page->layout->boxes.begin(),page->layout->boxes.end(),
            [&](const auto& box){return box.style->dialogElement||box.style==&page->items[buttons[1]];}))return 239;
    }
    navigate(w,base+L"/compat");
    auto compat=wait();
    if(!compat||text(*compat)!=L"fallback")return 180;
    const auto sprite=base+L"/sprite.svg";
    for(unsigned n=0;n<200&&!compat->images.contains(sprite);++n){Sleep(10);maintainEngines(w);}
    if(!compat->images.contains(sprite))return 222;
    const auto& bitmap=compat->images.at(sprite);
    if(!bitmap||bitmap->width!=70||bitmap->height!=420||bitmap->pixels[310*70+12]!=0xffff0000)return 223;
    for(unsigned n=0;n<200&&compat->images.size()<2;++n){Sleep(10);maintainEngines(w);}
    if(!std::any_of(compat->images.begin(),compat->images.end(),[](auto& entry){
        const auto& image=entry.second;
        return image&&image->width==32&&image->height==24&&image->pixels[20*32+27]==0xff00cc55;
    }))return 247;
    auto probe=std::find_if(compat->items.begin(),compat->items.end(),[](const auto& item){
        return item.kind==web::Kind::Open&&item.background==0xff123456&&item.width.value==240;
    });
    if(probe==compat->items.end())return 181;
    if(probe->color!=0xff654321)return 231;
    if(probe->border!=3||probe->margin[0].value!=19)return 232;
    if(probe->size!=15||probe->padding[0].value!=12||probe->margin[3].value!=-5)return 220;
    web::Layout compatLayout;
    compatLayout.build(*compat,800,600,1,nullptr);
    if(!std::any_of(compatLayout.boxes.begin(),compatLayout.boxes.end(),[&](const auto& box){
        return box.style==&*probe&&box.width==240+2*(12+3);
    }))return 182;
    navigate(w,base+L"/body-styles");
    auto late=wait();
    if(!late||!std::any_of(late->items.begin(),late->items.end(),[](auto& item){
        return item.kind==web::Kind::Open&&item.width.value==213&&item.color==0xff987654;
    }))return 246;
    navigate(w,base+L"/table");
    auto table=wait();
    extern bool checkTableLayout(const web::Document&);
    if(!table||!checkTableLayout(*table))return 146;
    if(!std::any_of(table->items.begin(),table->items.end(),[&](const auto& item){
        return item.kind==web::Kind::Text&&table->read(item.link)==base+L"/sizing";
    }))return 149;
    paintContent(w,dc,{0,px(96),width,px(680)});
    if(!preview(dc,L"build/native-table.png",px(680)))return 147;
    bool cellLink=false;
    for(int y=px(96);y<px(680)&&!cellLink;y+=4)
        for(int x=20;x<width;x+=6)
            if(documentLink(x,y)==base+L"/sizing"){cellLink=true;break;}
    if(!cellLink)return 148;
    navigate(w,base+L"/base-links");
    {
        auto links=wait();
        if(!links)return 232;
        unsigned checked=0;
        for(auto& item:links->items){
            if(item.kind==web::Kind::Text){
                auto text=links->read(item.text);
                if(text==L"Empty"&&links->read(item.link)==base+L"/section/"&&(item.flags&web::LinkNewContext))checked|=1;
                if(text==L"Self"&&links->read(item.link)==base+L"/section/page"&&!(item.flags&web::LinkNewContext))checked|=2;
                if(text==L"Missing"&&!item.link.length)checked|=4;
            }
            if(item.kind==web::Kind::Open&&item.control==web::Control::Button&&
               links->read(item.formAction)==base+L"/section/send")checked|=(item.flags&web::FormNewContext)?8:16;
        }
        if(checked!=31)return 233;
    }
    navigate(w,base+L"/temporal");
    auto temporalForm=wait();
    extern bool checkTemporalForm(web::Document&);
    if(!temporalForm||!checkTemporalForm(*temporalForm))return 231;
    navigate(w,base+L"/form-direction");
    {
        auto page=wait();
        if(!page)return 284;
        int submit=-1;
        web::DomNodeId field=0;
        for(size_t i=0;i<page->items.size();++i){
            const auto& item=page->items[i];
            if(item.kind!=web::Kind::Open)continue;
            if(page->read(item.name)==L"a")field=item.domNodeId;
            if(item.control==web::Control::Button){submit=int(i);break;}
        }
        extern bool buildFormRequest(const web::Document&,int,std::wstring&,std::wstring&,std::string&);
        std::wstring url,method;
        std::string body;
        if(!field||submit<0||!buildFormRequest(*page,submit,url,method,body)||
           method!=L"POST"||url!=base+L"/submit"||
           body!="a=123+%D8%B3&a.dir=rtl&b=&b.dir=rtl&c=123+Hello&c.dir=ltr&t=42&t.dir=ltr&n=2&go=first")return 285;
        page->formValues[field]=L"Hello";
        if(!buildFormRequest(*page,submit,url,method,body)||!body.starts_with("a=Hello&a.dir=ltr&"))return 286;
    }
    navigate(w,base+L"/textarea-values");
    {
        auto page=wait();
        if(!page)return 281;
        int submit=-1;
        for(size_t i=0;i<page->items.size();++i){
            const auto& item=page->items[i];
            if(item.kind!=web::Kind::Open)continue;
            if(item.flags&web::Submit)submit=int(i);
            if(page->read(item.name)==L"off"&&item.whiteSpace!=web::WhiteSpaceMode::Pre)return 282;
        }
        extern bool buildFormRequest(const web::Document&,int,std::wstring&,std::wstring&,std::string&);
        std::wstring url,method;
        std::string body;
        if(submit<0||!buildFormRequest(*page,submit,url,method,body)||
           body!="raw=++a++b%0D%0Ac%0D%0Ad++&off=x++y%26z&short=a%0D%0Ab")return 283;
    }
    navigate(w,base+L"/select-required");
    {
        auto page=wait();
        extern bool checkRequiredSelects(HWND,web::Document&);
        if(!page||!checkRequiredSelects(w,*page))return 280;
    }
    navigate(w,base+L"/radio-groups");
    {
        auto page=wait();
        extern bool checkRadioForm(HWND,web::Document&);
        if(!page||!checkRadioForm(w,*page))return 279;
    }
    navigate(w,base+L"/range-values");
    {
        auto page=wait();
        if(!page)return 276;
        std::vector<double> values;
        for(const auto& item:page->items){
            if(item.kind!=web::Kind::Open||item.control!=web::Control::Range)continue;
            values.push_back(web::rangeState(*page,item).value);
            if(values.size()==3){
                web::setRangeValue(*page,item,5);
                if(web::rangeState(*page,item).value!=7)return 277;
            }
        }
        if(values!=std::vector<double>{6,10,3,.2,1,2,.125,.3})return 278;
    }
    navigate(w,base+L"/input-values");
    {
        auto page=wait();
        if(!page)return 274;
        std::vector<std::wstring_view> values;
        for(const auto& item:page->items)
            if((item.kind==web::Kind::Open&&item.control==web::Control::Text)||item.control==web::Control::Hidden)
                values.push_back(page->read(item.value));
        if(values!=std::vector<std::wstring_view>{L" ab ",L"x@y,a@b,",L"https://a.b/x",L"",L"",L"-.5e+2",L" a\nb "})
            return 275;
    }
    navigate(w,base+L"/field-hints");
    {
        auto page=wait();
        if(!page||text(*page)!=L"HintEntered")return 271;
        unsigned hints=0;
        for(const auto& item:page->items){
            if(item.kind!=web::Kind::Open||!item.placeholder.length)continue;
            const auto ink=item.control==web::Control::TextArea?0xff123456u:0xffff0000u;
            if(item.color!=0xff123456u||item.placeholderInk!=ink)return 272;
            ++hints;
        }
        if(hints!=3)return 273;
    }
    navigate(w,base+L"/select-width");
    {
        auto page=wait();
        if(!page||!page->layout)return 269;
        std::vector<float> widths;
        for(const auto& box:page->layout->boxes)
            if(box.style->control==web::Control::Select)widths.push_back(box.width);
        if(widths.size()!=4||widths[0]>=72||widths[1]<=100||widths[2]!=90||
           std::abs(widths[3]-widths[1])>.1f)return 270;
    }
    navigate(w,base+L"/forms");
    auto forms=wait();
    extern bool checkFormControls(const web::Document&);
    extern bool checkFormControlInteraction(HWND,web::Document&);
    extern bool checkFormSelectInteraction(HWND,web::Document&);
    extern bool checkFormTextEditing(HWND,web::Document&);
    extern bool checkFormTextareaEditing(HWND,web::Document&);
    extern bool checkEmptyFormTextareaEditing(HWND,web::Document&);
    extern bool checkFormTextareaRendered(const web::Document&);
    extern bool checkFormSubmissionRequest(HWND,web::Document&);
    paintContent(w,dc,{0,px(96),width,px(680)});
    if(!forms||!checkFormControls(*forms))return 150;
    if(!checkFormControlInteraction(w,*forms))return 152;
    if(!checkFormSelectInteraction(w,*forms))return 157;
    paintContent(w,dc,{0,px(96),width,px(680)});
    if(!checkFormTextEditing(w,*forms))return 153;
    paintContent(w,dc,{0,px(96),width,px(680)});
    if(!checkFormTextareaEditing(w,*forms))return 154;
    paintContent(w,dc,{0,px(96),width,px(680)});
    if(!checkEmptyFormTextareaEditing(w,*forms))return 155;
    paintContent(w,dc,{0,px(96),width,px(680)});
    if(!checkFormTextareaRendered(*forms))return 156;
    if(!checkFormSubmissionRequest(w,*forms))return 158;
    if(!preview(dc,L"build/native-forms.png",px(680)))return 151;
    int submitIndex=-1;
    for(unsigned i=0;i<forms->items.size();++i)
        if(forms->items[i].kind==web::Kind::Open&&forms->items[i].control==web::Control::Button&&
           (forms->items[i].flags&web::Submit)){submitIndex=int(i);break;}
    extern bool submitForm(HWND,int);
    if(submitIndex<0||!submitForm(w,submitIndex))return 159;
    auto submitted=wait();
    auto responseText=submitted?text(*submitted):std::wstring{};
    if(!submitted||responseText.find(L"POST: q=nanobyte") == std::wstring::npos||
       responseText.find(L"note=typed+first%0D%0Atyped+second")==std::wstring::npos||
       responseText.find(L"token=abc")==std::wstring::npos)return 160;
    navigate(w,base+L"/upload-form");
    auto upload=wait();
    if(!upload)return 233;
    int send=-1;
    web::DomNodeId fileNode=0;
    for(size_t n=0;n<upload->items.size();++n){
        const auto& item=upload->items[n];
        if(item.kind!=web::Kind::Open)continue;
        if(item.fileInput){
            if(item.formEncoding!=web::FormEncoding::Plain||upload->read(item.value)!=L"Choose file...")return 234;
            fileNode=item.domNodeId;
        }
        if(item.flags&web::Submit)send=int(n);
    }
    if(!fileNode||send<0||upload->items[send].formEncoding!=web::FormEncoding::Multipart)return 235;
    upload->formFiles[fileNode]={L"fixture.bin",std::string("ab\0cd\xff",6)};
    if(!submitForm(w,send))return 236;
    auto uploaded=wait();
    if(!uploaded||text(*uploaded).find(L"upload-ok")==std::wstring::npos)return 237;
    navigate(w,base+L"/typography");
    auto typography=wait();
    if(!typography)return 248;
    auto ownerOf=[&](std::wstring_view label)->const web::Item*{
        for(auto& run:typography->items)if(run.kind==web::Kind::Text&&typography->read(run.text)==label)
            for(auto& box:typography->items)if(box.kind==web::Kind::Open&&box.domNodeId==run.parentDomNodeId)return &box;
        return nullptr;
    };
    auto titleBox=ownerOf(L"Title"),sectionBox=ownerOf(L"Section"),paraBox=ownerOf(L"Body");
    auto quoteBox=ownerOf(L"Quote"),definitionBox=ownerOf(L"Value");
    if(!titleBox||titleBox->size!=40||std::abs(titleBox->margin[0].value-26.8f)>.01f||
       !sectionBox||sectionBox->size!=30||sectionBox->margin[2].value!=5)return 249;
    if(!paraBox||paraBox->margin[0].value!=18||!quoteBox||quoteBox->margin[3].value!=40||
       !definitionBox||definitionBox->margin[1].value!=40)return 250;
    navigate(w,base+L"/lists");
    auto listed=wait();
    if(!listed)return 143;
    std::vector<std::wstring> markers;
    for(const auto& item:listed->items)
        if(item.kind==web::Kind::Open&&!listed->read(item.marker).empty())
            markers.emplace_back(listed->read(item.marker));
    if(markers!=std::vector<std::wstring>{L"4.",L"\u25aa",L"9.",L"10.",L"B.",L"A.",L"2.",L"1."})return 144;
    paintContent(w,dc,{0,px(96),width,px(680)});
    if(!preview(dc,L"build/native-lists.png",px(680)))return 145;
    navigate(w,base+L"/logical");
    auto logical=wait();
    auto checkLogical=[&](std::wstring_view label,bool rtl,int right,int left){
        return logical&&std::any_of(logical->items.begin(),logical->items.end(),[&](const auto& item){
            return item.kind==web::Kind::Text&&logical->read(item.text)==label&&bool(item.flags&web::Rtl)==rtl&&
                   (item.flags&web::AlignEnd)&&item.margin[1]==right&&item.margin[3]==left&&
                   item.padding[rtl?1:3]==19&&item.padding[0]==3&&item.padding[2]==7&&
                   item.width.unit==web::SizeUnit::Percent&&item.width.value==60&&
                   item.maxWidth.value==300&&item.height.value==40;
        });
    };
    if(!checkLogical(L"نمونه",true,32,26)||!checkLogical(L"Sample",false,26,9))return 142;
    extern bool checkBoxAndInlineLayout(const web::Document&);
    if(!checkBoxAndInlineLayout(*logical))return 176;
    navigate(w,base+L"/flex");
    auto flex=wait();
    extern bool checkFlexLayout(const web::Document&);
    if(!flex||!checkFlexLayout(*flex))return 177;
    paintContent(w,dc,{0,px(96),width,px(680)});
    if(!preview(dc,L"build/native-flex.png",px(680)))return 178;
    navigate(w,base+L"/position");
    auto positioned=wait();
    extern bool checkPositionLayout(const web::Document&);
    if(!positioned||!checkPositionLayout(*positioned))return 179;
    paintContent(w,dc,{0,px(96),width,px(680)});
    if(!preview(dc,L"build/native-position.png",px(680)))return 180;
    auto positionLayout=positioned->layout;
    auto findPositionBox=[&](std::wstring_view id)->const web::Box*{
        for(const auto& box:positionLayout->boxes)if(positioned->read(box.style->elementId)==id)return &box;
        return nullptr;
    };
    auto cover=findPositionBox(L"cover");
    auto area=findPositionBox(L"sticky-area");
    auto sticky=findPositionBox(L"sticky");
    auto fixed=findPositionBox(L"fixed");
    if(!cover||!area||!sticky||!fixed)return 181;
    const int coverX=int(std::lround((cover->x+cover->width-4)*positionLayout->scale));
    const int coverY=px(96)+int(std::lround((cover->y+cover->height-4)*positionLayout->scale));
    if(documentLink(coverX,coverY)!=base+L"/front")return 182;
    auto& positionView=tabs[active].viewport;
    const int scroll=int(std::lround((area->y+60)*positionLayout->scale));
    const float fixedY=fixed->y;
    positionView.offset=scroll;
    paintContent(w,dc,{0,px(96),width,px(680)});
    if(positioned->layout!=positionLayout||positionView.offset!=scroll||
       std::abs(fixed->y-fixedY-scroll/positionLayout->scale)>.05f||
       std::abs(sticky->y-12-scroll/positionLayout->scale)>.05f)return 183;
    if(!preview(dc,L"build/native-position-scrolled.png",px(680)))return 184;
    navigate(w,base+L"/responsive");
    auto responsive=wait();
    extern bool checkResponsiveLayout(const web::Document&,bool);
    if(!responsive||!checkResponsiveLayout(*responsive,false))return 185;
    auto* responsiveWorker=tabs[active].worker.get();
    const auto responsivePage=tabs[active].response;
    SetWindowPos(w,nullptr,0,0,px(540),px(800),SWP_NOACTIVATE);
    paintContent(w,dc,{0,px(96),width,px(620)});
    auto responsiveSnapshot=[&](const std::shared_ptr<web::Document>& previous,bool narrow){
        for(int i=0;i<400;++i){
            maintainEngines(w);
            auto page=tabs[active].response->document;
            if(page&&page!=previous&&checkResponsiveLayout(*page,narrow))return true;
            Sleep(10);
        }
        return false;
    };
    if(!responsiveWorker||!responsiveSnapshot(responsive,true)||tabs[active].worker.get()!=responsiveWorker||
       tabs[active].response!=responsivePage)return 186;
    paintContent(w,dc,{0,px(96),width,px(620)});
    if(!preview(dc,L"build/native-responsive-grid.png",px(620)))return 187;
    auto narrowPage=tabs[active].response->document;
    SetWindowPos(w,nullptr,0,0,px(960),px(680),SWP_NOACTIVATE);
    paintContent(w,dc,{0,px(96),width,px(620)});
    if(!responsiveSnapshot(narrowPage,false)||tabs[active].worker.get()!=responsiveWorker||
       tabs[active].response!=responsivePage)return 188;
    navigate(w,base+L"/web-fonts");
    auto fonts=wait();
    if(!fonts||fonts->fontFaces.size()!=2)return 189;
    for(int i=0;i<400&&fonts->webFonts.size()<2;++i){
        maintainEngines(w);
        fonts=tabs[active].response->document;
        Sleep(10);
    }
    if(fonts->webFonts.size()!=2||fonts->fontRevision<1)return 190;
    for(const auto& [key,font]:fonts->webFonts)if(!font)return 191;
    paintContent(w,dc,{0,px(96),width,px(680)});
    if(!fonts->layout)return 192;
    unsigned shapedFonts=0;
    for(const auto& line:fonts->layout->lines)if(line.text==L"A"){
        wchar_t family[64]{};
        if(SUCCEEDED(line.layout->GetFontFamilyName(0,family,64,nullptr))&&std::wstring_view(family)==L"NanoByte Fixture")
            ++shapedFonts;
    }
    if(shapedFonts!=2)return 193;
    navigate(w,base+L"/layout-core");
    auto core=wait();
    extern bool checkLayoutCore(const web::Document&);
    if(!core||!checkLayoutCore(*core))return 194;
    navigate(w,base+L"/expanded");
    auto expanded=wait();
    if(!expanded||expanded->meta.limited||text(*expanded)!=L"After the old HTML limit")return 130;
    auto counts=net::cacheSnapshot(tabs[active].cache);
    if(!counts.hits||!counts.misses)return 131;
    auto originalId=tabs[active].uid;
    newTab(w);
    auto empty=net::cacheSnapshot(tabs[active].cache);
    if(empty.hits||empty.misses)return 132;
    auto original=std::find_if(tabs.begin(),tabs.end(),[&](auto& tab){return tab.uid==originalId;});
    closeTab(w,int(original-tabs.begin()));
    if(GetFocus()!=edit)return 170;
    newTab(w,true);
    auto reopened=wait();
    if(!reopened||text(*reopened)!=L"After the old HTML limit")return 133;
    auto restored=net::cacheSnapshot(tabs[active].cache);
    if(restored.hits!=counts.hits+1||restored.misses!=counts.misses)return 134;
    auto loadedId=tabs[active].uid;
    newTab(w);
    if(GetFocus()!=edit)return 171;
    closeTab(w,active);
    if(tabs[active].uid!=loadedId||GetFocus()!=w||inputText()!=tabs[active].address)return 172;
    auto waitError=[&]{
        for(int i=0;i<800;++i){
            tickLoads(w,GetTickCount64());
            if(!tabs[active].load)return isErrorPage();
            Sleep(10);
        }
        return false;
    };
    net::configure(true,L"direct");
    navigate(w,base+L"/missing");
    if(!waitError()||!tabs[active].response->failed||tabs[active].response->title!=L"Offline")return 137;
    paintContent(w,dc,{0,px(96),width,px(680)});
    if(std::none_of(links.begin(),links.end(),[](auto& link){return link.id==onlineFromErrorPage;}))return 138;
    if(!preview(dc,L"build/native-error.png",px(680)))return 140;
    SetWindowPos(w,nullptr,0,0,px(480),px(200),SWP_NOACTIVATE|SWP_NOZORDER);
    RECT compact{};
    GetClientRect(w,&compact);
    paintContent(w,dc,compact);
    auto retry=std::find_if(links.begin(),links.end(),[](auto& link){return link.id==onlineFromErrorPage;});
    if(retry==links.end())return 141;
    POINT point{(retry->r.left+retry->r.right)/2,(retry->r.top+retry->r.bottom)/2};
    SendMessage(w,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(point.x,point.y));
    SendMessage(w,WM_LBUTTONUP,0,MAKELPARAM(point.x,point.y));
    auto siteResponse=[&](DWORD status){
        auto page=wait();
        if(!page||isErrorPage()||tabs[active].response->httpStatus!=status||
           page->title!=L"From site "+std::to_wstring(status)||
           text(*page)!=L"Site response "+std::to_wstring(status))return false;
        paintContent(w,dc,compact);
        return page->layout&&std::none_of(links.begin(),links.end(),[](auto& link){return link.id==retryErrorPage||link.id==onlineFromErrorPage;});
    };
    if(!siteResponse(404))return 139;
    navigate(w,base+L"/server-error");
    if(!siteResponse(500))return 173;
    return 0;
}
