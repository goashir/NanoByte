#include "permissions.h"
#include "../storage/download.h"
#include "../engine/network.h"
#include "document_tasks.h"
#include "../engine/cachelog.h"
#include "controls.h"
#include "surface.h"
#include "document_layout.h"
#include "../navigation.h"
#include "../drag.h"

LRESULT CALLBACK addressProc(HWND w,UINT msg,WPARAM wp,LPARAM lp,UINT_PTR,DWORD_PTR){
    if(msg==WM_SETFOCUS)clearDocumentFocus(GetParent(w));
    if(msg==WM_ERASEBKGND&&(GetFocus()!=w||!GetWindowTextLength(w))) return 1;
    if(msg==WM_CONTEXTMENU){
        POINT pt{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)};
        if(pt.x==-1){pt={px(24),px(20)};ClientToScreen(w,&pt);}
        addressMenu(GetParent(w),pt);return 0;
    }
    if(msg==WM_MOUSEMOVE&&full) cancelHide(GetParent(w));
    if(msg==WM_MOUSEWHEEL||msg==WM_MOUSEHWHEEL)
        return SendMessage(GetParent(w),msg,wp,lp);
    if(msg==WM_LBUTTONUP) suggest(GetParent(w));
    if((msg==WM_PAINT||msg==WM_PRINTCLIENT)&&(GetFocus()!=w||!GetWindowTextLength(w))){
        // Render the URL or hint in one pass. Native editing still owns
        // selection, IME composition, horizontal scrolling and the caret.
        static Surface buffer;
        PAINTSTRUCT ps{};
        auto dest=msg==WM_PAINT?BeginPaint(w,&ps):(HDC)wp;
        RECT r{};
        GetClientRect(w,&r);
        auto layer=buffer.acquire(dest,r.right,r.bottom);
        auto h=layer?layer:dest;
        int saved=SaveDC(h);
        SelectObject(h,ui);
        FillRect(h,&r,fieldBrush);
        SetBkMode(h,TRANSPARENT);
        auto url=inputText();
        if(url.empty()){
            RECT label=r;
            label.left+=px(3);
            SetTextColor(h,appearance::color(RGB(177,168,198)));
            DrawText(h,L"Search or enter address",-1,&label,DT_SINGLELINE|DT_END_ELLIPSIS|DT_VCENTER);
        }else{
            size_t start=url.starts_with(L"https://")?8:url.starts_with(L"http://")?7:0;
            size_t end=url.find_first_of(L"/?#",start);
            int x=px(2);
            auto draw=[&](std::wstring_view part,COLORREF color){
                SetTextColor(h,color);
                TextOutW(h,x,0,part.data(),int(part.size()));
                SIZE size{};
                GetTextExtentPoint32W(h,part.data(),int(part.size()),&size);
                x+=size.cx;
            };
            std::wstring_view v(url);
            draw(v.substr(0,start),appearance::color(RGB(156,147,178)));
            draw(v.substr(start,end-start),appearance::color(RGB(249,245,255)));
            if(end!=url.npos) draw(v.substr(end),appearance::color(RGB(156,147,178)));
        }
        RestoreDC(h,saved);
        if(layer) BitBlt(dest,0,0,r.right,r.bottom,layer,0,0,SRCCOPY);
        if(msg==WM_PAINT) EndPaint(w,&ps);
        return 0;
    }
    auto result=DefSubclassProc(w,msg,wp,lp);
    if(msg==WM_CHAR&&wp>=32&&!syncing&&GetFocus()==w) completeInput();
    return result;
}
bool firstFrameReady=false;
std::wstring pendingDocumentLink;
bool pendingLinkContext=false;
Identity pressedFormTab=0;
web::DomNodeId pressedFormNode=0;
int pressedFormIndex=-1;
std::shared_ptr<net::Page> pressedFormPage;
std::shared_ptr<const web::Document> pressedFormDocument;
namespace {
constexpr UINT_PTR viewportScrollTimer=94;
constexpr ULONGLONG viewportScrollDuration=170;

struct ActiveScrollbarDrag {
    std::weak_ptr<web::Layout> layout;
    Identity tab;
    std::optional<web::Layout::ScrollbarDrag> gesture;
    float viewportAnchor=0;
};
std::optional<ActiveScrollbarDrag> scrollbarDrag;

int documentContentTop(){
    return full?0:header?px(bookmarksBar?128:96):0;
}
bool setDocumentCursor(HWND window,int x,int y){
    using Cursor=web::CursorStyle;
    if(dropdown||internal()>=0||GetCapture()==window||y<documentContentTop()||
       (full&&header&&y<px(bookmarksBar?128:96)))return false;
    auto& tab=tabs[active];
    if(!tab.response||!tab.response->document)return false;
    auto& doc=*tab.response->document;
    Cursor cursor=Cursor::Auto;
    if(doc.layout&&doc.layout->hasCursorStyles){
        auto& view=*doc.layout;
        const float scroll=std::min(tab.viewport.offset,tab.viewport.limit)/view.scale;
        view.syncPosition(scroll);
        if(const auto* item=view.topHit(doc,x/view.scale,(y-documentContentTop())/view.scale+scroll,true))
            cursor=item->cursor;
    }
    LPCWSTR resource=nullptr;
    switch(cursor){
    case Cursor::Auto:
        if(documentLink(x,y).empty())return false;
        resource=IDC_HAND;break;
    case Cursor::None:SetCursor(nullptr);return true;
    case Cursor::Default:resource=IDC_ARROW;break;
    case Cursor::Pointer:resource=IDC_HAND;break;
    case Cursor::Text:resource=IDC_IBEAM;break;
    case Cursor::Crosshair:resource=IDC_CROSS;break;
    case Cursor::Help:resource=IDC_HELP;break;
    case Cursor::Wait:resource=IDC_WAIT;break;
    case Cursor::Progress:resource=IDC_APPSTARTING;break;
    case Cursor::Move:resource=IDC_SIZEALL;break;
    case Cursor::NoDrop:resource=IDC_NO;break;
    case Cursor::ResizeHorizontal:resource=IDC_SIZEWE;break;
    case Cursor::ResizeVertical:resource=IDC_SIZENS;break;
    case Cursor::ResizeNorthEast:resource=IDC_SIZENESW;break;
    case Cursor::ResizeNorthWest:resource=IDC_SIZENWSE;break;
    }
    if(!resource)return false;
    if(auto handle=LoadCursorW(nullptr,resource)){
        SetCursor(handle);
        return true;
    }
    return false;
}
void repaintScrolledDocument(HWND window,web::Document& doc){
    RECT region{};
    GetClientRect(window,&region);
    region.top=documentContentTop();
    doc.renderDirty|=web::PaintDirty;
    InvalidateRect(window,&region,FALSE);
}
void cancelScrollbarDrag(HWND window){
    if(!scrollbarDrag)return;
    scrollbarDrag.reset();
    if(GetCapture()==window)ReleaseCapture();
}
bool moveScrollbarDrag(HWND window,int x,int y){
    if(!scrollbarDrag)return false;
    auto& tab=tabs[active];
    auto doc=tab.response?tab.response->document:nullptr;
    auto layout=scrollbarDrag->layout.lock();
    if(!layout||!doc||doc->layout!=layout||tab.uid!=scrollbarDrag->tab){
        cancelScrollbarDrag(window);
        return true;
    }
    const int top=documentContentTop();
    layout->syncPosition(tab.viewport.offset/layout->scale);
    if(scrollbarDrag->gesture){
        if(layout->dragScrollbar(*scrollbarDrag->gesture,x/layout->scale,(y-top+tab.viewport.offset)/layout->scale))
            repaintScrolledDocument(window,*doc);
    }else{
        const auto bar=layout->viewportScrollbar(*doc,tab.viewport.offset/layout->scale);
        if(!bar||bar->geometry.travel<=0){
            cancelScrollbarDrag(window);
            return true;
        }
        const float fraction=std::clamp(((y-top)/layout->scale-scrollbarDrag->viewportAnchor)/bar->geometry.travel,0.f,1.f);
        const int offset=int(std::lround(fraction*tab.viewport.limit));
        tab.viewport.scrollStarted=0;
        tab.viewport.wheelRemainder=0;
        if(tab.viewport.offset!=offset){
            tab.viewport.offset=offset;
            repaintScrolledDocument(window,*doc);
        }
    }
    return true;
}
bool beginScrollbarDrag(HWND window,int x,int y){
    auto& tab=tabs[active];
    const int top=documentContentTop();
    if(dropdown||y<top||(full&&header&&y<px(bookmarksBar?128:96))||!tab.response)return false;
    auto doc=tab.response->document;
    if(!doc||!doc->layout)return false;
    auto layout=doc->layout;
    layout->syncPosition(tab.viewport.offset/layout->scale);
    const float docX=x/layout->scale,docY=(y-top+tab.viewport.offset)/layout->scale;
    const auto viewport=layout->viewportScrollbar(*doc,tab.viewport.offset/layout->scale);
    if(viewport&&viewport->geometry.travel>0&&docX>=viewport->geometry.track.left&&
       docX<viewport->geometry.track.right&&docY>=viewport->geometry.track.top&&docY<viewport->geometry.track.bottom){
        const auto& thumb=viewport->geometry.thumb;
        const float anchor=docY>=thumb.top&&docY<thumb.bottom?docY-thumb.top:(thumb.bottom-thumb.top)*.5f;
        scrollbarDrag=ActiveScrollbarDrag{layout,tab.uid,{},anchor};
    }else{
        auto gesture=layout->scrollbarAt(*doc,docX,docY);
        if(!gesture)return false;
        scrollbarDrag=ActiveScrollbarDrag{layout,tab.uid,gesture};
    }
    SetCapture(window);
    if(GetCapture()!=window){
        scrollbarDrag.reset();
        return false;
    }
    moveScrollbarDrag(window,x,y);
    return true;
}

bool scrollDocumentWheel(HWND window,LPARAM location,WPARAM wheel,bool horizontal,float direction){
    if(dropdown||drag::state.moving||!tabs[active].response)return false;
    auto doc=tabs[active].response->document;
    if(!doc||!doc->layout)return false;
    POINT cursor{GET_X_LPARAM(location),GET_Y_LPARAM(location)};
    ScreenToClient(window,&cursor);
    const int top=documentContentTop();
    if(cursor.y<top)return false;
    auto& view=tabs[active].viewport;
    auto& layout=*doc->layout;
    layout.syncPosition(view.offset/layout.scale);
    const float delta=direction*GET_WHEEL_DELTA_WPARAM(wheel)*px(88)/(WHEEL_DELTA*layout.scale);
    const auto result=layout.scrollContainerAt(*doc,cursor.x/layout.scale,
        (cursor.y-top+view.offset)/layout.scale,delta,horizontal);
    if(result==web::Layout::WheelResult::Unhandled)return false;
    if(result==web::Layout::WheelResult::Contained)return true;
    repaintScrolledDocument(window,*doc);
    return true;
}
}
bool animateViewportScroll(HWND window,int target){
    auto& view=tabs[active].viewport;
    target=std::clamp(target,0,view.limit);
    if(target==view.offset||IsIconic(window)||!SetTimer(window,viewportScrollTimer,15,nullptr)){
        view.scrollStarted=0;
        return false;
    }
    view.scrollFrom=view.scrollFrame=view.offset;
    view.scrollTarget=target;
    view.scrollStarted=GetTickCount64();
    return true;
}

LRESULT CALLBACK procedure(HWND w,UINT msg,WPARAM wp,LPARAM lp) {
    static std::wstring linkStatus;
    static bool trackingLinkStatus=false;
    switch(msg){
    case WM_CHAR:
        if(settingsTyping&&internal()==2){
            if(wp==8&&!settingsQuery.empty()) settingsQuery.pop_back();
            if(wp>=32&&settingsQuery.size()<128) settingsQuery+=wchar_t(wp);
            tabs[active].viewport.offset=0;InvalidateRect(w,nullptr,FALSE);return 0;
        }
        break;
    case WM_COPYDATA: return peerMessage(w,(HWND)wp,(COPYDATASTRUCT*)lp);
    case WM_CLOSE:
        if(!browser().closing&&count()>1&&MessageBox(w,(L"Close all "+std::to_wstring(count())+L" tabs?").c_str(),L"Close window",MB_YESNO|MB_ICONWARNING|MB_DEFBUTTON2)!=IDYES) return 0;
        if(downloads::stopping()){
            browser().closing=true;
            if(!SetTimer(w,83,100,nullptr))browser().closing=false;
            return 0;
        }
        browser().closing=false;
        if(downloads::pending()&&!downloads::park()&&
           MessageBox(w,L"Cannot save the queue. Cancel unfinished downloads and close?",L"Downloads",MB_YESNO|MB_DEFBUTTON2)!=IDYES)return 0;
        break;
    case library::ready: library::complete(); return 0;
    case WM_NCCALCSIZE:
        if(wp && !full && IsZoomed(w)){
            MONITORINFO mi{};
            mi.cbSize=sizeof(mi);
            GetMonitorInfo(MonitorFromWindow(w,MONITOR_DEFAULTTONEAREST),&mi);
            ((NCCALCSIZE_PARAMS*)lp)->rgrc[0]=mi.rcWork;
        }
        return 0;
    case WM_CREATE:{
        edit=CreateWindowEx(0,L"EDIT",L"",WS_CHILD|WS_VISIBLE|ES_AUTOHSCROLL,
                            0,0,0,0,w,nullptr,GetModuleHandle(nullptr),nullptr);
        if(!edit) return -1;
        SetWindowSubclass(edit,addressProc,1,0);
        scale(w);
        SetTimer(w,81,1000,nullptr);
        auto& events=browser().events;
        events.subscribe(EventType::Pressure,[](BrowserEvent){
            releaseChromeFonts();releaseIcons();net::trimCaches();releaseHistoryCache();
        });
        events.subscribe(EventType::Download,library::downloaded);
        for(auto type:{EventType::Started,EventType::Activated})
            events.subscribe(type,[w](BrowserEvent){scheduleEngines(w);});
        events.subscribe(EventType::Permission,[](BrowserEvent event){
            for(auto& t:tabs) if(t.uid==event.tab&&t.worker){
                for(auto& p:t.permissions) if(p.kind==event.value&&p.answer)
                    t.worker->answer(p.kind,p.answer==1);
                break;
            }
        });
        return 0;
    }
    case WM_GETMINMAXINFO:
        ((MINMAXINFO*)lp)->ptMinTrackSize={px(480),px(200)};
        return 0;
    case WM_SETTINGCHANGE:
        if(appearance::theme==2) appearance::apply(w);
        if(edit&&wp==SPI_SETNONCLIENTMETRICS){
            scale(w);
            library::arrange();
        }
        break;
    case WM_DPICHANGED:{
        RECT r=*(RECT*)lp;
        scale(w);
        SetWindowPos(w,nullptr,r.left,r.top,r.right-r.left,r.bottom-r.top,SWP_NOZORDER);
        return 0;
    }
    case WM_SIZE:
        if(firstFrameReady)scheduleEngines(w);
        permissions::dismiss();
        session::mark(w);
        frozenCount=0; progress=1; KillTimer(w,2);
        follow=true; if(edit && wp!=SIZE_MINIMIZED){ layout(w); library::arrange(); } return 0;
    case WM_COMMAND:
        if(handleFormEditorCommand(w,wp,lp))return 0;
        if(HIWORD(wp)==EN_SETFOCUS) permissions::dismiss();
        if(HIWORD(wp)==EN_SETFOCUS&&library::visible()){
            KillTimer(library::pane,82);
            ShowWindow(library::pane,SW_HIDE);
        }
        if(HIWORD(wp)==EN_CHANGE){
            if(!syncing){
                tabs[active].googleSearch=false;
                if(mode!=2) session::mark(w);
            }
            saveAddress();
            if(!syncing&&GetFocus()==edit) suggest(w);
            refresh(w);
            static bool empty=true;
            bool next=GetWindowTextLength(edit)==0;
            if(next!=empty) InvalidateRect(edit,nullptr,FALSE);
            empty=next;
        }
        if(HIWORD(wp)==EN_KILLFOCUS) dismiss(w);
        if(HIWORD(wp)==EN_SETFOCUS||HIWORD(wp)==EN_KILLFOCUS){InvalidateRect(edit,nullptr,FALSE);refresh(w);}
        return 0;
    case WM_CTLCOLOREDIT:
        if(isFormEditor((HWND)lp)){
            SetTextColor((HDC)wp,RGB(32,29,38));
            SetBkColor((HDC)wp,RGB(250,249,252));
            return (LRESULT)GetStockObject(WHITE_BRUSH);
        }
        SetTextColor((HDC)wp,appearance::color(RGB(240,235,255)));
        SetBkColor((HDC)wp,field);
        return (LRESULT)fieldBrush;
    case WM_ACTIVATE:
        if(firstFrameReady)scheduleEngines(w);
        if(LOWORD(wp)==WA_INACTIVE) permissions::dismiss();
        tooltip::hide(w);
        if(LOWORD(wp)!=WA_INACTIVE&&firstFrameReady&&IsWindowEnabled(w)&&(!lp||GetWindow((HWND)lp,GW_OWNER)!=w)){
            loadMarks();readTree();
            reloadHistory();
            if(library::visible()) library::filter();
            refresh(w);
        }
        break;
    case WM_SETCURSOR:
        if(reinterpret_cast<HWND>(wp)==w&&LOWORD(lp)==HTCLIENT){
            POINT cursor{};
            if(GetCursorPos(&cursor)&&ScreenToClient(w,&cursor)&&setDocumentCursor(w,cursor.x,cursor.y))
                return TRUE;
        }
        break;
    case WM_NCHITTEST:{
        POINT p{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)};
        ScreenToClient(w,&p);
        RECT r;
        GetClientRect(w,&r);
        if(full) return HTCLIENT;
        if(!IsZoomed(w)){
            bool left=p.x<px(4),right=p.x>=r.right-px(4);
            if(p.y<px(4)) return left?HTTOPLEFT:right?HTTOPRIGHT:HTTOP;
            if(p.y>=r.bottom-px(4)) return left?HTBOTTOMLEFT:right?HTBOTTOMRIGHT:HTBOTTOM;
            if(left||right) return left?HTLEFT:HTRIGHT;
        }
        return p.y<px(46)&&hit(p.x,p.y)<0?HTCAPTION:HTCLIENT;
    }
    case WM_MOVE: permissions::dismiss();session::mark(w); break;
    case document_tasks::wake: document_tasks::drain(w,tabs);return 0;
    case WM_TIMER:
        if(wp==viewportScrollTimer){
            auto& view=tabs[active].viewport;
            if(!view.scrollStarted||view.offset!=view.scrollFrame||IsIconic(w)){
                view.scrollStarted=0;
                KillTimer(w,viewportScrollTimer);
                return 0;
            }
            const double progress=std::min(1.0,double(GetTickCount64()-view.scrollStarted)/double(viewportScrollDuration));
            const double remaining=1.0-progress;
            const int target=std::clamp(view.scrollTarget,0,view.limit);
            view.offset=view.scrollFrame=std::clamp(int(std::lround(target+
                (view.scrollFrom-target)*remaining*remaining*remaining)),0,view.limit);
            if(progress>=1.0||view.offset==target){
                view.scrollStarted=0;
                KillTimer(w,viewportScrollTimer);
            }
            RECT content{};
            GetClientRect(w,&content);
            content.top=full?0:header?px(bookmarksBar?128:96):0;
            InvalidateRect(w,&content,FALSE);
            return 0;
        }
        if(wp==83){
            library::tickDownloads();
            if(!downloads::stopping()){KillTimer(w,83);PostMessage(w,WM_CLOSE,0,0);}
            return 0;
        }
        if(wp==81){ library::tickDownloads();maintainEngines(w);return 0; }
        if(wp==toolDrag::timer){toolDrag::tick(w);return 0;}
        if(wp==session::timer){session::save(w);return 0;}
        if(wp==loadingTimer){tickLoads(w,GetTickCount64());return 0;}
        if(wp==tooltip::timer){tooltip::fire(w);return 0;}
        if(wp==zoomHoverTimer){
            KillTimer(w,zoomHoverTimer);
            if(hover==zoomBadge&&pressed<0&&icons.zoomWidth){
                zoomExpanded=true;
                refresh(w);
            }
            return 0;
        }
        if(wp==zoomTimer){
            KillTimer(w,zoomTimer);
            if(hover>=zoomLess&&hover<=zoomMore) return 0;
            zoomExpanded=false;
            refresh(w);
            return 0;
        }
        if(wp==drag::scrollTimer){ drag::scroll(w); return 0; }
        if(wp==windows::checkTimer){ windows::check(w); return 0; }
        if(wp==2){
            float remaining=1-std::min(1.f,(GetTickCount64()-started)/145.f);
            progress=1-remaining*remaining*remaining;
            if(progress>=1) KillTimer(w,2);
            RECT strip{0,0,width,px(46)};
            if(header) InvalidateRect(w,&strip,FALSE);
            return 0;
        }
        if(wp==noticeTimer){
            if(!noticeStart||header||!full) return 0;
            auto elapsed=GetTickCount64()-noticeStart;
            if(!animations||elapsed>=2100) stopNotice(w);
            else SetTimer(w,noticeTimer,elapsed<1700?UINT(1700-elapsed):16,nullptr);
            RECT area=noticeBounds();
            InvalidateRect(w,&area,FALSE);
            return 0;
        }
        if(wp==hideTimer){
            if(!hidePending) return 0;
            cancelHide(w);
            POINT p;
            GetCursorPos(&p);
            ScreenToClient(w,&p);
            if(full&&!dropdown&&!permissions::visible()&&pressed<0&&GetCapture()!=w&&
               (p.x<0||p.x>=width||p.y<0||p.y>=px(104))) reveal(w,false);
            return 0;
        }
        break;
    case WM_MOUSEWHEEL:
        if(GET_KEYSTATE_WPARAM(wp)&MK_CONTROL){changeZoom(w,GET_WHEEL_DELTA_WPARAM(wp)>0?10:-10);return 0;}
        if(scrollDocumentWheel(w,lp,wp,(GET_KEYSTATE_WPARAM(wp)&MK_SHIFT)!=0,-1.f))return 0;
        if(!dropdown&&(internal()>=0||tabs[active].response)&&tabs[active].viewport.limit>0){
            auto& view=tabs[active].viewport;
            // Precision wheels and touchpads send fractions of a detent.
            int delta=view.wheelRemainder-GET_WHEEL_DELTA_WPARAM(wp)*px(88);
            view.wheelRemainder=delta%WHEEL_DELTA;
            const int steps=delta/WHEEL_DELTA;
            if(!steps)return 0;
            const bool moving=view.scrollStarted&&GetTickCount64()-view.scrollStarted<viewportScrollDuration&&
                view.offset==view.scrollFrame;
            const int base=moving?view.scrollTarget:view.offset;
            const int next=std::clamp(base+steps,0,view.limit);
            if(next!=base&&!animateViewportScroll(w,next)){
                view.offset=next;
                InvalidateRect(w,nullptr,FALSE);
            }
            return 0;
        }
        [[fallthrough]];
    case WM_MOUSEHWHEEL:{
        if(drag::state.moving) return 0;
        if(msg==WM_MOUSEHWHEEL&&scrollDocumentWheel(w,lp,wp,true,1.f))return 0;
        POINT p{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)};
        ScreenToClient(w,&p);
        if(dropdown&&p.y>=px(96)){
            if(GET_WHEEL_DELTA_WPARAM(wp)>0) topRow=std::max(0,topRow-1);
            else if(bottomRow(w)<int(results.size())) ++topRow;
            chosen=-1;
            invalidateResults(w);
            return 0;
        }
        if(header&&p.y>=0&&p.y<px(46)){
            static int delta=0;
            delta+=GET_WHEEL_DELTA_WPARAM(wp)*(msg==WM_MOUSEWHEEL?-1:1);
            if(abs(delta)>=WHEEL_DELTA){
                scrollTabs(w,delta/WHEEL_DELTA);
                delta%=WHEEL_DELTA;
            }
        }
        return 0;
    }
    case WM_NCMOUSEMOVE:{
        if(frozenCount){
            if(!overStrip(w)) releaseSlots(w);
            else{
                TRACKMOUSEEVENT t{sizeof(t),TME_NONCLIENT|TME_LEAVE,w,0};
                TrackMouseEvent(&t);
            }
        }
        break;
    }
    case WM_NCMOUSELEAVE:
        if(frozenCount&&!overStrip(w)) releaseSlots(w);
        break;
    case WM_MOUSEMOVE:
        if(moveScrollbarDrag(w,GET_X_LPARAM(lp),GET_Y_LPARAM(lp)))return 0;
        if(movingTool>=0){
            toolDrag::move(w,GET_X_LPARAM(lp),GET_Y_LPARAM(lp));
            SetCursor(LoadCursor(nullptr,IDC_SIZEALL));return 0;
        }
        if(drag::state.index>=0){
            drag::move(w,GET_X_LPARAM(lp),GET_Y_LPARAM(lp));
            return 0;
        }
        if(moveRangeInput(w,GET_X_LPARAM(lp),GET_Y_LPARAM(lp)))return 0;
        if(documentSelectionActive()){
            updateDocumentSelection(w,GET_X_LPARAM(lp),GET_Y_LPARAM(lp));
            return 0;
        }
        if(dropdown&&GET_Y_LPARAM(lp)>=px(96)){
            int row=rowAt(w,GET_X_LPARAM(lp),GET_Y_LPARAM(lp));
            if(row!=chosen){ chosen=row; invalidateResults(w); }
            if(row>=0) return 0;
        }
        if(msg==WM_MOUSEMOVE){
            auto hovered=documentLink(GET_X_LPARAM(lp),GET_Y_LPARAM(lp));
            if(!hovered.empty()&&!trackingLinkStatus){
                TRACKMOUSEEVENT track{sizeof(track),TME_LEAVE,w,0};
                trackingLinkStatus=TrackMouseEvent(&track)!=FALSE;
            }
            auto link=hovered.empty()?focusedDocumentLink():std::move(hovered);
            if(link!=linkStatus){
                linkStatus=std::move(link);
                RECT client{};GetClientRect(w,&client);
                RECT area{0,client.bottom-px(24),client.right,client.bottom};
                InvalidateRect(w,&area,FALSE);
            }
        }else{
            trackingLinkStatus=false;
            auto link=focusedDocumentLink();
            if(link!=linkStatus){
                linkStatus=std::move(link);
                RECT client{};GetClientRect(w,&client);
                RECT area{0,client.bottom-px(24),client.right,client.bottom};
                InvalidateRect(w,&area,FALSE);
            }
        }
        if(full&&!dropdown&&!permissions::visible()&&pressed<0){
            int y=GET_Y_LPARAM(lp);
            RECT area=noticeBounds();
            POINT point{GET_X_LPARAM(lp),y};
            if(y<px(104)) cancelHide(w);
            if(!header&&(y<px(8)||(noticeStart&&PtInRect(&area,point)))){
                reveal(w,true);
                TRACKMOUSEEVENT track{sizeof(track),TME_LEAVE,w,0};
                TrackMouseEvent(&track);
            }
            if(y>=px(104)) scheduleHide(w);
        }
        [[fallthrough]];
    case WM_MOUSELEAVE:{
        if(full&&!dropdown&&msg==WM_MOUSELEAVE&&pressed<0){
            POINT p;
            GetCursorPos(&p);
            ScreenToClient(w,&p);
            if(p.x<0||p.x>=width||p.y<0||p.y>=px(104)) scheduleHide(w);
            else cancelHide(w);
        }
        if(frozenCount&&!overStrip(w)) releaseSlots(w);
        int next=msg==WM_MOUSELEAVE?-1:hit(GET_X_LPARAM(lp),GET_Y_LPARAM(lp));
        if(next==zoomBadge&&!zoomExpanded&&hover!=zoomBadge)
            SetTimer(w,zoomHoverTimer,180,nullptr);
        if(zoomExpanded){
            if(next>=zoomLess&&next<=zoomMore) KillTimer(w,zoomTimer);
            else if(hover>=zoomLess&&hover<=zoomMore) SetTimer(w,zoomTimer,350,nullptr);
        }
        if(next!=hover){
            hover=next;
            TRACKMOUSEEVENT track{sizeof(track),TME_LEAVE,w,0};
            if(next>=0||full) TrackMouseEvent(&track);
            RECT r{0,0,width,px(96)};
            InvalidateRect(w,&r,FALSE);
        }
        return 0;
    }
    case WM_RBUTTONUP:{
        int x=GET_X_LPARAM(lp),y=GET_Y_LPARAM(lp);
        if(header&&y<px(46)){
            int id=hit(x,y);
            if(id>=tabBase){
                dismiss(w); POINT pt{x,y}; ClientToScreen(w,&pt);
                tabMenu(w,(id-tabBase)/3,pt);
            }
            return 0;
        }
        if(!header||y>=px(96)){
            POINT pt{x,y};
            ClientToScreen(w,&pt);
            auto url=documentLink(x,y);
            dismiss(w);
            if(url.empty())pageMenu(w,pt);
            else linkMenu(w,pt,std::move(url));
        }else if(y>=px(46)&&x>addressEnd+px(106)){
            dismiss(w);
            POINT pt{x,y};
            ClientToScreen(w,&pt);
            int id=hit(x,y);
            customize(w,pt,id>=toolBase&&id<toolBase+shown?id-toolBase:-1);
        }
        return 0;
    }
    case WM_CANCELMODE:
        scrollbarDrag.reset();
        if(GetCapture()==w) ReleaseCapture();
        cancelRangeInput();
        endDocumentSelection();
        pendingDocumentLink.clear();pendingLinkContext=false;
        pressedFormTab=0;pressedFormNode=0;pressedFormIndex=-1;pressedFormPage.reset();pressedFormDocument.reset();
        break;
    case WM_CAPTURECHANGED:
        scrollbarDrag.reset();
        toolDrag::cancel(w);
        drag::cancel(w);
        cancelRangeInput();
        endDocumentSelection();
        pendingDocumentLink.clear();pendingLinkContext=false;
        pressedFormTab=0;pressedFormNode=0;pressedFormIndex=-1;pressedFormPage.reset();pressedFormDocument.reset();
        pressed=-1;
        return 0;
    case WM_MBUTTONDOWN:
    case WM_LBUTTONDOWN:{
        int x=GET_X_LPARAM(lp), y=GET_Y_LPARAM(lp);
        if(drag::state.index>=0) return 0;
        if(header&&y<px(96))clearDocumentFocus(w);
        if(library::visible()) library::hide();
        int row=rowAt(w,x,y);
        if(row>=0){ chosen=row; accept(w); return 0; }
        if(msg==WM_LBUTTONDOWN&&beginScrollbarDrag(w,x,y))return 0;
        pressedFormTab=0;pressedFormNode=0;pressedFormIndex=-1;pressedFormPage.reset();pressedFormDocument.reset();
        if(msg==WM_LBUTTONDOWN){
            int control=formControlAt(x,y);
            if(control>=0&&tabs[active].response&&tabs[active].response->document){
                const auto& doc=*tabs[active].response->document;
                if(size_t(control)<doc.items.size()){
                    pressedFormTab=tabs[active].uid;
                    pressedFormNode=doc.items[control].domNodeId;
                    pressedFormIndex=control;
                    pressedFormPage=tabs[active].response;
                    pressedFormDocument=tabs[active].response->document;
                }
            }
        }
        bool newContext=false;
        auto url=documentLink(x,y,&newContext);
        dismiss(w);
        if(msg==WM_LBUTTONDOWN&&beginRangeInput(w,x,y))return 0;
        if(!url.empty()){
            clearDocumentSelection(w);
            if(msg==WM_MBUTTONDOWN){
                newTab(w,false,tabs[active].privateMode);
                navigate(w,std::move(url));
                return 0;
            }
            pendingDocumentLink.clear();pendingLinkContext=false;
            if(beginDocumentSelection(w,x,y)){
                pendingDocumentLink=std::move(url);pendingLinkContext=newContext;
                SetFocus(w);SetCapture(w);return 0;
            }
            if(newContext)newTab(w,false,tabs[active].privateMode);
            navigate(w,std::move(url));
            return 0;
        }
        if(msg==WM_LBUTTONDOWN&&pressedFormIndex>=0){
            // Let the matching mouse-up activate the control or its label.
            clearDocumentSelection(w);
            SetFocus(w);
            pressed=-1;
            SetCapture(w);
            return 0;
        }
        if(msg==WM_LBUTTONDOWN&&(!header||y>=px(96))){
            int element=tabIndexElementAt(x,y);
            if(element>=0){clearDocumentSelection(w);focusDocumentElement(w,element);return 0;}
        }
        if(msg==WM_LBUTTONDOWN&&(!header||y>=px(96))){
            clearDocumentSelection(w);
            pendingDocumentLink.clear();pendingLinkContext=false;
            if(beginDocumentSelection(w,x,y)){
                SetFocus(w);SetCapture(w);return 0;
            }
        }
        if(msg==WM_LBUTTONDOWN&&(!header||y>=px(96))){
            for(auto& a:links) if(PtInRect(&a.r,{x,y})){
                if(internal()==10&&a.id>=100&&a.id<108){
                    toolDrag::begin(w,a.id-100,x,y,false);
                }else pageClick(w,a.id,a.value);
                return 0;
            }
        }
        pressed=hit(x,y);
        if(internal()==10&&msg==WM_LBUTTONDOWN&&pressed>=toolBase&&pressed<toolBase+shown){
            toolDrag::begin(w,toolTarget(x,y)-100,x,y,true);
            pressed=-1;return 0;
        }
        if(pressed>=tabBase&&(pressed-tabBase)%3==0&&msg==WM_LBUTTONDOWN&&(wp&(MK_CONTROL|MK_SHIFT))){
            selectTabs(w,(pressed-tabBase)/3,wp&MK_SHIFT); pressed=-1;return 0;
        }
        if(msg==WM_LBUTTONDOWN&&pressed>=tabBase&&(pressed-tabBase)%3==0)
            drag::begin((pressed-tabBase)/3,x,y);
        if(pressed>=0) SetCapture(w);
        else if(msg==WM_LBUTTONDOWN) SetFocus(header&&y<px(96)&&x>=px(8)&&x<addressEnd?edit:w);
        return 0;
    }
    case WM_MBUTTONUP:
    case WM_LBUTTONUP:{
        if(msg==WM_LBUTTONUP&&scrollbarDrag){
            moveScrollbarDrag(w,GET_X_LPARAM(lp),GET_Y_LPARAM(lp));
            cancelScrollbarDrag(w);
            return 0;
        }
        Identity downTab=0;
        web::DomNodeId downNode=0;
        int downIndex=-1;
        std::shared_ptr<net::Page> downPage;
        std::shared_ptr<const web::Document> downDocument;
        if(msg==WM_LBUTTONUP){
            downTab=pressedFormTab;downNode=pressedFormNode;downIndex=pressedFormIndex;
            downPage=pressedFormPage;downDocument=pressedFormDocument;
            pressedFormTab=0;pressedFormNode=0;pressedFormIndex=-1;pressedFormPage.reset();pressedFormDocument.reset();
        }
        if(movingTool>=0){
            int from=movingTool,to=toolTarget(GET_X_LPARAM(lp),GET_Y_LPARAM(lp))-100;
            bool dragged=toolDrag::active;
            ReleaseCapture();
            if(to==from&&!dragged) pageClick(w,100+from,L"");
            else if(dragged&&to!=from&&to>=0&&to<8){
                if((status[order[from]]==2)!=(status[order[to]]==2))
                    status[order[from]]=status[order[to]]==2?2:1;
                int v=order[from];order.erase(order.begin()+from);order.insert(order.begin()+to,v);
                preferences(w);
            }
            InvalidateRect(w,nullptr,FALSE);return 0;
        }
        int id=pressed;
        if(msg==WM_MBUTTONUP&&drag::state.index>=0) return 0;
        if(msg==WM_LBUTTONUP&&drag::state.moving){
            drag::move(w,GET_X_LPARAM(lp),GET_Y_LPARAM(lp));
            auto gesture=drag::state;
            ReleaseCapture();
            drag::finish(w,gesture);
            return 0;
        }
        if(msg==WM_LBUTTONUP&&endRangeInput(w,GET_X_LPARAM(lp),GET_Y_LPARAM(lp)))return 0;
        if(msg==WM_LBUTTONUP&&documentSelectionActive()){
            updateDocumentSelection(w,GET_X_LPARAM(lp),GET_Y_LPARAM(lp));
            bool selected=documentSelectionExtended();
            auto pending=std::move(pendingDocumentLink);
            pendingDocumentLink.clear();
            bool pendingContext=pendingLinkContext;
            pendingLinkContext=false;
            endDocumentSelection();
            if(GetCapture()==w)ReleaseCapture();
            if(!selected&&!pending.empty()){
                bool newContext=false;
                auto url=documentLink(GET_X_LPARAM(lp),GET_Y_LPARAM(lp),&newContext);
                if(url==pending){
                    if(newContext||pendingContext)newTab(w,false,tabs[active].privateMode);
                    navigate(w,std::move(url));
                }
            }
            return 0;
        }
        ReleaseCapture();
        if(msg==WM_LBUTTONUP){
            POINT local{};
            int control=formControlAt(GET_X_LPARAM(lp),GET_Y_LPARAM(lp),&local);
            bool sameTarget=false;
            if(control>=0&&downTab==tabs[active].uid&&downPage&&tabs[active].response==downPage&&
               tabs[active].response->document){
                const auto& doc=*tabs[active].response->document;
                if(size_t(control)<doc.items.size())
                    sameTarget=downNode?doc.items[control].domNodeId==downNode:
                        downDocument.get()==&doc&&control==downIndex;
            }
            if(control>=0&&sameTarget){
                auto type=downPage->document->items[control].control;
                focusFormControl(w,control);
                if(type==web::Control::Text||type==web::Control::TextArea)return 0;
                if(activateFormControl(control,local)){
                    InvalidateRect(w,nullptr,FALSE);
                    return 0;
                }
                if(openSelectMenu(w,control,GET_X_LPARAM(lp),GET_Y_LPARAM(lp)))return 0;
                if(resetForm(w,control))return 0;
                if(submitForm(w,control))return 0;
            }
        }
        if(id<0||id!=hit(GET_X_LPARAM(lp),GET_Y_LPARAM(lp))) return 0;
        if(id>=tabBase){
            int index=(id-tabBase)/3, part=(id-tabBase)%3;
            if(index>=count()) return 0;
            if(msg==WM_MBUTTONUP||part==1) closeTab(w,index);
            else if(part==2){ session::mark(w); tabs[index].muted=!tabs[index].muted; refresh(w); }
            else switchTab(w,index);
        } else if(msg==WM_LBUTTONUP){
            if(id>=toolBase&&id<toolBase+shown){
                toolAction(w,buttons[id-toolBase]);return 0;
            }
            switch(id){
            case 38:{
                POINT p{width-px(49),px(92)};ClientToScreen(w,&p);
                std::vector<MenuRow> items;
                for(auto& row:net::cacheSnapshot(tabs[active].cache,true).log)items.push_back({1,row.name,row.time});
                if(items.empty())items.push_back({1,L"No HTTP requests yet",L""});
                trackPopup(w,p,std::move(items),370,true);break;
            }
            case 36:{ POINT p{width-px(76+logWidth()),px(92)};ClientToScreen(w,&p);overflowMenu(w,p);break; }
            case back: travel(w,true); break;
            case forward: travel(w,false); break;
            case reload: reloadPage(w);break;
            case permissions::button:permissions::toggle(w);break;
            case selector: changeMode(w,(mode+1)%4); break;
            case 0: PostMessage(w,WM_CLOSE,0,0); break;
            case prev: case nextTab: scrollTabs(w,id==prev?-1:1); break;
            case 1: if(full){ fullscreen(w); break; } ShowWindow(w,IsZoomed(w)?SW_RESTORE:SW_MAXIMIZE); break;
            case 2: ShowWindow(w,SW_MINIMIZE); break;
            case add: newTab(w); break;
            case goAction: SetFocus(edit); accept(w); break;
            case globeAction: SetFocus(edit); suggest(w); break;
            case installAction:
                MessageBox(w,L"PWA installation requires a web renderer.",L"Install app",MB_OK);
                break;
            case zoomLess: changeZoom(w,-10); break;
            case zoomMore: changeZoom(w,10); break;
            case zoomBadge:
                zoomExpanded=true;
                SetTimer(w,zoomTimer,2000,nullptr);
                refresh(w);
                break;
            case star: toggleMark(w); break;
            case menu: showMenu(w); break;
            }
        }
        return 0;
    }
    case WM_ERASEBKGND:{
        // Before the first paint, the compositor may request a background only.
        // Later paints already cover their dirty region, including overlays.
        if(!firstFrameReady) return DefWindowProc(w,msg,wp,lp);
        return 1;
    }
    case WM_PAINT:{
        auto cpu=cpuTime();
        PAINTSTRUCT ps;
        HDC dc=BeginPaint(w,&ps);
        RECT r=ps.rcPaint;
        if(header){
            if(r.top<px(96)) paintHeader(w,dc);
            r.top=std::max<int>(r.top,px(96));
        }
        if(r.bottom>r.top) paintContent(w,dc,r);
        EndPaint(w,&ps);
        tabs[active].cpuTicks+=cpuTime()-cpu;
        if(!IsRectEmpty(&ps.rcPaint)) firstFrameReady=true;
        return 0;
    }
    case WM_ENDSESSION: if(wp) session::save(w,true); return 0;
    case WM_DESTROY:
        document_tasks::clear(w);
        browser().events.clear();
        releasePageFont();tooltip::hide(w);
        session::save(w,true);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProc(w,msg,wp,lp);
}
