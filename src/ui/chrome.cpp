#include "permissions.h"
#include "../storage/lru.h"
#include "../engine/network.h"
#include "about.h"
#include "controls.h"
#include "surface.h"
#include "../drag.h"
#include "../navigation.h"

namespace {
auto& fonts(){
    // GDI+ owns native allocations. Charge a conservative 32 KiB per face/size.
    static LruCache<std::unique_ptr<Gdiplus::Font>> cache(1024,32u<<20);
    return cache;
}
Gdiplus::Font& fontFor(LPCWSTR face,float size,int style,Gdiplus::Unit unit){
    auto key=std::wstring(face)+L"/"+std::to_wstring(size)+L"/"+std::to_wstring(style);
    if(auto found=fonts().find(key))return **found;
    fonts().put(key,std::make_unique<Gdiplus::Font>(face,size,style,unit),32768);
    return **fonts().find(key);
}
}
void releaseChromeFonts(){fonts().clear();}

// All geometry below uses device-independent pixels.
static void drawChromeRegion(HDC dc,HWND window,HDC target){
    using namespace Gdiplus;
    Graphics g(dc);
    float scale=dpi/96.f, W=width/scale, end=addressEnd/scale;
    g.ScaleTransform(scale,scale);
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.SetTextRenderingHint(TextRenderingHintClearTypeGridFit);
    RECT stripRect{0,0,width,px(46)}, toolsRect{0,px(46),width,px(96)};
    auto pill=[&](float x,float y,float w,float h,float r,ARGB color,ARGB edge=0){
        GraphicsPath p;
        float d=2*r;
        p.AddArc(x,y,d,d,180,90);
        p.AddArc(x+w-d,y,d,d,270,90);
        p.AddArc(x+w-d,y+h-d,d,d,0,90);
        p.AddArc(x,y+h-d,d,d,90,90);
        p.CloseFigure();
        SolidBrush b(color);
        g.FillPath(&b,&p);
        if(edge){ Pen pen(Color(edge),1.2f); g.DrawPath(&pen,&p); }
    };
    const ARGB ink=appearance::paint(0xffded8ed), muted=appearance::paint(0xff948da8), lavender=appearance::paint(0xffc7a6ff);
    Pen pen(Color(ink),1.55f);
    pen.SetLineCap(LineCapRound,LineCapRound,DashCapRound);
    auto line=[&](float x,float y,float a,float b){g.DrawLine(&pen,x,y,a,b);};
    auto cross=[&](float x,float y,float r){
        line(x-r,y-r,x+r,y+r); line(x+r,y-r,x-r,y+r);
    };
    Strip s;
    auto& title=fontFor(typeface.body.lfFaceName,typeface.bodyPx/scale,FontStyleRegular,UnitPixel);
    StringFormat format;
    format.SetLineAlignment(StringAlignmentCenter);
    format.SetFormatFlags(StringFormatFlagsNoWrap);
    format.SetTrimming(StringTrimmingEllipsisCharacter);
    bool moving=drag::state.moving&&!drag::state.outside;
    int floating=moving?drag::state.target-first:-1;
    if(RectVisible(target,&stripRect)){
        LinearGradientBrush sky(PointF(0,0),PointF(W,0),Color(appearance::paint(0xff211833)),Color(appearance::paint(0xff15131f)));
        g.FillRectangle(&sky,0.f,0.f,W,46.f);
        for(int pass=0;pass<s.visible+(moving?1:0);++pass){
            if(pass==floating) continue;
            bool lifted=pass==s.visible;
            int j=lifted?floating:pass;
            if(j<0||j>=s.visible) continue;
            int i=drag::preview(s.index(j));
            if(i<0||i>=count()) continue;
            int id=tabBase+3*i;
            auto pos=position(s,j);
            float x=pos.left/scale, w=pos.size/scale-4;
            if(lifted){
                pill(x,6,w,34,10,appearance::paint(0xff392856));
                x=std::clamp((drag::state.point.x-drag::state.offset)/scale,s.left/scale,(s.right-s.step)/scale);
            }
            RECT bounds{LONG(x*scale)-px(3),0,LONG((x+w+5)*scale),px(46)};
            if(!RectVisible(target,&bounds)) continue;
            bool selected=tabs[i].selected||lifted||(drag::state.moving?drag::state.index==i:i==active), hot=hover>=id&&hover<=id+2;
            if(selected||hot)
                pill(x,6,w,34,10,lifted?appearance::paint(0xff654497):selected?appearance::paint(0xff493472):appearance::paint(0xff312944),selected?appearance::paint(0xff8962cd):0);
            else {pen.SetColor(appearance::paint(0xff494057)); line(x+w+2,15,x+w+2,31);}
            float inset=32;
            if(tabs[i].sleeping||tabs[i].pinned){
                auto& icon=fontFor(L"Segoe MDL2 Assets",14.f,FontStyleRegular,UnitPixel);
                SolidBrush color(lavender);
                g.DrawString(tabs[i].sleeping?L"\uE708":L"\uE718",-1,&icon,RectF(x+9,6,24,34),&format,&color);
            }else if(auto& load=tabs[i].load;load){
                Pen track(Color(0x555f93fd),2.f);
                Pen spin(Color(tabs[i].privateMode?appearance::paint(0xff62ebcb):appearance::paint(0xffcbacff)),2.f);
                spin.SetLineCap(LineCapRound,LineCapRound,DashCapRound);
                g.DrawEllipse(&track,x+12.f,16.f,14.f,14.f);
                float angle=animations?load.fraction*720.f-90.f:-90.f;
                g.DrawArc(&spin,x+12.f,16.f,14.f,14.f,angle,animations?110.f+100.f*load.fraction:180.f);
            }else if(auto& p=tabs[i].response;p&&p->icon.size()==web::iconSide*web::iconSide){
                Bitmap icon(web::iconSide,web::iconSide,web::iconSide*4,PixelFormat32bppPARGB,(BYTE*)p->icon.data());
                g.DrawImage(&icon,x+11.f,15.f,16.f,16.f);
            }else if(int pageId=aboutIndex(tabs[i].location);pageId>=0){
                auto& icon=fontFor(L"Segoe MDL2 Assets",15.f,FontStyleRegular,UnitPixel);
                SolidBrush color(lavender);
                g.DrawString(pageIcons[pageId],-1,&icon,RectF(x+9,6,24,34),&format,&color);
            }else{
                float cx=x+19;
                LinearGradientBrush globe(PointF(cx-6,16),PointF(cx+6,30),Color(appearance::paint(0xffe6c6ff)),Color(tabs[i].privateMode?appearance::paint(0xff00c8ac):appearance::paint(0xff8653ff)));
                g.FillEllipse(&globe,cx-7,16.f,14.f,14.f);
                pen.SetColor(appearance::paint(0xfff0deff));
                auto state=g.Save();
                g.TranslateTransform(cx,23);
                g.RotateTransform(-26);
                g.DrawArc(&pen,-10.f,-3.f,20.f,6.f,-25.f,230.f);
                g.Restore(state);

            }
            SolidBrush text(selected?appearance::paint(0xffffffff):appearance::paint(0xffc5bcd7));
            auto& tab=tabs[i];
            bool detaching=drag::state.moving&&drag::state.outside&&drag::state.index==i;
            LPCWSTR label=detaching?(count()>1?L"New Window":L"Move Window"):liveTitles&&!tab.address.empty()?tab.address.c_str():tab.privateMode?L"Private":L"New Tab";
            if(!detaching&&tab.response&&tab.response->document&&!tab.response->document->title.empty()&&
               (!liveTitles||tab.address==tab.location))label=tab.response->document->title.c_str();
            std::wstring grouped;
            if(!tab.group.empty()){
                grouped=tab.collapsed?L"\u25B8 "+tab.group+L" ("+std::to_wstring(std::count_if(tabs.begin(),tabs.end(),[&](auto& t){return t.sameGroup(tab); }))+L")":tab.group+L"  /  "+label;
                label=grouped.c_str();
                pill(x+8,37,w-16,3,1,colors[tab.color]);
            }
            if(!tab.location.empty()&&std::any_of(tabs.begin(),tabs.begin()+i,[&](auto& other){
                return other.privateMode==tab.privateMode&&other.location==tab.location;
            })){
                grouped=L"\u2261  "+std::wstring(label);
                label=grouped.c_str();
            }
            float reserved=tab.showSound?55:30;
            if(w-inset-reserved>25) g.DrawString(label,-1,&title,RectF(x+inset,6,w-inset-reserved,34),&format,&text);
            if(tab.showSound){
                float a=x+w-39;
                if(hover==id+2) pill(a-10,13,20,20,6,0x33ffffff);
                pen.SetColor(appearance::paint(0xffb0a9be));
                pen.SetWidth(1.35f);
                PointF speaker[]={{a-7,21},{a-4,21},{a,17},{a,29},{a-4,25},{a-7,25}};
                g.DrawPolygon(&pen,speaker,6);
                if(tab.muted) line(a-7,16,a+7,30);
                else {
                    g.DrawArc(&pen,a-3,19.f,7.f,8.f,-50.f,100.f);
                    g.DrawArc(&pen,a-5,16.f,12.f,14.f,-48.f,96.f);
                }
                pen.SetWidth(1.55f);
            }
            float close=x+w-16;
            if(hover==id+1) pill(close-10,13,20,20,6,0x33ffffff);
            pen.SetColor(selected?ink:muted);
            cross(close,23,3.6f);
        }
        if(s.overflow){
            for(int dir:{-1,1}){
                float x=dir<0?s.left/scale-14:s.right/scale+14;
                if(hover==(dir<0?prev:nextTab)) pill(x-12,9,24,28,8,0x22ffffff);
                pen.SetColor((dir<0?first>0:first+s.visible<displayed())?ink:muted);
                line(x+dir*2,23,x-dir*2,18);
                line(x+dir*2,23,x-dir*2,28);
            }
        }
        float plus=plusX(s)/scale+16;
        if(hover==add) pill(plus-15,8,30,30,9,0x25ffffff);
        pen.SetColor(ink);
        line(plus-6,23,plus+6,23); line(plus,17,plus,29);
        if(hover>=0&&hover<3) pill(W-46*(hover+1)+2,4,42,37,8,hover?0x22ffffff:appearance::paint(0xffc53651));
        pen.SetWidth(1.25f);
        cross(W-23,23,5);
        line(W-120,23,W-110,23);
        if(full||IsZoomed(window)){
            g.DrawRectangle(&pen,W-75,20.f,9.f,9.f);
            line(W-72,17,W-63,17); line(W-63,17,W-63,26);
        }else g.DrawRectangle(&pen,W-74,18.f,10.f,10.f);

    }
    if(!RectVisible(target,&toolsRect)) return;
    SolidBrush toolbar(appearance::paint(0xff282339));
    g.FillRectangle(&toolbar,0.f,46.f,W,50.f);
    pen.SetColor(appearance::paint(0xff443956)); line(0,95,W,95);
    pen.SetWidth(1.65f);
    if(hover>=back&&hover<=reload) pill(end+6+(hover-back)*34,55,32,32,9,0x22ffffff);
    pen.SetColor(muted);
    for(int dir:{-1,1}){
        float x=end+39+dir*17;
        line(x-6,71,x+6,71);
        line(x+dir*6,71,x,65); line(x+dir*6,71,x,77);
    }
    const float reloadX=end+90;
    pen.SetColor(lavender);
    g.DrawArc(&pen,reloadX-7,64.f,14.f,14.f,15.f,313.f);
    line(reloadX+6,62,reloadX+6,67.5f);
    line(reloadX+6,67.5f,reloadX+0.5f,67.5f);
    bool focus=GetFocus()==edit;
    if(focus) pill(6,51,end-4,40,14,0x338f61ff);
    pill(8,53,end-8,36,12,appearance::paint(0xff191625),focus?appearance::paint(0xffb58aff):appearance::paint(0xff524663));
    pen.SetColor(lavender);
    if(mode){
        pill(13,57,79,28,8,hover==selector?appearance::paint(0xff634797):appearance::paint(0xff483472));
        SolidBrush fg(appearance::paint(0xffefe6ff));
        g.DrawString(mode==3?(engine==2?L"DDG":appearance::provider()):modes[mode],-1,&title,RectF(21,57,55,28),&format,&fg);
        line(77,70,80,73); line(80,73,83,70);
    }else if(icons.left>20){
        if(hover==selector) pill(12,57,29,28,8,0x22ffffff);
        g.DrawEllipse(&pen,21.f,64.f,11.f,11.f);
        line(31,74,36,79);
    }
    if(permissions::indicated()){
        bool waiting=permissions::pending();
        pill(44,57,30,28,8,appearance::paint(hover==permissions::button?0xff7350ac:0xff46346e));
        auto& symbol=fontFor(L"Segoe MDL2 Assets",15.f,FontStyleRegular,UnitPixel);
        SolidBrush fg(appearance::paint(0xffeadfff));
        StringFormat centered;
        centered.SetAlignment(StringAlignmentCenter);
        centered.SetLineAlignment(StringAlignmentCenter);
        g.DrawString(permissions::glyph(),-1,&symbol,RectF(44,57,30,28),&centered,&fg);
        if(waiting){
            SolidBrush dot(0xffffb95b);
            g.FillEllipse(&dot,67.f,57.f,6.f,6.f);
        }
    }
    auto actionIcon=[&](int id,float x){
        if(id<0) return;
        if(hover==id) pill(x-12,58,24,26,7,0x24ffffff);
        pen.SetWidth(1.4f);
        pen.SetColor(ink);
        if(id==goAction){
            line(x-7,71,x+6,71);
            line(x+1,66,x+6,71); line(x+1,76,x+6,71);
        }else if(id==globeAction){
            pen.SetColor(appearance::paint(0xff3df2bd));
            pen.SetWidth(1.2f);
            g.DrawEllipse(&pen,x-7,64.f,14.f,14.f);
            g.DrawEllipse(&pen,x-3.2f,64.f,6.4f,14.f);
            line(x-7,71,x+7,71);
        }else if(id==installAction){
            line(x-4,65,x-7,65); line(x+4,65,x+7,65);
            line(x-7,65,x-7,77); line(x+7,65,x+7,77);
            line(x-7,77,x+7,77); line(x-7,74,x+7,74);
            line(x,63,x,71); line(x-3,68,x,71); line(x+3,68,x,71);
        }else{
            PointF points[10];
            for(int k=0;k<10;++k){
                float a=k*0.62831853f, r=k%2?4.f:7.7f;
                points[k]={x+r*std::sin(a),71-r*std::cos(a)};
            }
            if(icons.saved){
                SolidBrush gold(appearance::paint(0xffffce66));
                g.FillPolygon(&gold,points,10);
            }else g.DrawPolygon(&pen,points,10);
        }
    };
    actionIcon(icons.primary,end-17);
    actionIcon(icons.secondary,end-icons.actionOffset);
    if(icons.zoomWidth){
        float right=end-icons.zoomRight, left=right-icons.zoomWidth;
        pill(left,59,icons.zoomWidth,24,8,hover==zoomBadge?appearance::paint(0xff594481):appearance::paint(0xff403461));
        if(zoomExpanded){
            pen.SetColor(ink);
            pen.SetWidth(1.5f);
            for(int dir:{-1,1}){
                float x=dir<0?left+12:right-12;
                if(hover==(dir<0?zoomLess:zoomMore)) pill(x-10,61,20,20,6,0x33ffffff);
                line(x-4,71,x+4,71);
                if(dir>0) line(x,67,x,75);
            }
        }
        auto& number=fontFor(typeface.body.lfFaceName,typeface.bodyPx/scale,FontStyleBold,UnitPixel);
        SolidBrush fg(appearance::paint(0xfff0eaff));
        auto label=std::to_wstring(tabs[active].zoom)+L"%";
        format.SetAlignment(StringAlignmentCenter);
        g.DrawString(label.c_str(),-1,&number,RectF((left+right)/2-25,59,50,24),&format,&fg);
    }
    pen.SetWidth(1.65f);
    if(overflow){
        if(hover==36) pill(W-logWidth()-92,55,32,32,9,0x22ffffff);
        for(float x:{W-logWidth()-80,W-logWidth()-74}){line(x-2,66,x+3,71);line(x+3,71,x-2,76);}
    }
    if(shown){
        auto& symbols=fontFor(L"Segoe MDL2 Assets",16.f,FontStyleRegular,UnitPixel);
        format.SetAlignment(StringAlignmentCenter);
        for(int i=0;i<shown;i++){
            int index=int(std::find(order.begin(),order.end(),buttons[i])-order.begin());
            float x=W-toolOffset(i)+toolDrag::shift(index,true)/scale;
            if(toolDrag::lifted(index,true)){
                pill(x-15,56,30,30,8,0x33100c19);
                continue;
            }
            if(hover==toolBase+i||(movingTool>=0&&dropTool>=0&&order[dropTool]==buttons[i])) pill(x-16,55,32,32,9,0x22ffffff);
            SolidBrush fg(buttons[i]==1?appearance::paint(0xff85dec4):ink);
            g.DrawString(glyphs[buttons[i]],-1,&symbols,RectF(x-16,55,32,32),&format,&fg);
        }
        if(movingTool>=0&&toolDrag::lifted(movingTool,true)){
            auto it=std::find(buttons.begin(),buttons.end(),order[movingTool]);
            float x=W-toolOffset(int(it-buttons.begin()))+toolDrag::delta(true)/scale;
            x=std::clamp(x,end+114,W-logWidth()-55);
            float rise=4*toolDrag::lift;
            pill(x-18,54,36,36,10,0x77000000);
            pill(x-18,53-rise,36,36,10,appearance::paint(0xff594483),lavender);
            SolidBrush fg(appearance::paint(0xffffffff));
            g.DrawString(glyphs[order[movingTool]],-1,&symbols,RectF(x-16,55-rise,32,32),&format,&fg);
        }
        pen.SetColor(appearance::paint(0xff51475f)); line(W-logWidth()-51,62,W-logWidth()-51,80);
    }
    if(logWidth()){
        if(hover==38)pill(W-157,54,108,34,8,0x22ffffff);
        auto stats=net::cacheSnapshot(tabs[active].cache);
        auto& small=fontFor(typeface.body.lfFaceName,11.f,FontStyleRegular,UnitPixel);
        format.SetAlignment(StringAlignmentCenter);
        for(int i=0;i<2;++i){
            auto label=(i?L"Cache Miss  ":L"Cache Hit  ")+std::to_wstring(i?stats.misses:stats.hits);
            SolidBrush color(appearance::paint(i?0xffffbd89:0xff85dec4));
            g.DrawString(label.c_str(),-1,&small,RectF(W-157,55.f+16*i,108,16),&format,&color);
        }
    }
    if(hover==menu) pill(W-43,55,32,32,9,0x22ffffff);
    pen.SetColor(ink);
    for(int y:{66,71,76}) line(W-34,y,W-20,y);
    if(auto& load=tabs[active].load;load&&end>8){
        LinearGradientBrush bar(PointF(8,0),PointF(end,0),Color(appearance::paint(0xffac78ff)),Color(appearance::paint(0xff63e9dc)));
        g.FillRectangle(&bar,8.f,93.f,(end-8)*load.fraction,2.f);
    }
}

void drawChrome(HDC dc,HWND w){
    drawChromeRegion(dc,w,dc);
}
void paintHeader(HWND w,HDC dc){
    static Surface headerBuffer;
    auto h=headerBuffer.acquire(dc,width,px(96));
    if(!h){ drawChrome(dc,w); return; }
    drawChromeRegion(h,w,dc);
    BitBlt(dc,0,0,width,px(96),h,0,0,SRCCOPY);
}

// Index every few wrapped lines using the same font and wrapping flags as
// painting. Keep character offsets per tab and share the viewport bitmap.
static void drawPreview(HWND w,HDC dc,net::Page& page){
    RECT client;GetClientRect(w,&client);
    int top=header?px(bookmarksBar?128:96):0;
    IntersectClipRect(dc,0,top,width,client.bottom);
    SetBkMode(dc,TRANSPARENT);
    SelectObject(dc,ui);
    auto& view=tabs[active].viewport;
    constexpr UINT format=DT_NOPREFIX|DT_WORDBREAK|DT_EDITCONTROL;
    if(view.measuredWidth!=width||view.measuredDpi!=dpi){
        view.blocks.clear();
        view.textHeight=0;
        TEXTMETRIC metrics{};
        GetTextMetrics(dc,&metrics);
        int saved=SaveDC(dc);
        IntersectClipRect(dc,0,0,0,0);
        const int length=int(page.body.size());
        for(int first=0;first<length;){
            RECT block{0,0,width-2*px(26),metrics.tmHeight*8};
            DRAWTEXTPARAMS params{};
            params.cbSize=sizeof(params);
            int height=DrawTextEx(dc,page.body.data()+first,length-first,&block,format,&params);
            if(height<=0||!params.uiLengthDrawn||params.uiLengthDrawn>UINT(length-first)){
                view.blocks.clear();
                RECT measured{0,0,width-2*px(26),0};
                DrawText(dc,page.body.c_str(),-1,&measured,format|DT_CALCRECT);
                view.textHeight=measured.bottom;
                break;
            }
            view.blocks.push_back({view.textHeight,first});
            view.textHeight+=height;
            first+=params.uiLengthDrawn;
        }
        RestoreDC(dc,saved);
        view.measuredWidth=width;
        view.measuredDpi=dpi;
    }
    int start=(full?0:top)+px(20);
    view.limit=std::max(0,start+px(38)+view.textHeight+px(30)-int(client.bottom));
    view.offset=std::min(view.offset,view.limit);
    RECT area{px(26),start-view.offset,width-px(26),client.bottom};
    SetTextColor(dc,appearance::color(RGB(199,166,255)));
    if(area.top+px(38)>top){
        auto title=page.title+L"    "+page.url;
        DrawText(dc,title.c_str(),-1,&area,DT_NOPREFIX|DT_SINGLELINE|DT_END_ELLIPSIS);
    }
    area.top+=px(38);
    area.bottom=area.top+view.textHeight+px(10);
    SetTextColor(dc,appearance::color(RGB(228,225,238)));
    if(view.blocks.empty()){
        DrawText(dc,page.body.c_str(),-1,&area,format);
        return;
    }
    RECT clip{};
    if(GetClipBox(dc,&clip)==NULLREGION)return;
    auto after=[&](int y){
        return std::upper_bound(view.blocks.begin(),view.blocks.end(),y-area.top,
                                [](int line,const auto& block){return line<block.top;});
    };
    auto begin=after(clip.top),end=after(clip.bottom);
    if(begin!=view.blocks.begin())--begin;
    int last=end==view.blocks.end()?int(page.body.size()):end->first;
    area.top+=begin->top;
    if(last>begin->first)DrawText(dc,page.body.data()+begin->first,last-begin->first,&area,format);
}

// Keep the full-screen notice on top of the current content. In an empty
// tab only the notice or bookmarks bar needs backing storage.
static void paintPage(HWND w,HDC dc,RECT dirty){
    auto bg=(HBRUSH)GetClassLongPtr(w,GCLP_HBRBACKGROUND);
    RECT notice=noticeBounds(),overlap{};
    bool overlay=noticeStart&&!header&&IntersectRect(&overlap,&dirty,&notice);
    const bool error=isErrorPage();
    auto& response=tabs[active].response;
    const bool html=response&&response->document&&response->document->meta.html;
    const bool preview=html||(response&&response->done&&response->bytes.empty());
    if(!error&&!preview&&internal()<0){
        RECT widgets=overlay?notice:RECT{0,px(96),width,px(128)};
        if(!overlay&&(!header||!bookmarksBar)){
            links.clear();
            FillRect(dc,&dirty,bg);
            return;
        }
        int saved=SaveDC(dc);
        ExcludeClipRect(dc,widgets.left,widgets.top,widgets.right,widgets.bottom);
        FillRect(dc,&dirty,bg);
        RestoreDC(dc,saved);
        if(!IntersectRect(&dirty,&dirty,&widgets)) return;
    }
    static Surface pageBuffer;
    int W=dirty.right-dirty.left,H=dirty.bottom-dirty.top;
    HDC dest=pageBuffer.acquire(dc,W,H);
    HDC h=dest?dest:dc;
    int state=SaveDC(h);
    if(dest) SetViewportOrgEx(h,-dirty.left,-dirty.top,nullptr);
    FillRect(h,&dirty,bg);
    drawPage(w,h);
    if(error)drawErrorPage(w,h);
    else if(html){
        if(!paintDocument(w,h,dirty,*response->document)){
            RECT area{px(20),px(132),width,px(190)};
            SetTextColor(h,RGB(180,160,230));
            DrawText(h,L"Document drawing unavailable",-1,&area,DT_SINGLELINE);
        }
    }else if(preview)drawPreview(w,h,*response);
    RestoreDC(h,state);
    if(dest&&W==width&&H>=px(170)&&!overlay&&internal()>=0){
        static Surface thumbnail;
        if(auto thumb=thumbnail.acquire(dc,240,128)){
            SetStretchBltMode(thumb,HALFTONE);
            SetBrushOrgEx(thumb,0,0,nullptr);
            StretchBlt(thumb,0,0,240,128,h,0,0,W,H,SRCCOPY);
            DIBSECTION bits{};
            GetObject(GetCurrentObject(thumb,OBJ_BITMAP),sizeof(bits),&bits);
            if(bits.dsBm.bmBits){
                GdiFlush();
                auto& pixels=tabs[active].preview;
                pixels.resize(240*128);
                for(int line=0;line<128;line++)
                    memcpy(pixels.data()+line*240,(BYTE*)bits.dsBm.bmBits+line*bits.dsBm.bmWidthBytes,240*4);
            }
        }
    }
    if(overlay) drawNotice(h,notice.left-(dest?dirty.left:0),-(dest?dirty.top:0));
    if(dest) BitBlt(dc,dirty.left,dirty.top,W,H,h,0,0,SRCCOPY);
}

// Present each dirty region once. The result list has its own surface, so it
// can change height without exposing a cleared background between frames.
void paintContent(HWND w,HDC dc,RECT dirty){
    RECT next=resultBounds(w),overlap{};
    bool list=IntersectRect(&overlap,&dirty,&next);
    int saved=SaveDC(dc);
    if(list) ExcludeClipRect(dc,next.left,next.top,next.right,next.bottom);
    if(RectVisible(dc,&dirty)) paintPage(w,dc,dirty);
    const auto& tab=tabs[active];
    std::wstring status;
    auto capture=GetCapture();
    if(!capture||capture==w){
        POINT cursor{};
        GetCursorPos(&cursor);
        ScreenToClient(w,&cursor);
        status=documentStatusLink(cursor.x,cursor.y);
    }else status=focusedDocumentLink();
    if(status.empty()&&tab.load){
        status=L"Preparing page…";
        if(const auto& response=tab.response){
            if(response->done){
                status=response->stylesDeadline&&(!response->document||!response->document->meta.complete)
                    ?L"Loading stylesheets…":L"Rendering page…";
            }else{
                switch(response->stage.load(std::memory_order_relaxed)){
                case net::Stage::Cache: status=L"Checking cache…";break;
                case net::Stage::Dns: status=L"Resolving DNS…";break;
                case net::Stage::Connect: status=L"Connecting…";break;
                case net::Stage::Waiting: status=L"Waiting for server…";break;
                case net::Stage::Receiving: status=L"Receiving page…";break;
                default:break;
                }
            }
        }
    }
    if(status.empty()&&net::offline())status=L"Offline mode";
    if(!status.empty()){
        RECT client{};
        GetClientRect(w,&client);
        RECT badge{0,client.bottom-px(24),std::min<LONG>(client.right,px(720)),client.bottom};
        if(RectVisible(dc,&badge)){
            SelectObject(dc,ui);
            SetBkMode(dc,TRANSPARENT);
            SetTextColor(dc,appearance::color(RGB(238,232,248)));
            SIZE size{};
            GetTextExtentPoint32(dc,status.c_str(),int(status.size()),&size);
            badge.right=std::min<LONG>(badge.right,std::max<LONG>(px(180),size.cx+px(16)));
            FillRect(dc,&badge,fieldBrush);
            badge.left+=px(8);
            DrawText(dc,status.c_str(),int(status.size()),&badge,DT_SINGLELINE|DT_VCENTER|DT_NOPREFIX|DT_END_ELLIPSIS);
        }
    }
    RestoreDC(dc,saved);
    if(list) drawResults(w,dc);
    lastResults=next;
}
