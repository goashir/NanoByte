#include "controls.h"
#include "surface.h"

const MenuRow actions[]={
    {1,L"New Tab",L"Ctrl+T"},
    {5,L"New Private Window",L"Ctrl+Shift+P"},
    {2,L"Reopen Closed Tab",L"Ctrl+Shift+T"},
    {17,L"Recently Closed",L"\u203A"},
    {18,L"Search Tabs",L"Ctrl+Shift+K"},
    {3,L"Close Tab",L"Ctrl+W"},
    {0,L"",L""},
    {13,L"History",L"Ctrl+H"},
    {16,L"Toggle Bookmark",L"Ctrl+D"},
    {14,L"Bookmarks",L"Ctrl+B"},
    {15,L"Downloads",L"Ctrl+J"},
    {10,L"Extensions",L"\u203A"},
    {0,L"",L""},
    {6,L"Import Data...",L""},
    {7,L"Export Data...",L""},
    {12,L"Fullscreen",L"F11"},
    {0,L"",L""},
    {20,L"Home",L""},
    {19,L"Customize Toolbar",L""},
    {8,L"Settings",L""},
    {9,L"Advanced",L"\u203A"},
    {11,L"About",L""},
    {0,L"",L""},
    {4,L"Exit",L"Alt+F4"}
};
namespace actionMenu {
struct Layout {
    std::vector<MenuRow> rows;
    std::vector<int> edge;
    int width,height;
    bool dark;
    Layout(std::vector<MenuRow> entries,int size):rows(std::move(entries)),width(px(size)),dark(size!=302){
        int y=5;
        for(auto& row:rows){
            edge.push_back(px(y));
            y+=row.command?(dark?30:28):9;
        }
        edge.push_back(px(y));
        height=px(y+5);
    }
    bool enabled(int i) const {
        return i>=0&&i<int(rows.size())&&rows[i].command>0&&!rows[i].disabled&&
               (rows[i].command!=2||!closed.empty());
    }
    int hit(int x,int y) const {
        if(x<0||x>=width) return -1;
        for(int i=0;i<int(rows.size());++i){
            if(y<edge[i]||y>=edge[i+1]) continue;
            if(rows[i].command==40&&x<width*3/4) return -1;
            return enabled(i)?i:-1;
        }
        return -1;
    }
};
struct Popup {
    Layout layout;
    int hot=-1,pressed=-1,result=0;
    Surface buffer;
    bool done=false,closing=false;
    BYTE opacity=255;
    ULONGLONG start=0;
    explicit Popup(Layout model):layout(std::move(model)) {}

    // Animate the highlight independently of hit testing and command dispatch.
    struct Highlight {
        float y=0,height=0,alpha=0;
    } current,from,to;
    ULONGLONG changed=0;
    float offset=0;
    bool sliding=false;
    float closeFrom=0;

    void select(HWND window,int index){
        if(hot==index||closing) return;
        hot=index;
        from=current;
        to=current;
        if(index<0||layout.rows[index].command==40){
            to.alpha=0;
        }else{
            float y=float(layout.edge[index]);
            to={y,float(layout.edge[index+1])-y,1};
            // Do not sweep across unrelated rows on wraparound or large jumps.
            if(!from.alpha||std::abs(y-from.y)>px(65))
                from={y,to.height,0};
        }
        changed=GetTickCount64();
        if(!animations||!SetTimer(window,2,15,nullptr)) current=to;
        InvalidateRect(window,nullptr,FALSE);
    }
    void advance(HWND window){
        float t=std::min(1.f,float(GetTickCount64()-changed)/115.f);
        float ease=1-(1-t)*(1-t)*(1-t);
        auto mix=[ease](float a,float b){ return a+(b-a)*ease; };
        current={mix(from.y,to.y),mix(from.height,to.height),mix(from.alpha,to.alpha)};
        if(t>=1.f){
            current=to;
            KillTimer(window,2);
        }
        InvalidateRect(window,nullptr,FALSE);
    }
    void step(HWND window){
        auto elapsed=GetTickCount64()-start;
        float t=std::min(1.f,float(elapsed)/(closing?95.f:155.f));
        if(closing&&t>=1.f){ DestroyWindow(window); return; }
        BYTE alpha=closing?BYTE(opacity*(1.f-t*t)):BYTE(255*(1.f-(1.f-t)*(1.f-t)));
        if(!closing) opacity=alpha;
        if(sliding){
            offset=closing?closeFrom-(px(7)+closeFrom)*t*t:-px(7)*(1-t)*(1-t)*(1-t);
            InvalidateRect(window,nullptr,FALSE);
        }
        SetLayeredWindowAttributes(window,0,alpha,LWA_ALPHA);
        if(t>=1.f) KillTimer(window,1);
    }
    void paint(HDC target){
        using namespace Gdiplus;
        int W=layout.width,H=layout.height;
        HDC h=buffer.acquire(target,W,H);
        if(!h) return;
        {
            Graphics g(h);
            g.SetSmoothingMode(SmoothingModeAntiAlias);
            g.SetTextRenderingHint(TextRenderingHintClearTypeGridFit);
            bool dark=layout.dark;
            g.Clear(Color(dark?appearance::paint(0xff222222):appearance::paint(0xff2d2456)));
            auto rounded=[&](int x,int y,int w,int ht,int radius,bool border){
                GraphicsPath path;
                int d=px(2*radius);
                path.AddArc(x,y,d,d,180.f,90.f);
                path.AddArc(x+w-d,y,d,d,270.f,90.f);
                path.AddArc(x+w-d,y+ht-d,d,d,0.f,90.f);
                path.AddArc(x,y+ht-d,d,d,90.f,90.f);
                path.CloseFigure();
                if(border){
                    Pen outline(dark?appearance::paint(0xff454545):appearance::paint(0xff706493));
                    g.DrawPath(&outline,&path);
                }else{
                    SolidBrush fill(dark?appearance::paint(0xff414141):appearance::paint(0xff493d73));
                    g.FillPath(&fill,&path);
                }
            };
            rounded(0,0,W-1,H-1,8,true);
            g.TranslateTransform(-offset,0.f);
            if(current.alpha>0){
                bool down=pressed>=0&&pressed==hot;
                float inset=float(px(down?8:5));
                float y=current.y+(down?px(1):0);
                float height=current.height-(down?px(2):0);
                float d=float(px(12));
                GraphicsPath path;
                path.AddArc(inset,y,d,d,180.f,90.f);
                path.AddArc(W-inset-d,y,d,d,270.f,90.f);
                path.AddArc(W-inset-d,y+height-d,d,d,0.f,90.f);
                path.AddArc(inset,y+height-d,d,d,90.f,90.f);
                path.CloseFigure();
                BYTE a=BYTE(255*current.alpha);
                SolidBrush fill(Color((ARGB(a)<<24)|(down?0x7357ae:dark?0x414048:0x50417f)));
                g.FillPath(&fill,&path);
                Pen accent(Color(a,198,161,255),float(px(2)));
                accent.SetLineCap(LineCapRound,LineCapRound,DashCapRound);
                g.DrawLine(&accent,inset+px(3),y+height*.3f,inset+px(3),y+height*.7f);
            }
            Font face(typeface.menu.lfFaceName,float(typeface.menuPx),FontStyleRegular,UnitPixel);
            StringFormat fmt;
            fmt.SetLineAlignment(StringAlignmentCenter);
            fmt.SetFormatFlags(StringFormatFlagsNoWrap);
            for(int i=0;i<int(layout.rows.size());++i){
                auto& item=layout.rows[i];
                int top=layout.edge[i],bottom=layout.edge[i+1],cy=(top+bottom)/2;
                if(!item.command){
                    SolidBrush line(dark?appearance::paint(0xff575757):i==4?appearance::paint(0xffbe80ef):appearance::paint(0xff594e81));
                    g.FillRectangle(&line,px(5),cy,W-2*px(5),1);
                    continue;
                }
                if(item.command==40){
                    Font glyph(L"Segoe MDL2 Assets",float(px(16)),FontStyleRegular,UnitPixel);
                    LPCWSTR icons[]={L"\uE72B",L"\uE72A",L"\uE72C",marks().contains(markAddress())?L"\uE735":L"\uE734"};
                    fmt.SetAlignment(StringAlignmentCenter);
                    for(int k=0;k<4;k++){
                        int x=px(5)+k*(W-px(10))/4;
                        if(i==hot&&k==3) rounded(x,top,(W-px(10))/4,bottom-top,5,false);
                        SolidBrush color(k<3?appearance::paint(0xff898989):appearance::paint(0xfffafafa));
                        g.DrawString(icons[k],-1,&glyph,RectF(x,top,(W-px(10))/4,bottom-top),&fmt,&color);
                    }
                    continue;
                }
                RectF rect(float(px(13)),float(top),float(W-2*px(13)),float(bottom-top));
                SolidBrush fg(layout.enabled(i)?appearance::paint(0xfffaf8ff):dark?appearance::paint(0xff929292):appearance::paint(0xffa097ba));
                SolidBrush hint(layout.enabled(i)?dark?appearance::paint(0xffcecece):appearance::paint(0xffc2b9ec):appearance::paint(0xff999999));
                fmt.SetAlignment(StringAlignmentNear);
                g.DrawString(item.command==12&&full?L"Exit Fullscreen":item.name.c_str(),-1,&face,rect,&fmt,&fg);
                if(!item.shortcut.empty()&&item.shortcut[0]==L'\u203A'){
                    Pen arrow(appearance::paint(0xffaaa1ca),1.2f);
                    int x=W-px(23);
                    g.DrawLine(&arrow,x,cy-px(5),x+px(5),cy);
                    g.DrawLine(&arrow,x+px(5),cy,x,cy+px(5));
                }else{
                    fmt.SetAlignment(StringAlignmentFar);
                    g.DrawString(item.shortcut.c_str(),-1,&face,rect,&fmt,&hint);
                }
            }
        }
        BitBlt(target,0,0,W,H,h,0,0,SRCCOPY);
    }
};
LRESULT CALLBACK proc(HWND window,UINT msg,WPARAM wp,LPARAM lp){
    if(msg==WM_NCCREATE)
        SetWindowLongPtr(window,GWLP_USERDATA,(LONG_PTR)((CREATESTRUCT*)lp)->lpCreateParams);
    auto p=(Popup*)GetWindowLongPtr(window,GWLP_USERDATA);
    if(!p) return DefWindowProc(window,msg,wp,lp);
    switch(msg){
    case WM_TIMER:
        if(wp==1) p->step(window);
        else if(wp==2) p->advance(window);
        return 0;
    case WM_NCHITTEST:
        if(p->closing) return HTTRANSPARENT;
        break;
    case WM_NCDESTROY:
        SetWindowLongPtr(window,GWLP_USERDATA,0);
        if(p->closing) delete p;
        break;
    case WM_ERASEBKGND: return 1;
    case WM_PAINT:{
        PAINTSTRUCT ps;
        auto h=BeginPaint(window,&ps);
        p->paint(h);
        EndPaint(window,&ps);
        return 0;
    }
    case WM_MOUSEMOVE:
    case WM_LBUTTONDOWN:
    case WM_LBUTTONUP:{
        int x=GET_X_LPARAM(lp),y=GET_Y_LPARAM(lp);
        int i=p->layout.hit(x,y);
        p->select(window,i);
        if(msg!=WM_MOUSEMOVE){
            InvalidateRect(window,nullptr,FALSE);
        }
        if(msg==WM_LBUTTONDOWN){
            p->pressed=i;
            if(i>=0){ KillTimer(window,2); p->current=p->to; }
            if(x<0||y<0||x>=p->layout.width||y>=p->layout.height) p->done=true;
        }
        if(msg==WM_LBUTTONUP&&i>=0&&i==p->pressed){
            p->result=p->layout.rows[i].command;
            p->done=true;
        }
        if(msg==WM_LBUTTONUP&&!p->done) p->pressed=-1;
        return 0;
    }
    case WM_CAPTURECHANGED: case WM_CANCELMODE: case WM_RBUTTONDOWN: case WM_DESTROY:
        p->done=true; return 0;
    }
    return DefWindowProc(window,msg,wp,lp);
}
}
int trackPopup(HWND owner,POINT anchor,std::vector<MenuRow> entries,int size,bool alignRight,int initial){
    using namespace actionMenu;
    WNDCLASS wc{};
    wc.hInstance=GetModuleHandle(nullptr);
    wc.style=CS_DROPSHADOW;
    wc.lpszClassName=L"BrowserActions";
    wc.lpfnWndProc=proc;
    wc.hCursor=LoadCursor(nullptr,IDC_ARROW);
    RegisterClass(&wc);
    tooltip::hide(owner);
    auto model=std::make_unique<Popup>(Layout(std::move(entries),size));
    auto& popup=*model;
    auto& l=popup.layout;
    MONITORINFO mi{};
    mi.cbSize=sizeof(mi);
    GetMonitorInfo(MonitorFromWindow(owner,MONITOR_DEFAULTTONEAREST),&mi);
    auto area=full?mi.rcMonitor:mi.rcWork;
    int x=std::max<int>(area.left,alignRight||anchor.x+l.width>area.right?anchor.x-l.width:anchor.x);
    int y=std::max<int>(area.top,std::min(anchor.y,area.bottom-l.height));
#ifdef BROWSER_SMOKE_TEST
    x=y=-32000;
#endif
    DWORD ex=WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE|(animations?WS_EX_LAYERED:0);
    HWND window=CreateWindowEx(ex,wc.lpszClassName,L"Menu",WS_POPUP,
                               x,y,l.width,l.height,owner,nullptr,wc.hInstance,&popup);
    if(!window) return 0;
    auto region=CreateRoundRectRgn(0,0,l.width+1,l.height+1,px(16),px(16));
    if(!SetWindowRgn(window,region,FALSE)) DeleteObject(region);
    bool fade=animations&&SetLayeredWindowAttributes(window,0,0,LWA_ALPHA);
    if(!fade&&animations) SetWindowLongPtr(window,GWL_EXSTYLE,ex&~WS_EX_LAYERED);
    if(fade){
        popup.start=GetTickCount64();
        popup.opacity=0;
        if(!SetTimer(window,1,15,nullptr)){
            fade=false;
            SetLayeredWindowAttributes(window,0,255,LWA_ALPHA);
        }
    }
    popup.sliding=fade;
    if(fade) popup.offset=-float(px(7));
    ShowWindow(window,SW_SHOWNOACTIVATE);
    UpdateWindow(window);
    if(l.enabled(initial))popup.select(window,initial);
    SetCapture(window);
    MSG m{};
    while(!popup.done&&GetCapture()==window){
        int status=GetMessage(&m,nullptr,0,0);
        if(status<=0){if(!status) PostQuitMessage(int(m.wParam)); break;}
        if(m.message==WM_KEYDOWN||m.message==WM_SYSKEYDOWN){
            if(m.wParam==VK_ESCAPE||m.message==WM_SYSKEYDOWN) break;
            if((m.wParam==VK_RETURN||m.wParam==VK_SPACE)&&l.enabled(popup.hot)){
                popup.result=l.rows[popup.hot].command;
                break;
            }
            if(m.wParam==VK_HOME||m.wParam==VK_END){
                int dir=m.wParam==VK_HOME?1:-1;
                int next=m.wParam==VK_HOME?0:int(l.rows.size())-1;
                for(int n=0;n<int(l.rows.size());++n,next+=dir)
                    if(l.enabled(next)){popup.select(window,next);break;}
            }else if(m.wParam==VK_UP||m.wParam==VK_DOWN||m.wParam==VK_PRIOR||m.wParam==VK_NEXT){
                int dir=m.wParam==VK_UP||m.wParam==VK_PRIOR?-1:1;
                int steps=m.wParam==VK_PRIOR||m.wParam==VK_NEXT?5:1;
                int next=popup.hot;
                if(next<0&&dir<0)next=0;
                int total=int(l.rows.size());
                if(total<=0)continue;
                bool moved=false;
                for(int step=0;step<steps;++step){
                    int candidate=next;
                    bool found=false;
                    for(int n=0;n<total;++n){
                        candidate=(candidate+dir+total)%total;
                        if(l.enabled(candidate)){next=candidate;found=true;break;}
                    }
                    if(!found)break;
                    moved=true;
                }
                if(moved)popup.select(window,next);
            }
            continue;
        }
        DispatchMessage(&m);
    }
    if(GetCapture()==window) ReleaseCapture();
    int result=popup.result;
    if(IsWindow(window)){
        // Closing must not hold up the selected command. The transparent
        // window owns the model until WM_NCDESTROY, including owner shutdown.
        if(fade&&popup.opacity&&SetTimer(window,1,15,nullptr)){
            SetWindowLongPtr(window,GWL_EXSTYLE,ex|WS_EX_TRANSPARENT);
            KillTimer(window,2);
            popup.closeFrom=popup.offset;
            popup.sliding=true;
            popup.start=GetTickCount64();
            model.release()->closing=true;
        }else DestroyWindow(window);
    }
    if(IsWindow(owner)) refresh(owner);
    return result;
}


int trackActions(HWND owner,POINT anchor){
    return trackPopup(owner,anchor,{std::begin(actions),std::end(actions)},302,true);
}



#ifdef BROWSER_SMOKE_TEST
void paintTestMenu(HDC dc){
    actionMenu::Popup popup{actionMenu::Layout({std::begin(actions),std::end(actions)},302)};
    popup.paint(dc);
}
#endif
