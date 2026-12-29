#include "about.h"
#include "../navigation.h"
#include "surface.h"
#include "../storage/lru.h"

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
static auto& iconCache(){
    static LruCache<std::unique_ptr<Gdiplus::Bitmap>> icons(12288,48u<<20);
    return icons;
}
Gdiplus::Bitmap* favicon(std::wstring name){
    using namespace Gdiplus;
    if(name.empty()||name.size()>180||name.find(L'.')==name.npos||
       name.find_first_not_of(L"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-.")!=name.npos) return nullptr;
    if(auto cached=iconCache().find(name))return cached->get();
    std::unique_ptr<Bitmap> cached;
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
    auto cost=cached?32*32*4:0;
    iconCache().put(name,std::move(cached),cost);
    return iconCache().find(name)->get();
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
    int scope=mode;
    if(!mode){
        for(auto [prefix,value]:{std::pair{L"@tabs",2},std::pair{L"@history",1},std::pair{L"@bookmarks",4}}){
            size_t length=wcslen(prefix);
            if(q==prefix||q.starts_with(std::wstring(prefix)+L" ")){
                scope=value;q.erase(0,length+1);break;
            }
        }
    }
    auto match=[&](auto& site){return contains(site.url,q)||contains(site.title,q);};
    bool about=scope==0&&_wcsnicmp(q.c_str(),L"about:",6)==0;
    if(about){
        auto term=q.substr(6);
        for(int i=0;i<int(std::size(pages));++i)
            if(contains(pages[i],term)||contains(pageNames[i],term))
                next.push_back({InternalPage,{pageNames[i],std::wstring(L"about:")+pages[i]},i});
    }else if(scope==0||scope==4){
        for(auto& url:marks()){
            Site item{savedTitle(url),url};
            if(auto site=findSite(url)) item.score=site->score;
            if(match(item)) next.push_back({Saved,item});
        }
    }
    if(!about&&(scope==0||scope==1)){
        for(auto& h:browser().history.rows)
            if(match(h)&&(scope||!marks().contains(h.url))) next.push_back({Visit,h});
    }
    if(scope==0) std::stable_sort(next.begin(),next.end(),[](auto& a,auto& b){return a.site.score>b.site.score;});
    if(scope==2||(!about&&!scope&&!q.empty())){
        std::vector<Result> open;
        for(int i=0;i<count();++i){
            if(i==active||tabs[i].privateMode!=tabs[active].privateMode) continue;
            auto& url=tabs[i].address;
            Site item{url.empty()?L"New Tab":host(url),url};
            if(match(item)) open.push_back({OpenTab,{L"Switch to tab  /  "+item.title,url},i});
        }
        peerTabs(w,open,q);
        next.insert(next.begin(),open.begin(),open.end());
    }
    if(!about&&(scope==0||scope==3)&&!q.empty()){
        next.insert(next.begin(),Result{Search,{q,q}});
        int pos=std::min(7,int(next.size()));
        std::vector<std::wstring> phrases={q};
        for(auto& h:browser().history.rows){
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
    std::erase_if(next,[](auto& r){return r.source!=OpenTab&&suppressed.contains(r.site.url);});
    results.swap(next);
    chosen=-1;
    topRow=0;
    dropdown=!results.empty();
    invalidateResults(w);
}
constexpr int visibleRows=11;
int bottomRow(HWND w){
    RECT r;
    GetClientRect(w,&r);
    int end=topRow, y=px(108);
    while(end<int(results.size())&&end<topRow+visibleRows&&y+heading(end)+results[end].height()<=r.bottom-px(10))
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
    if(item.source==InternalPage){ navigate(w,item.site.url); return; }
    if(item.source==OpenTab){
        if(item.peer) switchPeer(w,item);
        else if(item.tab>=0&&item.tab<count()) activate(w,item.tab);
        return;
    }
    if(index<0&&(q.starts_with(L"@tabs")||q.starts_with(L"@history")||q.starts_with(L"@bookmarks"))) return;
    if(mode==2||item.site.url.empty()) return;
    if(index<0&&mode==0&&item.site.url.starts_with(L"about:")){
        navigate(w,item.site.url);
        return;
    }
    if(index<0) if(auto site=findSite(q)) item.site=*site;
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
    if(item.source==Visit&&!tabs[active].privateMode){
        if(!deleteSite(item.site.url)) return;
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
namespace {
struct ResultFonts {
    HFONT body=nullptr,icon=nullptr;
    LOGFONTW spec{};
    int scale=0;
    void reset(){
        if(icon) DeleteObject(icon);
        if(body) DeleteObject(body);
        body=icon=nullptr;
    }
    void update(){
        if(dpi==scale&&!memcmp(&spec,&typeface.body,sizeof(spec))) return;
        reset();
        scale=dpi;
        spec=typeface.body;
        body=typeface.create();
        auto glyph=spec;
        glyph.lfHeight=-px(14);
        lstrcpynW(glyph.lfFaceName,L"Segoe MDL2 Assets",LF_FACESIZE);
        icon=CreateFontIndirectW(&glyph);
    }
    ~ResultFonts(){reset();}
};
}
void drawResults(HWND w,HDC dc){
    using namespace Gdiplus;
    RECT bounds=resultBounds(w);
    if(IsRectEmpty(&bounds)) return;
    int end=bottomRow(w), height=bounds.bottom-bounds.top;
    int W=bounds.right-bounds.left;
    static Surface buffer;
    static ResultFonts fonts;
    HDC h=buffer.acquire(dc,W,height);
    if(!h) return;
    fonts.update();
    int saved=SaveDC(h);
    SetBkMode(h,TRANSPARENT);
    auto label=[&](std::wstring_view text,HFONT font,ARGB color,int x,int y,int ht,int maxWidth,UINT align=DT_LEFT){
        if(maxWidth<=0) return;
        RECT rect{x,y,x+maxWidth,y+ht};
        SelectObject(h,font);
        SetTextColor(h,RGB(color>>16,color>>8,color));
        DrawTextW(h,text.data(),int(text.size()),&rect,align|DT_NOPREFIX|DT_SINGLELINE|DT_END_ELLIPSIS|DT_VCENTER);
    };
    // Finish vector backgrounds first so GDI can draw all text in one pass.
    wchar_t initials[visibleRows]{};
    {
        Graphics g(h);
        g.Clear(Color(appearance::paint(0xff1c1b22)));
        g.SetSmoothingMode(SmoothingModeAntiAlias);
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
            if(border){ Pen edge(appearance::paint(0xff726497)); g.DrawPath(&edge,&path); }
        };
        box(1,1,W-3,height-3,10,appearance::paint(0xff2e2557),true);
        int y=px(6);
        for(int i=topRow;i<end;++i){
            auto& r=results[i];
            int ht=r.height();
            y+=heading(i);
            if(i==chosen||(chosen<0&&r.source==Search)) box(px(6),y,W-px(12),ht,7,appearance::paint(0xff483d72));
            if(r.source!=InternalPage&&r.source!=Google&&r.source!=Search){
                auto name=host(r.site.url);
                int iy=y+(ht-px(16))/2;
                if(auto image=favicon(name)) g.DrawImage(image,px(15),iy,px(16),px(16));
                else{
                    unsigned hash=0;
                    for(auto c:name) hash=hash*31+c;
                    const ARGB colors[]={appearance::paint(0xff9262de),appearance::paint(0xff2c80b9),appearance::paint(0xffb94574),appearance::paint(0xff287f80),appearance::paint(0xff6859c7)};
                    box(px(15),iy,px(16),px(16),5,colors[hash%5]);
                    initials[i-topRow]=name.empty()?L'?':wchar_t(towupper(name[0]));
                }
            }
            y+=ht;
        }
    }
    int y=px(6);
    for(int i=topRow;i<end;++i){
        auto& r=results[i];
        int ht=r.height(),head=heading(i);
        if(head){
            label(section(i)==2?std::wstring(appearance::provider())+L" suggestions":r.source==InternalPage?L"Browser pages":mode==2?L"Open tabs":mode==1?L"History":L"NanoByte Suggest",
                  fonts.body,appearance::paint(0xffede7ff),px(12),y,head,W-px(24));
            y+=head;
        }
        int x=px(44), room=W-x-px(14);
        if(r.source==Google||r.source==Search){
            bool primary=r.source==Search;
            label(primary?L"\uE721":std::wstring(1,appearance::provider()[0]),primary?fonts.icon:fonts.body,appearance::paint(0xffcbc1e6),px(16),y,ht,px(22));
            label(r.site.title+(primary?std::wstring(L"  —  Search with ")+appearance::provider():L""),primary?ui:fonts.body,
                  primary?appearance::paint(0xfffaf7ff):appearance::paint(0xffc7bcdf),x,y,ht,room);
        }else{
            if(r.source==InternalPage) label(pageIcons[r.tab],fonts.icon,appearance::paint(0xffc7a6ff),px(14),y,ht,px(20),DT_CENTER);
            if(auto initial=initials[i-topRow])
                label({&initial,1},fonts.body,appearance::paint(0xffffffff),px(15),y,ht,px(16),DT_CENTER);
            if(r.source==Saved){
                label(L"\uE735",fonts.icon,appearance::paint(0xffffce66),x,y,ht,px(20));
                x+=px(20); room-=px(20);
            }
            std::wstring_view url=r.site.url;
            if(url.empty()) url=L"about:blank";
            if(url.starts_with(L"https://")) url.remove_prefix(8);
            SIZE size{};
            SelectObject(h,ui);
            GetTextExtentPoint32W(h,r.site.title.data(),int(r.site.title.size()),&size);
            int span=std::min(room*58/100,int(size.cx)+px(4));
            label(r.site.title,ui,appearance::paint(0xfff6f2ff),x,y,ht,span);
            label(L"—",fonts.body,appearance::paint(0xff9f94bd),x+span,y,ht,px(20));
            label(url,fonts.body,appearance::paint(0xff54e3f2),x+span+px(20),y,ht,room-span-px(20));
        }
        y+=ht;
    }
    RestoreDC(h,saved);
    BitBlt(dc,bounds.left,bounds.top,W,height,h,0,0,SRCCOPY);
}
void releaseIcons(){ iconCache().clear(); }
