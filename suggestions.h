#pragma once
enum Source { Saved, Visit, OpenTab, Google, Search };
struct Result {
    Source source;
    Site site;
    int tab=-1;
    int height() const { return px(source==Google?32:34); }
};
std::vector<Result> results;
int chosen=-1, topRow=0;
bool dropdown=false, syncing=false;
RECT lastResults{};
void invalidateResults(HWND w);
void dismiss(HWND w){
    if(!dropdown) return;
    dropdown=false;
    chosen=-1;
    invalidateResults(w);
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
#include <memory>
std::map<std::wstring,std::unique_ptr<Gdiplus::Bitmap>> favicons;
Gdiplus::Bitmap* favicon(std::wstring name){
    using namespace Gdiplus;
    if(name.empty()||name.size()>180||name.find(L'.')==name.npos||
       name.find_first_not_of(L"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-.")!=name.npos) return nullptr;
    if(auto it=favicons.find(name);it!=favicons.end()) return it->second.get();
    if(favicons.size()>=128) favicons.clear();
    auto& cached=favicons[name];
    for(auto ext:{L".png",L".ico"}){
        auto path=markFile().parent_path()/L"favicons"/(name+ext);
        std::error_code ec;
        if(std::filesystem::file_size(path,ec)>512*1024||ec) continue;
        Bitmap image(path.c_str());
        if(image.GetLastStatus()!=Ok||!image.GetWidth()||image.GetWidth()>1024||image.GetHeight()>1024) continue;
        cached=std::make_unique<Bitmap>(32,32,PixelFormat32bppPARGB);
        Graphics g(cached.get());
        g.SetInterpolationMode(InterpolationModeHighQualityBicubic);
        g.DrawImage(&image,0,0,32,32);
        break;
    }
    return cached.get();
}
int section(int i){
    if(results[i].source==Search) return 0;
    return results[i].source==Google?2:1;
}
int heading(int i){
    return section(i)&&(i==topRow||section(i)!=section(i-1))?px(23):0;
}
std::set<std::wstring> suppressed;
void suggest(HWND w){
    auto q=inputText();
    if(!q.empty()&&SendMessage(edit,EM_GETSEL,0,0)==MAKELONG(0,int(q.size()))) q.clear();
    std::vector<Result> next;
    auto match=[&](auto& site){return contains(site.url,q)||contains(site.title,q);};
    if(mode==0){
        for(auto& url:marks()){
            Site item{host(url),url};
            for(auto& h:history) if(h.url==url){ item=h; break; }
            if(match(item)) next.push_back({Saved,item});
        }
    }
    if(mode==0||mode==1){
        for(auto& h:history)
            if(match(h)&&(mode||!marks().contains(h.url))) next.push_back({Visit,h});
    }
    if(mode==2){
        for(int i=0;i<count();++i){
            if(i==active||tabs[i].privateMode!=tabs[active].privateMode) continue;
            auto& url=tabs[i].address;
            Site item{url.empty()?L"New Tab":host(url),url};
            if(match(item)) next.push_back({OpenTab,item,i});
        }
    }
    if((mode==0||mode==3)&&!q.empty()){
        next.insert(next.begin(),Result{Search,{q,q}});
        int pos=std::min(7,int(next.size()));
        std::vector<std::wstring> phrases={q};
        for(auto& h:history){
            auto name=host(h.url);
            if(contains(name,q)&&std::find(phrases.begin(),phrases.end(),name)==phrases.end()) phrases.push_back(name);
            if(phrases.size()>=3) break;
        }
        for(auto suffix:{L" news",L" review",L" فارسی",L" قیمت"}) phrases.push_back(q+suffix);
        int limit=mode==3?int(phrases.size()):4;
        for(int i=1;i<limit;++i)
            next.insert(next.begin()+pos+i-1,Result{Google,{phrases[i],phrases[i]}});
    }
    // Publish only the completed list, keeping the previous frame visible during filtering.
    std::erase_if(next,[](auto& r){return suppressed.contains(r.site.url);});
    results.swap(next);
    chosen=-1;
    topRow=0;
    dropdown=!results.empty();
    invalidateResults(w);
}
int bottomRow(HWND w){
    RECT r;
    GetClientRect(w,&r);
    int end=topRow, y=px(108);
    while(end<int(results.size())&&end<topRow+10&&y+heading(end)+results[end].height()<=r.bottom-px(10))
        { y+=heading(end)+results[end].height(); ++end; }
    return end;
}
RECT resultBounds(HWND w){
    if(!header||!dropdown) return {};
    int end=bottomRow(w), height=px(12);
    if(end<=topRow) return {};
    for(int i=topRow;i<end;++i) height+=heading(i)+results[i].height();
    return {px(8),px(96),addressEnd,px(96)+height};
}
void invalidateResults(HWND w){
    RECT next=resultBounds(w),dirty{};
    if(UnionRect(&dirty,&lastResults,&next)) InvalidateRect(w,&dirty,FALSE);
}
int rowAt(HWND w,int x,int y){
    if(!dropdown||x<px(8)||x>=addressEnd||y<px(100)) return -1;
    int pos=px(102),end=bottomRow(w);
    for(int i=topRow;i<end;++i){
        pos+=heading(i);
        if(y<pos) return -1;
        if(y<(pos+=results[i].height())) return i;
    }
    return -1;
}
void moveChoice(HWND w,int delta){
    if(!dropdown) suggest(w);
    if(results.empty()) return;
    chosen=chosen<0?(delta>0?0:int(results.size())-1):(chosen+delta+int(results.size()))%int(results.size());
    if(chosen<topRow) topRow=chosen;
    while(topRow<chosen&&chosen>=bottomRow(w)) ++topRow;
    invalidateResults(w);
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
    if(index<0&&mode==0&&item.site.url.starts_with(L"about:")){
        navigate(w,item.site.url);
        return;
    }
    if(index<0){
        for(auto& h:history) if(h.url==q){ item.site=h; break; }
    }
    auto url=item.site.url;
    bool search=item.source==Search||item.source==Google||
        (index<0&&!url.starts_with(L"about:")&&pageKind()==PageKind::Home);
    if(search) url=searchUrl(url);
    if(!url.starts_with(L"about:")) remember({search?q:item.site.title,url});
    navigate(w,url);
}
void removeSuggestion(HWND w){
    if(!dropdown||chosen<0||chosen>=int(results.size())) return;
    auto item=results[chosen];
    if(item.source==Visit&&!tabs[active].privateMode&&db){
        sqlite3_stmt* st=nullptr;
        if(!sqlite3_prepare_v2(db,"DELETE FROM sites WHERE url=?",-1,&st,nullptr)){
            sqlite3_bind_text16(st,1,item.site.url.c_str(),-1,nullptr);
            sqlite3_step(st); sqlite3_finalize(st);
            reloadHistory();
        }
    }else suppressed.insert(item.site.url);
    results.erase(results.begin()+chosen);
    dropdown=!results.empty();
    chosen=std::min(chosen,int(results.size())-1);
    topRow=std::min(topRow,std::max(0,chosen));
    invalidateResults(w);
}
void completeInput(){
    if(mode==2||mode==3||syncing) return;
    auto q=inputText();
    if(q.empty()||SendMessage(edit,EM_GETSEL,0,0)!=MAKELONG(q.size(),q.size())) return;
    for(auto& r:results){
        if(r.source!=Visit&&r.source!=Saved) continue;
        auto url=r.site.url;
        for(auto prefix:{L"https://",L"http://",L"www."}){
            if(url.size()>q.size()&&!_wcsnicmp(url.c_str(),q.c_str(),q.size())) break;
            if(url.starts_with(prefix)) url.erase(0,wcslen(prefix));
        }
        if(url.size()<=q.size()||_wcsnicmp(url.c_str(),q.c_str(),q.size())) continue;
        syncing=true;
        auto suffix=url.substr(q.size());
        SendMessage(edit,EM_REPLACESEL,TRUE,(LPARAM)suffix.c_str());
        SendMessage(edit,EM_SETSEL,q.size(),-1);
        syncing=false;
        return;
    }
}
void drawResults(HWND w,HDC dc){
    using namespace Gdiplus;
    RECT bounds=resultBounds(w);
    if(IsRectEmpty(&bounds)) return;
    int end=bottomRow(w), height=bounds.bottom-bounds.top;
    int W=bounds.right-bounds.left;
    HDC h=CreateCompatibleDC(dc);
    auto bm=CreateCompatibleBitmap(dc,W,height);
    auto old=SelectObject(h,bm);
    {
        Graphics g(h);
        g.Clear(Color(0xff1c1b22));
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        g.SetTextRenderingHint(TextRenderingHintClearTypeGridFit);
        auto box=[&](int x,int y,int width,int ht,int r,ARGB color,bool border=false){
            GraphicsPath path;
            int d=px(r*2);
            path.AddArc(x,y,d,d,180.f,90.f);
            path.AddArc(x+width-d,y,d,d,270.f,90.f);
            path.AddArc(x+width-d,y+ht-d,d,d,0.f,90.f);
            path.AddArc(x,y+ht-d,d,d,90.f,90.f);
            path.CloseFigure();
            SolidBrush bg(color);
            g.FillPath(&bg,&path);
            if(border){ Pen edge(0xff726497); g.DrawPath(&edge,&path); }
        };
        box(1,1,W-3,height-3,10,0xff2e2557,true);
        Font title(typeface.body.lfFaceName,float(typeface.bodyPx+px(2)),FontStyleRegular,UnitPixel);
        Font small(typeface.body.lfFaceName,float(typeface.bodyPx),FontStyleRegular,UnitPixel);
        Font icon(L"Segoe MDL2 Assets",float(px(14)),FontStyleRegular,UnitPixel);
        StringFormat fmt;
        fmt.SetFormatFlags(StringFormatFlagsNoWrap);
        fmt.SetTrimming(StringTrimmingEllipsisCharacter);
        fmt.SetLineAlignment(StringAlignmentCenter);
        auto label=[&](const std::wstring& text,Font& f,ARGB color,int x,int y,int ht,int maxWidth){
            if(maxWidth<=0) return;
            SolidBrush brush(color);
            g.DrawString(text.c_str(),-1,&f,RectF(x,y,maxWidth,ht),&fmt,&brush);
        };
        int y=px(6);
        for(int i=topRow;i<end;++i){
            auto& r=results[i];
            int ht=r.height(),head=heading(i);
            if(head){
                label(section(i)==2?std::wstring(engines[engine])+L" suggestions":mode==2?L"Open tabs":mode==1?L"History":L"Browser Suggest",
                      small,0xffede7ff,px(12),y,head,W-px(24));
                y+=head;
            }
            if(i==chosen||(chosen<0&&r.source==Search)) box(px(6),y,W-px(12),ht,7,0xff483d72);
            int x=px(44), room=W-x-px(14);
            if(r.source==Google||r.source==Search){
                bool primary=r.source==Search;
                label(primary?L"\uE721":std::wstring(1,engines[engine][0]),primary?icon:small,0xffcbc1e6,px(16),y,ht,px(22));
                label(r.site.title+(primary?std::wstring(L"  —  Search with ")+engines[engine]:L""),primary?title:small,
                      primary?0xfffaf7ff:0xffc7bcdf,x,y,ht,room);
            }else{
                auto name=host(r.site.url);
                int iy=y+(ht-px(16))/2;
                if(auto image=favicon(name)) g.DrawImage(image,px(15),iy,px(16),px(16));
                else{
                    unsigned hash=0;
                    for(auto c:name) hash=hash*31+c;
                    constexpr ARGB colors[]={0xff9262de,0xff2c80b9,0xffb94574,0xff287f80,0xff6859c7};
                    box(px(15),iy,px(16),px(16),5,colors[hash%5]);
                    std::wstring initial(1,name.empty()?L'?':wchar_t(towupper(name[0])));
                    fmt.SetAlignment(StringAlignmentCenter);
                    label(initial,small,0xffffffff,px(15),iy,px(16),px(16));
                    fmt.SetAlignment(StringAlignmentNear);
                }
                if(r.source==Saved){
                    label(L"\uE735",icon,0xffffce66,x,y,ht,px(20));
                    x+=px(20); room-=px(20);
                }
                auto url=r.site.url.empty()?std::wstring(L"about:blank"):r.site.url;
                if(url.starts_with(L"https://")) url.erase(0,8);
                RectF bounds;
                g.MeasureString(r.site.title.c_str(),-1,&title,PointF(0,0),&bounds);
                int span=std::min(room*58/100,int(bounds.Width)+px(4));
                label(r.site.title,title,0xfff6f2ff,x,y,ht,span);
                label(L"—",small,0xff9f94bd,x+span,y,ht,px(20));
                label(url,small,0xff54e3f2,x+span+px(20),y,ht,room-span-px(20));
            }
            y+=ht;
        }
    }
    BitBlt(dc,bounds.left,bounds.top,W,height,h,0,0,SRCCOPY);
    SelectObject(h,old);
    DeleteObject(bm);
    DeleteDC(h);
}
