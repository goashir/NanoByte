#pragma once
enum Source { Saved, Visit, OpenTab, Google };
struct Result {
    Source source;
    Site site;
    int tab=-1;
    int height() const { return px(source==Google?32:49); }
};
std::vector<Result> results;
int chosen=-1, topRow=0;
bool dropdown=false, syncing=false;
void dismiss(HWND w){
    if(dropdown) InvalidateRect(w,nullptr,FALSE);
    dropdown=false;
    chosen=-1;
}
bool contains(const std::wstring& text,const std::wstring& q){
    return q.empty()||FindStringOrdinal(FIND_FROMSTART,text.c_str(),-1,q.c_str(),-1,TRUE)>=0;
}
std::wstring host(std::wstring url){
    auto start=url.find(L"://");
    if(start!=url.npos) url.erase(0,start+3);
    if(url.starts_with(L"www.")) url.erase(0,4);
    return url.substr(0,url.find(L'/'));
}
void suggest(HWND w){
    auto q=inputText();
    if(!q.empty()&&SendMessage(edit,EM_GETSEL,0,0)==MAKELONG(0,int(q.size()))) q.clear();
    results.clear();
    chosen=-1;
    topRow=0;
    auto match=[&](auto& site){return contains(site.url,q)||contains(site.title,q);};
    if(mode==0){
        for(auto& url:marks()){
            Site item{host(url),url};
            for(auto& h:history) if(h.url==url){ item=h; break; }
            if(match(item)) results.push_back({Saved,item});
        }
    }
    if(mode==0||mode==1){
        for(auto& h:history)
            if(match(h)&&(mode||!marks().contains(h.url))) results.push_back({Visit,h});
    }
    if(mode==2){
        for(int i=0;i<count();++i){
            if(i==active||tabs[i].privateMode!=tabs[active].privateMode) continue;
            auto& url=tabs[i].address;
            Site item{url.empty()?L"New Tab":host(url),url};
            if(match(item)) results.push_back({OpenTab,item,i});
        }
    }
    if((mode==0||mode==3)&&!q.empty()){
        int pos=mode==3?0:std::min(3,int(results.size()));
        std::vector<std::wstring> phrases={q};
        for(auto& h:history){
            auto name=host(h.url);
            if(contains(name,q)&&std::find(phrases.begin(),phrases.end(),name)==phrases.end()) phrases.push_back(name);
            if(phrases.size()>=3) break;
        }
        for(auto suffix:{L" news",L" review",L" فارسی",L" قیمت"}) phrases.push_back(q+suffix);
        int limit=mode==3?int(phrases.size()):2;
        for(int i=0;i<limit;++i)
            results.insert(results.begin()+pos+i,Result{Google,{phrases[i],phrases[i]}});
    }
    dropdown=true;
    InvalidateRect(w,nullptr,FALSE);
}
int bottomRow(HWND w){
    RECT r;
    GetClientRect(w,&r);
    int end=topRow, y=px(104);
    while(end<int(results.size())&&end<topRow+8&&y+results[end].height()<=r.bottom-px(10))
        y+=results[end++].height();
    return end;
}
int rowAt(HWND w,int x,int y){
    if(!dropdown||x<px(8)||x>=addressEnd||y<px(100)) return -1;
    int pos=px(100),end=bottomRow(w);
    for(int i=topRow;i<end;i++) if(y<(pos+=results[i].height())) return i;
    return -1;
}
void moveChoice(HWND w,int delta){
    if(!dropdown) suggest(w);
    if(results.empty()) return;
    chosen=chosen<0?(delta>0?0:int(results.size())-1):(chosen+delta+int(results.size()))%int(results.size());
    if(chosen<topRow) topRow=chosen;
    while(topRow<chosen&&chosen>=bottomRow(w)) ++topRow;
    InvalidateRect(w,nullptr,FALSE);
}
void accept(HWND w){
    int index=dropdown?chosen:-1;
    dismiss(w);
    auto q=inputText();
    Result item=index>=0?results[index]:Result{mode==3?Google:Visit,{host(q),q}};
    if(item.source==OpenTab){
        if(item.tab<count()) activate(w,item.tab);
        return;
    }
    if(mode==2||item.site.url.empty()) return;
    if(index<0){
        for(auto& h:history) if(h.url==q){ item.site=h; break; }
    }
    syncing=true;
    SetWindowText(edit,item.site.url.c_str());
    syncing=false;
    SendMessage(edit,EM_SETSEL,0,-1);
    if(item.source!=Google&&mode!=2) remember(item.site);
}
void drawResults(HWND w,HDC dc){
    using namespace Gdiplus;
    int end=bottomRow(w), height=px(10);
    for(int i=topRow;i<end;++i) height+=results[i].height();
    if(results.empty()) height=px(52);
    int W=addressEnd-px(8);
    HDC h=CreateCompatibleDC(dc);
    auto bm=CreateCompatibleBitmap(dc,W,height);
    auto old=SelectObject(h,bm);
    {
        Graphics g(h);
        g.Clear(Color(0xff262235));
        g.SetTextRenderingHint(TextRenderingHintClearTypeGridFit);
        Font title(L"Segoe UI",float(px(14)),FontStyleRegular,UnitPixel);
        Font small(L"Segoe UI",float(px(12)),FontStyleRegular,UnitPixel);
        Font icon(L"Segoe MDL2 Assets",float(px(15)),FontStyleRegular,UnitPixel);
        StringFormat fmt;
        fmt.SetFormatFlags(StringFormatFlagsNoWrap);
        fmt.SetTrimming(StringTrimmingEllipsisCharacter);
        fmt.SetLineAlignment(StringAlignmentCenter);
        auto label=[&](const std::wstring& text,Font& f,ARGB color,int x,int y,int ht){
            SolidBrush brush(color);
            g.DrawString(text.c_str(),-1,&f,RectF(x,y,W-x-px(12),ht),&fmt,&brush);
        };
        int y=px(4);
        if(results.empty()) label(L"No matches",title,0xffb7aecb,px(16),0,height);
        for(int i=topRow;i<end;++i){
            auto& r=results[i];
            int ht=r.height();
            if(i==chosen){
                SolidBrush highlight(0xff4b386e);
                g.FillRectangle(&highlight,px(4),y,W-px(8),ht);
            }
            if(r.source==Google){
                label(L"G",small,0xffaaa0bf,px(19),y,ht);
                label(r.site.title,small,0xffb6aec9,px(46),y,ht);
            }else{
                label(r.source==Saved?L"\uE735":r.source==Visit?L"\uE81C":L"\uE8B1",icon,
                    r.source==Saved?0xffffce66:0xffbaa2eb,px(16),y,ht);
                label(r.site.title,title,0xfff1ecff,px(46),y+px(3),px(22));
                label(r.site.url.empty()?L"about:blank":r.site.url,small,0xffb4a1db,px(46),y+px(24),px(20));
            }
            y+=ht;
        }
        Pen edge(0xff54476d);
        g.DrawRectangle(&edge,0,0,W-1,height-1);
    }
    BitBlt(dc,px(8),px(96),W,height,h,0,0,SRCCOPY);
    SelectObject(h,old);
    DeleteObject(bm);
    DeleteDC(h);
}
