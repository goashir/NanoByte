#include "permissions.h"
#include "../engine/network.h"
#include <array>
#include "about.h"
#include "controls.h"
#include "../navigation.h"
#include "../drag.h"
#include <psapi.h>
INT_PTR CALLBACK promptProc(HWND w,UINT msg,WPARAM wp,LPARAM lp){
    if(msg==WM_INITDIALOG){
        auto p=(Prompt*)lp;
        SetWindowLongPtr(w,GWLP_USERDATA,lp);
        SetWindowText(w,p->title);
        SetDlgItemText(w,101,p->value.c_str());
        auto limit=wcsstr(p->title,L"HTTPS")?2047:(wcsstr(p->title,L"Find in page")||wcsstr(p->title,L"Proxy"))?256:42;
        SendDlgItemMessage(w,101,EM_LIMITTEXT,limit,0);
        if(wcsstr(p->title,L"Find in page")||wcsstr(p->title,L"Proxy"))SendDlgItemMessage(w,101,EM_SETSEL,0,-1);
        return TRUE;
    }
    if(msg==WM_COMMAND&&LOWORD(wp)==IDOK){
        wchar_t value[2048]{};
        GetDlgItemText(w,101,value,2048);
        if(*value){ ((Prompt*)GetWindowLongPtr(w,GWLP_USERDATA))->value=value; EndDialog(w,IDOK); }
        return TRUE;
    }
    if(msg==WM_COMMAND&&LOWORD(wp)==IDCANCEL){EndDialog(w,IDCANCEL);return TRUE;}
    return FALSE;
}
bool prompt(HWND w,Prompt& p){
    return DialogBoxParam(GetModuleHandle(nullptr),MAKEINTRESOURCE(100),w,promptProc,(LPARAM)&p)==IDOK;
}
void launchWindow(HWND w,std::wstring args,std::wstring name){
    wchar_t exe[32768]{};
    GetModuleFileName(nullptr,exe,std::size(exe));
    if(name.empty()) name=browser().profile;
    std::wstring cmd=L"\""+std::wstring(exe)+L"\" "+args+L" --profile="+name;
    STARTUPINFO si{}; si.cb=sizeof(si);
    PROCESS_INFORMATION pi{};
    if(CreateProcess(exe,cmd.data(),nullptr,nullptr,FALSE,0,nullptr,nullptr,&si,&pi)){
        CloseHandle(pi.hProcess);CloseHandle(pi.hThread);
    }else MessageBox(w,L"Could not open window.",L"NanoByte",MB_ICONWARNING);
}
int internal(){
    return aboutIndex(tabs[active].location);
}
void showInternal(HWND w){
    InvalidateRect(w,nullptr,FALSE);
    int i=internal();
    if(library::visible()) library::hide();
    settingsTyping=false;
    if(i>=3&&i<=4) library::show(w,i==3?library::Downloads:i==4?library::History:library::Bookmarks);
}
void openPage(HWND w,int i){ navigate(w,std::wstring(L"about:")+pages[i]); }
void toolAction(HWND w,int id){
    switch(id){
    case 0:library::show(w,library::Downloads);break;
    case 1:appearance::site(w);break;
    case 2:library::show(w,library::History);break;
    case 3:library::show(w,library::Bookmarks);break;
    case 4:newTab(w);break;
    case 5:launchWindow(w,L"--private");break;
    case 6:fullscreen(w);break;
    case 7:openPage(w,2);break;
    }
}
void overflowMenu(HWND w,POINT p){
    std::vector<MenuRow> rows;
    for(int i=shown;i<int(buttons.size());i++) rows.push_back({100+buttons[i],toolNames[buttons[i]],L""});
    rows.push_back({110,L"Customize Toolbar...",L""});
    int id=trackPopup(w,p,rows,240);
    if(id==110) openPage(w,10);
    else if(id>=100) toolAction(w,id-100);
}
std::vector<std::wstring> profiles(){
    std::vector<std::wstring> names={L"Default"};
    std::error_code ec;
    for(auto& d:std::filesystem::directory_iterator(profileRoot()/L"Profiles",ec))
        if(!d.is_symlink(ec)&&d.is_directory(ec)&&validProfile(d.path().filename().wstring())) names.push_back(d.path().filename().wstring());
    return names;
}
static HFONT symbolFont;
void resetPageFont(){
    DeleteObject(symbolFont);
    symbolFont=CreateFontW(-px(17),0,0,0,FW_NORMAL,0,0,0,DEFAULT_CHARSET,0,0,CLEARTYPE_QUALITY,0,L"Segoe MDL2 Assets");
}
void releasePageFont(){ DeleteObject(symbolFont); symbolFont=nullptr; }
int movingTool=-1,dropTool=-1;
std::vector<Link> links;
int linkAt(int x,int y){
    for(auto& a:links) if(PtInRect(&a.r,{x,y})) return a.id;
    return -1;
}
int toolTarget(int x,int y){
    int id=hit(x,y);
    if(id>=toolBase&&id<toolBase+shown)
        return 100+int(std::find(order.begin(),order.end(),buttons[id-toolBase])-order.begin());
    return linkAt(x,y);
}
std::wstring settingsQuery;
bool settingsTyping=false;
int settingsSection=0;
namespace {
constexpr int networkSection=5;
}
void openNetworkSettings(HWND w){
    if(internal()!=2){
        const bool privateMode=tabs[active].privateMode;
        newTab(w,false,privateMode);
        openPage(w,2);
    }
    settingsSection=networkSection;
    settingsTyping=false;
    settingsQuery.clear();
    tabs[active].viewport.offset=0;
    InvalidateRect(w,nullptr,FALSE);
}
std::wstring networkTransportLabel(){
    return net::backend()==net::Backend::Curl?L"libcurl / HTTP/3 available":L"WinHTTP / Windows";
}
std::wstring networkDnsLabel(){
    if(net::backend()==net::Backend::WinHttp)return L"Windows";
    switch(net::dnsMode()){
    case net::DnsMode::Https:return L"DNS over HTTPS / Cloudflare / Direct connections";
    case net::DnsMode::Quic:return L"DNS over QUIC / AdGuard / Direct connections";
    default:return L"System / IPv4 + IPv6";
    }
}
std::wstring networkProxyLabel(){
    const auto proxy=net::proxy();
    if(proxy.empty())return L"Windows system settings";
    return proxy==L"direct"?L"Direct connection":proxy;
}
void drawPage(HWND w,HDC h){
    links.clear();
    int pageId=internal();
    if((!header||!bookmarksBar)&&pageId<0) return;
    RECT client;GetClientRect(w,&client);
    int saved=SaveDC(h);
    SetBkMode(h,TRANSPARENT);
    auto brush=(HBRUSH)GetStockObject(DC_BRUSH);
    SelectObject(h,brush); SelectObject(h,GetStockObject(NULL_PEN));
    auto text=[&](RECT r,const std::wstring& label,COLORREF color){
        SetTextColor(h,color);
        DrawText(h,label.c_str(),-1,&r,DT_SINGLELINE|DT_END_ELLIPSIS|DT_NOPREFIX|DT_VCENTER);
    };
    SelectObject(h,ui);
    int y=px(96);
    if(bookmarksBar&&header){
        RECT bar{0,y,width,y+px(32)};
        SetDCBrushColor(h,appearance::color(RGB(40,35,57))); FillRect(h,&bar,brush);
        int x=px(14);
        for(auto& url:marks()){
            if(x+px(145)>width-px(40)) break;
            RECT r{x,y,x+px(133),bar.bottom};
            links.push_back({r,500,url});
            text(r,L"\u2605  "+host(url),appearance::color(RGB(222,207,252))); x+=px(145);
        }
        RECT more{width-px(38),y,width,bar.bottom};
        links.push_back({more,5,L""}); text(more,L"\u00BB",appearance::color(RGB(220,210,255)));
        if(marks().empty()) text({x,y,width-px(44),bar.bottom},L"Bookmarks   /   Ctrl+D to add",appearance::color(RGB(174,163,199)));
        y=bar.bottom;
    }
    if(pageId>=0){
        IntersectClipRect(h,0,header?y:0,width,client.bottom);
        if(full) y=0; // the revealed toolbar overlays the existing page
        int x=std::max(px(20),(width-px(738))/2),right=width-x;
        auto& view=tabs[active].viewport;
        int line=y+px(26)-view.offset;
        const COLORREF ink=appearance::color(RGB(245,242,255)),sub=appearance::color(RGB(179,173,201)),accent=appearance::color(RGB(196,164,255));
        auto box=[&](RECT r,int radius,COLORREF color){
            SetDCBrushColor(h,color);
            RoundRect(h,r.left,r.top,r.right,r.bottom,px(radius*2),px(radius*2));
        };
        auto symbol=[&](int cx,int cy,LPCWSTR code,COLORREF color){
            RECT r{cx-px(15),cy-px(15),cx+px(15),cy+px(15)};
            SelectObject(h,symbolFont);
            SetTextColor(h,color);
            DrawText(h,code,-1,&r,DT_SINGLELINE|DT_CENTER|DT_VCENTER);
            SelectObject(h,ui);
        };
        if(pageId==2){
            constexpr LPCWSTR categories[]={L"All settings",L"General",L"Appearance",L"Library",L"System",L"Network"};
            bool wide=width>=px(750);
            int left=std::max(px(16),(width-px(990))/2);
            right=width-left;
            x=wide?left+px(202):left;
            constexpr int compactColumns=3;
            for(int i=0;i<int(std::size(categories));i++){
                int cell=(right-left)/compactColumns;
                int top=wide?y+px(26+i*48):line+px(44)*(i/compactColumns);
                int start=wide?left:left+(i%compactColumns)*cell;
                RECT r{start,top,wide?x-px(18):start+cell-px(3),top+px(40)};
                links.push_back({r,60+i,L""});
                bool on=settingsSection==i;
                box(r,10,appearance::color(on?RGB(73,52,115):RGB(39,36,51)));
                if(wide) symbol(start+px(20),top+px(20),pageIcons[std::array{2,0,10,5,7,11}[i]],on?ink:accent);
                r.left+=px(wide?40:6);
                text(r,categories[i],on?ink:sub);
            }
            if(!wide) line+=px(96);
        }
        box({x,line,right,line+px(84)},16,appearance::color(RGB(49,39,76)));
        box({x+px(17),line+px(19),x+px(63),line+px(65)},14,appearance::color(RGB(78,57,125)));
        symbol(x+px(40),line+px(42),pageIcons[pageId],ink);
        SelectObject(h,headingFont);
        text({x+px(80),line+px(9),right-px(12),line+px(47)},pageNames[pageId],ink);
        SelectObject(h,ui);
        text({x+px(80),line+px(45),right-px(12),line+px(72)},descriptions[pageId],sub);
        line+=px(92);
        auto section=[&](LPCWSTR name){
            text({x+px(5),line,right,line+px(38)},name,accent);
            RECT rule{x+px(150),line+px(19),right,line+px(19)+1};
            SetDCBrushColor(h,appearance::color(RGB(65,59,80)));
            FillRect(h,&rule,brush);
            line+=px(38);
        };
        auto toggle=[&](int cy,bool on){
            int left=right-px(58);
            box({left,cy-px(11),left+px(40),cy+px(11)},11,on?appearance::color(RGB(143,102,228)):appearance::color(RGB(83,79,99)));
            int cx=left+px(on?29:11);
            SetDCBrushColor(h,appearance::light?RGB(255,255,255):on?ink:appearance::color(RGB(201,197,213)));
            Ellipse(h,cx-px(8),cy-px(8),cx+px(8),cy+px(8));
        };
        int matches=0;
        auto link=[&](int id,std::wstring label,std::wstring value=L"",std::wstring detail=L""){
            bool pageLink=id>=0&&id<int(std::size(pages));
            if(pageLink&&detail.empty()) detail=descriptions[id];
            if(pageId==2&&!settingsQuery.empty()&&!contains(label,settingsQuery)&&!contains(detail,settingsQuery)&&
                !(id==30&&contains(L"Dark Light Auto Windows",settingsQuery))&&
                !(id==21&&contains(appearance::provider(),settingsQuery))) return;
            matches++;
            int ht=px(detail.empty()?44:60);
            RECT r{x,line,right,line+ht};
            if(id>=0) links.push_back({r,id,value});
            box(r,11,appearance::color(RGB(42,39,55)));
            int cy=line+ht/2;
            auto icon=id==30?L"\uE790":id==31?L"\uE2B1":id==32?L"\uE896":id==33?L"\uE735":pageLink?pageIcons[id]:id==20||id==21?L"\uE721":id==22?pageIcons[5]:
                id==23?L"\uE8C4":id==24?L"\uE72C":id==25?L"\uE710":id==26?pageIcons[8]:
                id==28?L"\uE74D":id<0?pageIcons[pageId]:pageIcons[9];
            symbol(x+px(27),cy,icon,accent);
            int end=right-px(id==21?134:65);
            text({x+px(52),line,end,r.bottom-(detail.empty()?0:px(20))},label,ink);
            if(!detail.empty()) text({x+px(52),cy,end,r.bottom-px(5)},detail,sub);
            if(id==47) toggle(cy,pagePrintingEnabled);
            if(id==22||id==23||id==40) toggle(cy,id==40?net::offline():id==22?bookmarksBar:liveTitles);
            else if(id>=0){
                if(id==21) text({end, line,right-px(40),r.bottom},appearance::provider(),accent);
                symbol(right-px(26),cy,id==21?L"\uE72C":L"\uE76C",sub);
            }
            line+=ht+px(6);
        };
        if(pageId<=1){
            section(L"Quick access");
            link(20,L"Search or enter an address     Ctrl+L");
            for(int i:{5,4,3,2,6,7,9,10}) link(i,pageNames[i]);
        }else if(pageId==2){
            RECT search{x,line,right,line+px(42)};
            links.push_back({search,searchSettings,L""});
            box(search,10,settingsTyping?accent:appearance::color(RGB(75,67,99)));
            InflateRect(&search,-px(1),-px(1));box(search,10,field);
            symbol(x+px(23),line+px(21),L"\uE721",accent);
            search.left+=px(48);
            text(search,settingsQuery.empty()&&!settingsTyping?L"Find a setting   Ctrl+F":settingsQuery+(settingsTyping?L"|":L""),settingsTyping?ink:sub);
            line+=px(50);
            auto group=[&](int i,LPCWSTR title){
                if(settingsSection&&settingsSection!=i) return false;
                if(settingsQuery.empty()) section(title);
                return true;
            };
            if(group(1,L"General")){
                link(21,L"Search engines",L"",L"Choose, add, edit or remove a provider");
                link(23,L"Live tab titles",L"",L"Update the tab title as you type");
                link(47,L"Enable page printing",L"",L"Allow Ctrl+P to print page text");
            }
            if(group(2,L"Appearance")){
                link(30,L"Theme",L"",appearance::theme==0?L"Dark  /  Default":appearance::theme==1?L"Light":L"Auto  /  Follow Windows");
                constexpr LPCWSTR hues[]={L"Violet",L"Ocean",L"Mint",L"Rose",L"Amber"};
                link(31,L"Accent color",L"",hues[appearance::accent]);
                link(22,L"Bookmarks toolbar",L"",L"Show bookmarks below the address bar");
                link(10,pageNames[10]);
            }
            if(group(3,L"Library")) for(int i:{5,4,3,9}) link(i,pageNames[i]);
            if(group(networkSection,L"Network")){
                link(40,L"Work offline",L"",net::offline()?L"Offline / Cached copies only":L"Online / Network requests enabled");
                link(45,L"HTTP transport",L"",networkTransportLabel());
                link(net::backend()==net::Backend::Curl?46:-1,L"DNS for direct connections",L"",networkDnsLabel());
                link(41,L"Proxy",L"",networkProxyLabel());
                auto cache=net::stats(tabs[active].privateMode);
                link(43,L"Clear HTTP cache",L"",std::to_wstring(cache.entries)+L" items   /   "+
                     std::to_wstring((cache.bytes+1023)/1024)+L" KiB   /   Keep cookies");
                link(42,L"Clear session data",L"",L"Clear cookies and HTTP and font caches for this browsing mode");
            }
            if(group(4,L"System")){
                link(44,L"Local storage",L"",L"View history, bookmarks and session database sizes");
                for(int i:{11,6,7}) link(i,pageNames[i]);
            }
            if(!matches) text({x,line,right,line+px(42)},L"No matching settings",sub);
        }else if(pageId==5){
            link(33,L"Manage bookmarks",L"",L"Folders, separators, editing and drag to reorder");
            link(34,L"Bookmark editor",L"",L"Add an address to a folder");
        }else if(pageId<=4){
            link(pageId,L"Open list");
            if(pageId==3) link(32,L"Simulate download",L"",L"Preview progress and speed without network access");
        }
        else if(pageId==6||pageId==10){
            constexpr LPCWSTR hints[]={L"Browse local downloads",L"Check connection status and site permissions",
                L"Find previously visited pages",L"Open your saved addresses",L"Start a fresh tab",
                L"Open a separate private window",L"Hide the toolbar and tabs",L"Manage browser preferences"};
            auto toolRow=[&](int i,RECT r,bool lifted){
                int id=order[i],cy=(r.top+r.bottom)/2;
                if(lifted){
                    RECT shadow=r;OffsetRect(&shadow,0,px(5));
                    box(shadow,13,appearance::color(RGB(16,14,24)));
                    box(r,12,accent);
                    InflateRect(&r,-1,-1);
                }
                box(r,11,lifted?appearance::color(RGB(66,51,100)):appearance::color(RGB(42,39,55)));
                if(pageId==10) symbol(r.left+px(16),cy,L"\uE700",sub);
                symbol(r.left+px(47),cy,glyphs[id],status[id]==2?accent:sub);
                text({r.left+px(74),r.top+px(3),right-px(70),cy+px(2)},toolNames[id],ink);
                text({r.left+px(74),cy,right-px(70),r.bottom-px(3)},hints[id],sub);
                if(status[id]) toggle(cy,status[id]==2);
                else symbol(right-px(38),cy,L"\uE710",appearance::color(RGB(89,230,167)));
            };
            RECT floating{};
            for(int group:{1,0}){
                section(group?L"On toolbar":L"Hidden & available");
                for(int i=0;i<8;i++){
                    if((status[order[i]]==2)!=bool(group)) continue;
                    RECT r{x,line,right,line+px(54)};
                    links.push_back({r,100+i,L""});
                    if(toolDrag::lifted(i,false)){
                        box(r,11,appearance::color(RGB(33,30,45)));
                        floating=r;
                    }else{
                        OffsetRect(&r,0,toolDrag::shift(i,false));
                        toolRow(i,r,false);
                    }
                    if(i==dropTool&&toolDrag::active){
                        SetDCBrushColor(h,accent);
                        RECT marker{x,line-px(3),right,line-px(1)};
                        FillRect(h,&marker,brush);
                    }
                    line+=px(60);
                }
            }
            if(!IsRectEmpty(&floating)){
                InflateRect(&floating,int(px(5)*toolDrag::lift),0);
                OffsetRect(&floating,0,toolDrag::delta(false)-int(px(3)*toolDrag::lift));
                toolRow(movingTool,floating,true);
            }
            if(pageId==6) link(10,pageNames[10]);
        }else if(pageId==7){
            PROCESS_MEMORY_COUNTERS mem{};
            GetProcessMemoryInfo(GetCurrentProcess(),&mem,sizeof(mem));
            link(-1,L"Working set     /     "+std::to_wstring(mem.WorkingSetSize/1048576)+L" MB");
            link(-1,L"Window memory target     /     "+std::to_wstring(budget::window)+L" MiB including tab workers");
            link(-1,L"Open tabs     /     "+std::to_wstring(count()));
            link(-1,L"GDI objects     /     "+std::to_wstring(GetGuiResources(GetCurrentProcess(),GR_GDIOBJECTS)));
            auto http=net::stats(tabs[active].privateMode);
            link(-1,L"HTTP cache     /     "+std::to_wstring(http.entries)+L" items     /     "+
                     std::to_wstring((http.bytes+1023)/1024)+L" KiB");
            link(-1,L"Cache hits  "+std::to_wstring(http.hits)+L"     /     Misses  "+std::to_wstring(http.misses));
            link(24,L"Refresh");
            section(L"Tab tasks");
            for(int i=0;i<count();i++){
                auto& t=tabs[i];
                auto bytes=sizeof(Tab)+t.preview.capacity()*sizeof(unsigned);
                auto add=[&](const std::wstring& s){bytes+=(s.capacity()+1)*sizeof(wchar_t);};
                add(t.address);add(t.group);add(t.location);
                for(auto& u:t.back) add(u);
                for(auto& u:t.forward) add(u);
                bytes+=(t.back.capacity()+t.forward.capacity())*sizeof(std::wstring);
                std::wstring title=t.privateMode?L"Private tab":t.address.empty()?L"New tab":t.address;
                std::wstring state=t.crashed?L"Crashed   ":t.sleeping?L"Sleeping   ":L"";
                if(t.worker){
                    state=L"AppContainer   /   PID "+std::to_wstring(t.worker->pid())+L"   /   "+
                          std::to_wstring(t.worker->committed()/1024)+L" KiB private   ";
                    if(auto limit=t.worker->cpuLimit())state+=L"/   CPU cap "+std::to_wstring(limit)+L"%   ";
                }
                if(t.response&&t.response->document){
                    const auto& document=*t.response->document;
                    state+=L"/   Style "+std::to_wstring(document.meta.styleMicros)+L" µs   /   Layout "+
                        std::to_wstring(document.layoutMicros)+L" µs   /   Paint "+
                        std::to_wstring(document.paintMicros)+L" µs   ";
                }
                link(1000+i,title,L"",state+L"UI CPU "+std::to_wstring(t.cpuTicks/10000)+
                     L" ms   /   Estimated tab data "+std::to_wstring((bytes+1023)/1024)+L" KiB");
            }
        }else if(pageId==11){
            link(35,L"Simulate all requests",L"",L"Reset the demo and show the permission panel");
            link(36,L"Review decisions",L"",L"Click the icon beside the address to change an answer");
            section(L"Try a sample site");
            link(37,L"meet.test",L"",L"Microphone and camera");
            link(38,L"push.test",L"",L"Push notifications");
            link(39,L"maps.test",L"",L"Location");
        }else if(pageId==8){
            link(25,L"+ Create profile");
            for(auto& name:profiles()) link(26,name+(name==browser().profile?L"    /    Current":L"    /    Open"),name);
        }else{
            link(27,L"Restore last closed window     Ctrl+Shift+N");
            if(!closed.empty()) link(28,L"Clear recently closed tabs");
            if(closed.empty()) link(-1,L"No recently closed tabs");
            for(int i=int(closed.size())-1;i>=0;i--)
                link(200+i,closed[i].address.empty()?L"New Tab":closed[i].address);
        }
        view.limit=std::max(0,int(line+view.offset-client.bottom)+px(12));
        if(view.offset>view.limit){
            view.offset=view.limit;
            InvalidateRect(w,nullptr,FALSE);
        }
    }
    RestoreDC(h,saved);
}
void pageClick(HWND w,int id,std::wstring value){
    if(id==onlineFromErrorPage){
        if(!isErrorPage()||!net::offline())return;
        net::configure(false,net::proxy());
        session::save(w);
        reloadPage(w);
        return;
    }
    if(id==retryErrorPage||id==backFromErrorPage){
        if(!isErrorPage())return;
        if(id==retryErrorPage)reloadPage(w);
        else travel(w,true);
        return;
    }
    if(id<0) return;
    settingsTyping=false;
    if(id>=1000){if(id-1000<count()) activate(w,id-1000);return;}
    if(id>=60&&id<=searchSettings){
        settingsSection=id==searchSettings?0:id-60;
        settingsTyping=id==searchSettings;
        if(!settingsTyping) settingsQuery.clear();
        tabs[active].viewport.offset=0;SetFocus(w);
    }else if(id==30||id==31){
        POINT pt;GetCursorPos(&pt);
        std::vector<MenuRow> items;
        if(id==30) items={{1,L"Dark",L"Default"},{2,L"Light",L""},{3,L"Auto",L"Windows"}};
        else for(auto label:{L"Violet",L"Ocean",L"Mint",L"Rose",L"Amber"}) items.push_back({int(items.size())+1,label,L""});
        int choice=trackPopup(w,pt,items,250);
        if(choice){
            (id==30?appearance::theme:appearance::accent)=choice-1;
            appearance::apply(w);appearance::save();
        }
    }else if(id==32) library::simulate(w);
    else if(id==47){pagePrintingEnabled=!pagePrintingEnabled;preferences(w);}
    else if(id==40) net::configure(!net::offline(),net::proxy());
    else if(id==41){
        POINT pt;GetCursorPos(&pt);
        int choice=trackPopup(w,pt,{{1,L"Windows settings",L""},{2,L"Direct",L""},{3,L"Custom proxy",L""}},250);
        if(choice==3){
            auto current=net::proxy();
            Prompt p{L"Proxy host:port",current==L"direct"?L"":current};
            if(!prompt(w,p)) return;
            const auto separator=p.value.rfind(L':');
            const auto port=separator==p.value.npos?L"":p.value.substr(separator+1);
            const auto number=port.size()<=5&&port.find_first_not_of(L"0123456789")==port.npos?
                wcstoul(port.c_str(),nullptr,10):0;
            if(p.value.find_first_not_of(L"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.:-[]")!=p.value.npos||
               !number||number>65535||!net::valid(L"http://"+p.value+L"/")){
                MessageBox(w,L"Enter a proxy host and a port from 1 to 65535.",L"Proxy",MB_OK);
                return;
            }
            net::configure(net::offline(),p.value);
        }else if(choice) net::configure(net::offline(),choice==1?L"":L"direct");
    }
    else if(id==46){
        POINT pt;GetCursorPos(&pt);
        auto choice=trackPopup(w,pt,{{1,L"System DNS",L"Default"},{2,L"DNS over HTTPS",L"Cloudflare"},{3,L"DNS over QUIC",L"AdGuard"}},320);
        if(choice&&net::dnsMode()!=net::DnsMode(choice-1)&&MessageBox(w,
            L"Changing DNS resets cookies in this window. Encrypted DNS requires a direct connection and a reachable provider.",
            L"DNS settings",MB_YESNO|MB_ICONQUESTION)==IDYES)net::setDnsMode(net::DnsMode(choice-1));
    }
    else if(id==45){
        POINT pt;GetCursorPos(&pt);
        int choice=trackPopup(w,pt,{{1,L"libcurl + OpenSSL",L"Default"},{2,L"WinHTTP",L""}},270);
        auto backend=choice==1?net::Backend::Curl:net::Backend::WinHttp;
        if(choice&&backend!=net::backend()&&MessageBox(w,
            L"Switching resets cookies and the in-memory HTTP cache for all tabs in this window. Active downloads will reconnect. Continue?",
            L"HTTP transport",MB_YESNO|MB_ICONQUESTION)==IDYES)net::setBackend(backend);
    }
    else if(id==42) net::clear(tabs[active].privateMode);
    else if(id==43) net::clearCache(tabs[active].privateMode);
    else if(id==44){
        auto root=markFile().parent_path();
        auto size=[&](LPCWSTR name){
            std::error_code ec;
            auto n=std::filesystem::file_size(root/name,ec);
            return ec?std::uintmax_t(0):n;
        };
        auto kib=[](auto value){return std::to_wstring((value+1023)/1024)+L" KiB";};
        auto info=L"History    "+kib(size(L"sites.sqlite"))+
            L"\nSessions    "+kib(size(L"sessions.sqlite"))+
            L"\nBookmarks    "+kib(size(L"bookmarks.txt")+size(L"bookmarks.tree"))+
            L"\n\nProfile files only. Downloads are stored separately.";
        MessageBox(w,info.c_str(),L"Local storage",MB_OK);
    }
    else if(id==35) permissions::simulate(w);
    else if(id==36){
        if(tabs[active].permissions.empty()) permissions::simulate(w);
        else permissions::toggle(w);
    }
    else if(id>=37&&id<=39) navigate(w,id==37?L"https://meet.test/":id==38?L"https://push.test/":L"https://maps.test/");
    else if(id==33) bookmarkTree(w);
    else if(id==34) bookmarkEditor(w);
    else if(id<int(std::size(pages))){
        if(id==internal()) showInternal(w); else openPage(w,id);
    }else if(id==20){SetFocus(edit);SendMessage(edit,EM_SETSEL,0,-1);}
    else if(id==21) appearance::manage(w);
    else if(id==22) bookmarksBar=!bookmarksBar;
    else if(id==23) liveTitles=!liveTitles;
    else if(id==25){
        Prompt p{L"Profile name (letters, numbers, - or _)",L""};
        if(!prompt(w,p)) return;
        if(!validProfile(p.value)||p.value==L"Default"){
            MessageBox(w,L"Choose a different profile name.",L"Profiles",MB_OK);return;
        }
        std::error_code ec;
        if(!std::filesystem::create_directories(profileRoot()/L"Profiles"/p.value,ec)){
            MessageBox(w,L"Profile already exists or could not be created.",L"Profiles",MB_OK);return;
        }
        launchWindow(w,L"--new",p.value);
    }else if(id==26) launchWindow(w,L"--new",value);
    else if(id==27) launchWindow(w,L"--restore");
    else if(id==28){ if(MessageBox(w,L"Clear recently closed tabs?",L"NanoByte",MB_YESNO|MB_DEFBUTTON2)==IDYES){closed.clear();session::mark(w);tabs[active].viewport.offset=0;} }
    else if(id>=100&&id<108){
        auto& state=status[order[id-100]];
        state=state==2?1:2;
    }else if(id==500) navigate(w,value);
    else if(id>=200&&id-200<int(closed.size())){
        std::rotate(closed.begin()+(id-200),closed.begin()+(id-199),closed.end());
        newTab(w,true);
    }
    if(id==40||id==41||id==45||id==46)session::save(w);
    if((id>=21&&id<=23)||(id>=100&&id<108)) preferences(w);
    InvalidateRect(w,nullptr,FALSE);
}
