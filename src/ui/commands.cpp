#include "permissions.h"
#include "controls.h"
#include "../navigation.h"
#include "../drag.h"
#include "../engine/network.h"
#include "../engine/document.h"

void recentMenu(HWND w,POINT p){
    std::vector<MenuRow> rows={{70,L"Restore Closed Window",L"Ctrl+Shift+N"}};
    for(int i=int(closed.size())-1;i>=0;--i)
        rows.push_back({100+i,closed[i].address.empty()?L"New Tab":closed[i].address.substr(0,40),L""});
    int cmd=trackPopup(w,p,rows,345);
    if(cmd==70) launchWindow(w,L"--restore");
    if(cmd>=100){
        std::rotate(closed.begin()+(cmd-100),closed.begin()+(cmd-99),closed.end());
        newTab(w,true);
    }
}
void selectTabs(HWND w,int i,bool shift){
    if(shift){
        for(int k=0;k<count();++k) tabs[k].selected=k>=std::min(active,i)&&k<=std::max(active,i);
    }else if(i!=active) tabs[i].selected=!tabs[i].selected;
    refresh(w);
}
void tabMenu(HWND w,int i,POINT pt){
    int previous=active;
    if(!tabs[i].selected&&i!=active){ saveAddress(); activate(w,i); }
    auto chosen=[&](int k){return k==active||tabs[k].selected;};
    std::vector<MenuRow> rows={
        {21,L"New Tab",L"Ctrl+T"},{22,L"Duplicate Selected",L""},{23,L"Move to New Window",L""},
        {24,L"New Group...",L""},{25,L"Add to Group",L"\u203A"},{26,L"Remove from Group",L""},
        {27,L"Rename / Recolor Group",L""},{28,L"Select All Tabs",L""},{0,L"",L""},
        {29,L"Copy Clean URL",L""},{30,L"Bookmark Selected",L""},{31,L"Search Tabs",L"Ctrl+Shift+K"},
        {32,L"Recently Closed",L"\u203A"},{0,L"",L""},{33,L"Close Tabs to Left",L""},
        {34,L"Close Tabs to Right",L""},{35,L"Close Other Tabs",L""},{36,L"Close Selected",L""}};
    rows.insert(rows.begin()+3,{{51,tabs[i].pinned?L"Unpin Tab":L"Pin Tab",L""},
        {58,L"Tab tools",L"\u203A"},{54,L"Move to Open Window",L"\u203A"}});
    if(!tabs[i].group.empty()){
        rows.insert(rows.begin()+6,{{55,tabs[i].collapsed?L"Expand Group":L"Collapse Group",L""},
            {56,L"Merge Group Into...",L""}});
    }
    int cmd=trackPopup(w,pt,rows,275);
    if(cmd==58){
        std::vector<MenuRow> tools={{52,L"Sleep Other Tabs",L""},{53,L"Close Duplicate Tabs",L""}};
        if(previous!=i) tools.insert(tools.begin(),{57,L"Sleep This Tab",L""});
        cmd=trackPopup(w,pt,tools,260);
    }
    if(cmd==57){activate(w,previous);sleepTab(w,i);return;}
    if(cmd==51){tabs[i].pinned=!tabs[i].pinned;activate(w,i);return;}
    if(cmd==52){for(int k=0;k<count();k++) sleepTab(w,k);return;}
    if(cmd==53){
        std::set<std::wstring> urls{tabs[active].location};
        for(int k=count()-1;k>=0;k--){
            auto& t=tabs[k];
            if(k!=active&&!t.pinned&&t.privateMode==tabs[active].privateMode&&!t.location.empty()&&!urls.insert(t.location).second) closeTab(w,k);
        }
        return;
    }
    if(cmd==54){moveToPeer(w,i,pt);return;}
    if(cmd==55){
        bool fold=!tabs[i].collapsed;
        int representative=i;
        for(int k=0;k<count();k++) if(tabs[k].sameGroup(tabs[i])){
            representative=std::min(k,representative);tabs[k].collapsed=fold;
        }
        activate(w,representative);return;
    }
    bool merge=cmd==56;
    if(merge) cmd=25;
    if(!cmd) return;
    if(cmd==21) newTab(w);
    if(cmd==22){
        saveAddress();snapshot();
        int n=count();
        for(int k=0;k<n;k++) if(chosen(k)){ Tab copy=tabs[k];copy.uid=newIdentity();copy.crashed=false;copy.worker.reset();copy.response.reset();copy.sleeping=!copy.location.empty()&&!copy.location.starts_with(L"about:");copy.permissions.clear();tabs.push_back(std::move(copy)); }
        animate(w);activate(w,count()-1);
    }
    if(cmd==23) windows::detach(w,i,{px(200),px(130)});
    if(cmd>=24&&cmd<=27){
        auto old=tabs[i].group;
        std::wstring title;
        int color=0;
        if(cmd==25){
            std::map<std::wstring,int> groups;
            for(auto& t:tabs) if((!merge||t.group!=old)&&!t.group.empty()&&t.privateMode==tabs[i].privateMode) groups[t.group]=t.color;
            if(groups.empty()){if(merge){MessageBeep(MB_ICONWARNING);return;}cmd=24;}
            else{
                std::vector<MenuRow> choices;
                for(auto& pair:groups) choices.push_back({100+int(choices.size()),pair.first,L""});
                int id=trackPopup(w,pt,choices,270);
                if(!id) return;
                title=choices[id-100].name; color=groups[title];
            }
        }
        if(cmd==24||cmd==27){
            Prompt p{L"Tab group title",cmd==27?old:L""};
            if(!prompt(w,p)) return;
            title=p.value;
            int id=trackPopup(w,pt,{{10,L"Violet",L""},{11,L"Blue",L""},{12,L"Mint",L""},
                {13,L"Orange",L""},{14,L"Rose",L""},{15,L"Purple",L""}},200);
            if(!id) return;
            color=id-10;
        }
        for(int k=0;k<count();k++){
            auto& t=tabs[k];
            if(t.privateMode!=tabs[i].privateMode) continue;
            if(((merge||cmd==27)&&!old.empty())?t.group==old:chosen(k)){
                session::mark(w);
                t.collapsed=false;t.group=title; t.color=color;
            }
        }
    }
    if(cmd>=24&&cmd<=27){
        for(auto& t:tabs) if(t.group==tabs[i].group) t.collapsed=false;
        mapTabs();follow=true;
    }
    if(cmd==28) for(auto& t:tabs) t.selected=true;
    if(cmd==29) copyText(w,cleanUrl(tabs[i].address));
    if(cmd==30){
        for(int k=0;k<count();k++) if(chosen(k)&&!tabs[k].address.empty()&&tabs[k].privateMode==tabs[active].privateMode)
            marks().insert(tabs[k].address);
        saveMarks(w);
    }
    if(cmd==31){ reveal(w,true);SetFocus(edit); SendMessage(edit,EM_SETSEL,0,-1);changeMode(w,2); }
    if(cmd==32) recentMenu(w,pt);
    if(cmd>=33&&cmd<=36){
        std::vector<int> remove;
        for(int k=0;k<count();k++)
            if(cmd==33?k<i:cmd==34?k>i:cmd==35?!chosen(k):chosen(k)) remove.push_back(k);
        for(auto it=remove.rbegin();it!=remove.rend();++it) closeTab(w,*it);
    }
    refresh(w);
}
void addressMenu(HWND w,POINT pt){
    dismiss(w);
    int id=trackPopup(w,pt,{{20,L"Undo",L"Ctrl+Z"},{21,L"Cut",L"Ctrl+X"},{22,L"Copy",L"Ctrl+C"},
        {23,L"Paste",L"Ctrl+V"},{24,L"Paste and Go",L""},{25,L"Copy Clean URL",L""},
        {26,L"Select All",L"Ctrl+A"},{0,L"",L""},{27,L"Search with Google",L"!g"},
        {28,L"Search with Bing",L"!b"},{29,L"Search with DuckDuckGo",L"!d"}},260);
    if(id>=20&&id<=23){UINT messages[]={WM_UNDO,WM_CUT,WM_COPY,WM_PASTE};SendMessage(edit,messages[id-20],0,0);}
    if(id==24&&IsClipboardFormatAvailable(CF_UNICODETEXT)){
        mode=0;SendMessage(edit,EM_SETSEL,0,-1);SendMessage(edit,WM_PASTE,0,0);accept(w);
    }
    if(id==25) copyText(w,cleanUrl(inputText()));
    if(id==26) SendMessage(edit,EM_SETSEL,0,-1);
    if(id>=27){engine=id-27;appearance::save();preferences(w);changeMode(w,3);}
}


void manageTools(HWND w,POINT p){
    std::vector<MenuRow> rows={{-1,L"Extension Manager",L""},{0,L"",L""}};
    for(int i=0;i<8;i++)
        rows.push_back({100+i,toolNames[i],status[i]==2?L"Disable":status[i]?L"Enable":L"Add"});
    int cmd=trackPopup(w,p,std::move(rows),245);
    if(cmd>=100&&cmd<108){
        int& state=status[cmd-100];
        state=state==2?1:2;
        applyTools(w,true);
    }
}
void customize(HWND w,POINT p,int index){
    if(index<0){manageTools(w,p);return;}
    int tool=buttons[index];
    int cmd=trackPopup(w,p,{
        {-1,toolNames[tool],L""},{0,L"",L""},
        {21,L"Manage Extension",L""},{22,L"Disable",L""},{23,L"Remove Extension",L""},
        {0,L"",L""},{24,L"Bookmarks",L"Ctrl+B"},{25,L"History",L"Ctrl+H"},
        {0,L"",L""},{26,L"Customize Toolbar...",L""}
    },240);
    if(cmd==21) manageTools(w,p);
    if(cmd==26) openPage(w,10);
    if(cmd==24) library::show(w,library::Bookmarks);
    if(cmd==25) library::show(w,library::History);
    if(cmd==22||cmd==23){
        status[tool]=cmd==22?1:0;
        applyTools(w,true);
    }
}
void saveScreenshot(HWND w){
    RECT r;
    GetClientRect(w,&r);
    int top=header?px(96):0;
    int W=r.right,H=r.bottom-top;
    if(W<=0||H<=0) return;
    UpdateWindow(w);
    Gdiplus::Bitmap image(W,H,PixelFormat32bppRGB);
    bool ok=false;
    {
        Gdiplus::Graphics g(&image);
        HDC src=GetDC(w),dst=g.GetHDC();
        ok=BitBlt(dst,0,0,W,H,src,0,top,SRCCOPY);
        g.ReleaseHDC(dst);
        ReleaseDC(w,src);
    }
    wchar_t file[MAX_PATH]=L"NanoByte.png";
    OPENFILENAME of{};
    of.lStructSize=sizeof(of);
    of.hwndOwner=w;
    of.lpstrFile=file;
    of.nMaxFile=MAX_PATH;
    of.lpstrFilter=L"PNG image\0*.png\0\0";
    of.lpstrDefExt=L"png";
    of.Flags=OFN_OVERWRITEPROMPT|OFN_NOCHANGEDIR|OFN_PATHMUSTEXIST;
    if(!GetSaveFileName(&of)) return;
    const CLSID png={0x557cf406,0x1a04,0x11d3,{0x9a,0x73,0,0,0xf8,0x1e,0xf3,0x2e}};
    if(!ok||image.Save(file,&png,nullptr)!=Gdiplus::Ok)
        MessageBox(w,L"Could not save screenshot.",L"Screenshot",MB_ICONWARNING);
}
namespace {
LRESULT CALLBACK sourceWindow(HWND w,UINT message,WPARAM wp,LPARAM lp){
    switch(message){
    case WM_CREATE:{
        auto create=reinterpret_cast<CREATESTRUCT*>(lp);
        auto text=static_cast<const wchar_t*>(create->lpCreateParams);
        HWND viewer=CreateWindowEx(0,L"EDIT",text,WS_CHILD|WS_VISIBLE|WS_VSCROLL|WS_HSCROLL|
            ES_MULTILINE|ES_READONLY|ES_AUTOHSCROLL,0,0,0,0,w,nullptr,create->hInstance,nullptr);
        if(!viewer)return -1;
        SendMessage(viewer,WM_SETFONT,reinterpret_cast<WPARAM>(GetStockObject(ANSI_FIXED_FONT)),TRUE);
        return 0;
    }
    case WM_SIZE:
        MoveWindow(GetWindow(w,GW_CHILD),0,0,LOWORD(lp),HIWORD(lp),TRUE);
        return 0;
    case WM_SETFOCUS:
        SetFocus(GetWindow(w,GW_CHILD));
        return 0;
    }
    return DefWindowProc(w,message,wp,lp);
}
}

void viewPageSource(HWND w){
    const auto response=tabs[active].response;
    if(!response||response->source.empty()){
        MessageBox(w,L"HTML source is available after the page finishes loading.",L"Page Source",MB_OK);
        return;
    }
    const auto& bytes=response->source;
    int length=MultiByteToWideChar(CP_UTF8,0,bytes.data(),int(bytes.size()),nullptr,0);
    std::wstring text(length,L' ');
    MultiByteToWideChar(CP_UTF8,0,bytes.data(),int(bytes.size()),text.data(),length);
    std::wstring lines;
    lines.reserve(text.size());
    for(size_t i=0;i<text.size();++i){
        if(text[i]==L'\n'&&(!i||text[i-1]!=L'\r')) lines+=L'\r';
        lines+=text[i]?text[i]:L'\ufffd';
    }
    if(response->sourceLimited)lines+=L"\r\n\r\n[Source preview truncated]";
    WNDCLASS cls{};
    cls.lpfnWndProc=sourceWindow;
    cls.hInstance=GetModuleHandle(nullptr);
    cls.lpszClassName=L"NanoBytePageSource";
    RegisterClass(&cls);
    auto title=L"Page Source | "+response->url;
    HWND viewer=CreateWindowEx(0,cls.lpszClassName,title.c_str(),WS_OVERLAPPEDWINDOW,
        CW_USEDEFAULT,CW_USEDEFAULT,px(900),px(640),w,nullptr,cls.hInstance,lines.data());
    if(viewer)ShowWindow(viewer,SW_SHOW);
}

void printPage(HWND w){
    if(!pagePrintingEnabled)return;
    const auto response=tabs[active].response;
    if(!response||!response->done)return;
    std::wstring text=response->body;
    if(response->document){
        for(const auto& item:response->document->items){
            auto part=response->document->read(item.text);
            if(part.empty())continue;
            text.append(part);
            text+=L'\n';
        }
    }
    if(text.empty())return;
    PRINTDLG dialog{};
    dialog.lStructSize=sizeof(dialog);
    dialog.hwndOwner=w;
    dialog.Flags=PD_RETURNDC|PD_NOSELECTION|PD_NOPAGENUMS;
    bool selected=PrintDlg(&dialog);
    if(dialog.hDevMode)GlobalFree(dialog.hDevMode);
    if(dialog.hDevNames)GlobalFree(dialog.hDevNames);
    if(!selected)return;
    HDC dc=dialog.hDC;
    int marginX=GetDeviceCaps(dc,LOGPIXELSX)/2;
    int marginY=GetDeviceCaps(dc,LOGPIXELSY)/2;
    int lineWidth=GetDeviceCaps(dc,HORZRES)-2*marginX;
    int bottom=GetDeviceCaps(dc,VERTRES)-marginY;
    HFONT font=CreateFont(-MulDiv(11,GetDeviceCaps(dc,LOGPIXELSY),72),0,0,0,FW_NORMAL,
        FALSE,FALSE,FALSE,DEFAULT_CHARSET,0,0,0,DEFAULT_PITCH,L"Segoe UI");
    auto previous=SelectObject(dc,font);
    TEXTMETRIC metrics{};
    GetTextMetrics(dc,&metrics);
    int lineHeight=metrics.tmHeight+metrics.tmExternalLeading;
    DOCINFO info{};
    info.cbSize=sizeof(info);
    info.lpszDocName=response->url.c_str();
    bool ok=lineWidth>0&&lineHeight>0&&marginY+lineHeight<=bottom&&StartDoc(dc,&info)>0;
    if(ok){
        int y=bottom;
        bool pageStarted=false;
        for(size_t start=0;ok&&start<text.size();){
            if(y+lineHeight>bottom){
                if(pageStarted)ok=EndPage(dc)>0;
                if(!ok||StartPage(dc)<=0){ok=false;break;}
                pageStarted=true;
                y=marginY;
            }
            auto end=text.find_first_of(L"\r\n",start);
            if(end==std::wstring::npos)end=text.size();
            int fit=0;
            SIZE extent{};
            GetTextExtentExPoint(dc,text.data()+start,int(end-start),lineWidth,&fit,nullptr,&extent);
            if(end>start){
                fit=std::max(1,fit);
                if(start+fit<end&&IS_LOW_SURROGATE(text[start+fit]))fit=fit>1?fit-1:2;
                ok=TextOut(dc,marginX,y,text.data()+start,fit);
            }
            start+=fit;
            if(start==end&&start<text.size()){
                if(text[start++]==L'\r'&&start<text.size()&&text[start]==L'\n')++start;
            }
            y+=lineHeight;
        }
        if(ok&&EndPage(dc)>0)ok=EndDoc(dc)>0;
        else {AbortDoc(dc);ok=false;}
    }
    SelectObject(dc,previous);
    DeleteObject(font);
    DeleteDC(dc);
    if(!ok)MessageBox(w,L"Could not print the page.",L"Print",MB_ICONWARNING);
}

void pageMenu(HWND w,POINT p){
    const bool networkPage=net::valid(tabs[active].location);
    int cmd=trackPopup(w,p,{
        {40,L"",L""},{0,L"",L""},
        {-1,L"Save Page As...",L"Ctrl+S"},{-1,L"Select All",L"Ctrl+A"},
        {0,L"",L""},{41,L"Take Screenshot",L""},
        {-1,L"Move Section to Mini Window",L"Beta"},{0,L"",L""},
        {46,L"View Page Source",L"Ctrl+U"},{-1,L"Inspect",L"F12"},
        {0,L"",L""},{-1,L"Translate This Page",L""},
        {44,L"Site information and permissions",L""},
        {networkPage?47:-1,L"Clear site cache and reload",L"Ctrl+F5"},
        {networkPage?48:-1,L"Connection details",L""},
        {49,L"Network settings",L""},
        {45,L"Simulate permission requests",L""},
        {42,L"Downloads",L"Ctrl+J"},{43,L"Extensions",L"\u203A"}
    },323);
    if(cmd==40) toggleMark(w);
    if(cmd==41) saveScreenshot(w);
    if(cmd==42) library::show(w,library::Downloads);
    if(cmd==43) manageTools(w,p);
    if(cmd==44) appearance::site(w);
    if(cmd==45) permissions::simulate(w);
    if(cmd==46) viewPageSource(w);
    if(cmd==47&&networkPage)reloadPage(w,true);
    if(cmd==48&&networkPage){
        const auto& tab=tabs[active];
        auto cache=net::cacheSnapshot(tab.cache);
        auto details=std::wstring(net::offline()?L"Offline":L"Online")+L"\nTransport setting   "+networkTransportLabel()+
            L"\nDNS setting   "+networkDnsLabel()+L"\nProxy setting   "+networkProxyLabel()+
            L"\n\nTab cache   "+std::to_wstring(cache.hits)+L" hits / "+std::to_wstring(cache.misses)+L" misses";
        if(auto response=tab.response;response&&response->done){
            if(response->httpStatus)details+=L"\nHTTP status   "+std::to_wstring(response->httpStatus);
            if(!response->title.empty())details+=L"\nLast response   "+response->title;
        }
        MessageBox(w,details.c_str(),L"Connection details",MB_OK|MB_ICONINFORMATION);
    }
    if(cmd==49)openNetworkSettings(w);
}
void linkMenu(HWND w,POINT p,std::wstring url){
    auto label=marks().contains(url)?L"Remove Bookmark":L"Bookmark Link";
    int cmd=trackPopup(w,p,{{1,L"Open Link in New Tab",L""},{0,L"",L""},
        {2,L"Copy Link",L""},{3,label,L""}},230);
    if(cmd==1){
        bool priv=tabs[active].privateMode;
        newTab(w,false,priv);
        navigate(w,std::move(url));
    }else if(cmd==2)copyText(w,std::move(url));
    else if(cmd==3){
        auto& list=marks();
        if(!list.erase(url))list.insert(std::move(url));
        saveMarks(w);
        refresh(w);
    }
}


void showMenu(HWND w){
    POINT p{width-px(4),px(92)};
    ClientToScreen(w,&p);
    int command=trackActions(w,p);
    if(command==13) library::show(w,library::History);
    if(command==14) library::show(w,library::Bookmarks);
    if(command==15) library::show(w,library::Downloads);
    if(command==16) toggleMark(w);
    if(command==1||command==2) newTab(w,command==2);
    if(command==3) closeTab(w,active);
    if(command==5) launchWindow(w,L"--private");
    if(command==17) recentMenu(w,p);
    if(command==18){SetFocus(edit);SendMessage(edit,EM_SETSEL,0,-1);changeMode(w,2);}
    if(command==19) openPage(w,10);
    if(command==20) openPage(w,0);
    if(command==7&&std::none_of(tabs.begin(),tabs.end(),[](const Tab& t){
        return !t.privateMode&&!t.address.empty();
    })) MessageBox(w,L"No non-private addresses to export.",L"Export Data",MB_OK);
    else if(command==6||command==7) transfer(w,command==6);
    if(command==8) openPage(w,2);
    if(command==9) openPage(w,9);
    if(command==10) openPage(w,6);
    if(command==11) MessageBox(w,L"NanoByte 0.01  /  Native Windows preview\nHTTP text preview and downloads",L"About",MB_OK);
    if(command==12) fullscreen(w);
    if(command==4) PostMessage(w,WM_CLOSE,0,0);
}
