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
        SendDlgItemMessage(w,101,EM_LIMITTEXT,42,0);
        return TRUE;
    }
    if(msg==WM_COMMAND&&LOWORD(wp)==IDOK){
        wchar_t value[50]{};
        GetDlgItemText(w,101,value,50);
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
    if(name.empty()) name=profile;
    std::wstring cmd=L"\""+std::wstring(exe)+L"\" "+args+L" --profile="+name;
    STARTUPINFO si{}; si.cb=sizeof(si);
    PROCESS_INFORMATION pi{};
    if(CreateProcess(exe,cmd.data(),nullptr,nullptr,FALSE,0,nullptr,nullptr,&si,&pi)){
        CloseHandle(pi.hProcess);CloseHandle(pi.hThread);
    }else MessageBox(w,L"Could not open window.",L"Browser",MB_ICONWARNING);
}
int internal(){
    return aboutIndex(tabs[active].location);
}
void showInternal(HWND w){
    InvalidateRect(w,nullptr,FALSE);
    int i=internal();
    if(library::visible()) library::hide();
    if(i>=3&&i<=5) library::show(w,i==3?library::Downloads:i==4?library::History:library::Bookmarks);
}
void openPage(HWND w,int i){ navigate(w,std::wstring(L"about:")+pages[i]); }
void toolAction(HWND w,int id){
    switch(id){
    case 0:library::show(w,library::Downloads);break;
    case 1:MessageBox(w,L"Offline preview. Web protection is not active.",L"Protection",MB_OK);break;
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
    for(auto& d:std::filesystem::directory_iterator(profileRoot/L"Profiles",ec))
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
int maxScroll=0;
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
        SetDCBrushColor(h,RGB(40,35,57)); FillRect(h,&bar,brush);
        int x=px(14);
        for(auto& url:marks()){
            if(x+px(145)>width-px(40)) break;
            RECT r{x,y,x+px(133),bar.bottom};
            links.push_back({r,500,url});
            text(r,L"\u2605  "+host(url),RGB(222,207,252)); x+=px(145);
        }
        RECT more{width-px(38),y,width,bar.bottom};
        links.push_back({more,5,L""}); text(more,L"\u00BB",RGB(220,210,255));
        if(marks().empty()) text({x,y,width-px(44),bar.bottom},L"Bookmarks   /   Ctrl+D to add",RGB(174,163,199));
        y=bar.bottom;
    }
    if(pageId>=0){
        IntersectClipRect(h,0,header?y:0,width,client.bottom);
        if(full) y=0; // the revealed toolbar overlays the existing page
        int x=std::max(px(20),(width-px(738))/2),right=width-x;
        int line=y+px(26)-scrollPage;
        constexpr COLORREF ink=RGB(245,242,255),sub=RGB(179,173,201),accent=RGB(196,164,255);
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
        box({x,line,right,line+px(84)},16,RGB(49,39,76));
        box({x+px(17),line+px(19),x+px(63),line+px(65)},14,RGB(78,57,125));
        symbol(x+px(40),line+px(42),pageIcons[pageId],ink);
        SelectObject(h,headingFont);
        text({x+px(80),line+px(9),right-px(12),line+px(47)},pageNames[pageId],ink);
        SelectObject(h,ui);
        text({x+px(80),line+px(45),right-px(12),line+px(72)},descriptions[pageId],sub);
        line+=px(92);
        auto section=[&](LPCWSTR name){
            text({x+px(5),line,right,line+px(38)},name,accent);
            RECT rule{x+px(150),line+px(19),right,line+px(19)+1};
            SetDCBrushColor(h,RGB(65,59,80));
            FillRect(h,&rule,brush);
            line+=px(38);
        };
        auto toggle=[&](int cy,bool on){
            int left=right-px(58);
            box({left,cy-px(11),left+px(40),cy+px(11)},11,on?RGB(143,102,228):RGB(83,79,99));
            int cx=left+px(on?29:11);
            SetDCBrushColor(h,on?ink:RGB(201,197,213));
            Ellipse(h,cx-px(8),cy-px(8),cx+px(8),cy+px(8));
        };
        auto link=[&](int id,std::wstring label,std::wstring value=L"",std::wstring detail=L""){
            bool pageLink=id>=0&&id<11;
            if(pageLink&&detail.empty()) detail=descriptions[id];
            int ht=px(detail.empty()?44:60);
            RECT r{x,line,right,line+ht};
            if(id>=0) links.push_back({r,id,value});
            box(r,11,RGB(42,39,55));
            int cy=line+ht/2;
            auto icon=pageLink?pageIcons[id]:id==20||id==21?L"\uE721":id==22?pageIcons[5]:
                id==23?L"\uE8C4":id==24?L"\uE72C":id==25?L"\uE710":id==26?pageIcons[8]:
                id==28?L"\uE74D":id<0?pageIcons[pageId]:pageIcons[9];
            symbol(x+px(27),cy,icon,accent);
            int end=right-px(id==21?160:65);
            text({x+px(52),line,end,r.bottom-(detail.empty()?0:px(20))},label,ink);
            if(!detail.empty()) text({x+px(52),cy,end,r.bottom-px(5)},detail,sub);
            if(id==22||id==23) toggle(cy,id==22?bookmarksBar:liveTitles);
            else if(id>=0){
                if(id==21) text({end, line,right-px(40),r.bottom},engines[engine],accent);
                symbol(right-px(26),cy,id==21?L"\uE72C":L"\uE76C",sub);
            }
            line+=ht+px(6);
        };
        if(pageId<=1){
            section(L"Quick access");
            link(20,L"Search or enter an address     Ctrl+L");
            for(int i:{5,4,3,2,6,7,8,9,10}) link(i,pageNames[i]);
        }else if(pageId==2){
            section(L"General");
            link(21,L"Search engine",L"",L"Click to cycle through search providers");
            link(22,L"Bookmarks toolbar",L"",L"Show bookmarks below the address bar");
            link(23,L"Live tab titles",L"",L"Update the tab title as you type");
            section(L"Appearance & tools");
            for(int i:{10,6,7}) link(i,pageNames[i]);
            section(L"Your browser");
            for(int i:{8,9,5,4,3}) link(i,pageNames[i]);
        }else if(pageId<=5) link(pageId,L"Open list");
        else if(pageId==6||pageId==10){
            constexpr LPCWSTR hints[]={L"Browse local downloads",L"Check protection status in the offline preview",
                L"Find previously visited pages",L"Open your saved addresses",L"Start a fresh tab",
                L"Open a separate private window",L"Hide the toolbar and tabs",L"Manage browser preferences"};
            auto toolRow=[&](int i,RECT r,bool lifted){
                int id=order[i],cy=(r.top+r.bottom)/2;
                if(lifted){
                    RECT shadow=r;OffsetRect(&shadow,0,px(5));
                    box(shadow,13,RGB(16,14,24));
                    box(r,12,accent);
                    InflateRect(&r,-1,-1);
                }
                box(r,11,lifted?RGB(66,51,100):RGB(42,39,55));
                if(pageId==10) symbol(r.left+px(16),cy,L"\uE700",sub);
                symbol(r.left+px(47),cy,glyphs[id],status[id]==2?accent:sub);
                text({r.left+px(74),r.top+px(3),right-px(70),cy+px(2)},toolNames[id],ink);
                text({r.left+px(74),cy,right-px(70),r.bottom-px(3)},hints[id],sub);
                if(status[id]) toggle(cy,status[id]==2);
                else symbol(right-px(38),cy,L"\uE710",RGB(89,230,167));
            };
            RECT floating{};
            for(int group:{1,0}){
                section(group?L"On toolbar":L"Hidden & available");
                for(int i=0;i<8;i++){
                    if((status[order[i]]==2)!=bool(group)) continue;
                    RECT r{x,line,right,line+px(54)};
                    links.push_back({r,100+i,L""});
                    if(toolDrag::lifted(i,false)){
                        box(r,11,RGB(33,30,45));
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
            link(-1,L"Open tabs     /     "+std::to_wstring(count()));
            link(-1,L"GDI objects     /     "+std::to_wstring(GetGuiResources(GetCurrentProcess(),GR_GDIOBJECTS)));
            link(24,L"Refresh");
        }else if(pageId==8){
            link(25,L"+ Create profile");
            for(auto& name:profiles()) link(26,name+(name==profile?L"    /    Current":L"    /    Open"),name);
        }else{
            link(27,L"Restore last closed window     Ctrl+Shift+N");
            if(!closed.empty()) link(28,L"Clear recently closed tabs");
            if(closed.empty()) link(-1,L"No recently closed tabs");
            for(int i=int(closed.size())-1;i>=0;i--)
                link(200+i,closed[i].address.empty()?L"New Tab":closed[i].address);
        }
        maxScroll=std::max(0,int(line+scrollPage-client.bottom)+px(12));
    }
    RestoreDC(h,saved);
}
void pageClick(HWND w,int id,std::wstring value){
    if(id<0) return;
    if(id<11){
        if(id==internal()) showInternal(w); else openPage(w,id);
    }else if(id==20){SetFocus(edit);SendMessage(edit,EM_SETSEL,0,-1);}
    else if(id==21) engine=(engine+1)%3;
    else if(id==22) bookmarksBar=!bookmarksBar;
    else if(id==23) liveTitles=!liveTitles;
    else if(id==25){
        Prompt p{L"Profile name (letters, numbers, - or _)",L""};
        if(!prompt(w,p)) return;
        if(!validProfile(p.value)||p.value==L"Default"){
            MessageBox(w,L"Choose a different profile name.",L"Profiles",MB_OK);return;
        }
        std::error_code ec;
        if(!std::filesystem::create_directories(profileRoot/L"Profiles"/p.value,ec)){
            MessageBox(w,L"Profile already exists or could not be created.",L"Profiles",MB_OK);return;
        }
        launchWindow(w,L"--new",p.value);
    }else if(id==26) launchWindow(w,L"--new",value);
    else if(id==27) launchWindow(w,L"--restore");
    else if(id==28){ if(MessageBox(w,L"Clear recently closed tabs?",L"Browser",MB_YESNO|MB_DEFBUTTON2)==IDYES){closed.clear();session::mark(w);scrollPage=0;} }
    else if(id>=100&&id<108){
        auto& state=status[order[id-100]];
        state=state==2?1:2;
    }else if(id==500) navigate(w,value);
    else if(id>=200&&id-200<int(closed.size())){
        std::rotate(closed.begin()+(id-200),closed.begin()+(id-199),closed.end());
        newTab(w,true);
    }
    if((id>=21&&id<=23)||(id>=100&&id<108)) preferences(w);
    InvalidateRect(w,nullptr,FALSE);
}
