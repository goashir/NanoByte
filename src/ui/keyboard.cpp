#include "permissions.h"
#include "controls.h"
#include "../navigation.h"
#include "../drag.h"

namespace {
bool scrollDocumentKey(HWND window,WPARAM key,bool backwards){
    if(internal()<0&&!tabs[active].response)return false;
    RECT client{};GetClientRect(window,&client);
    int start=full?0:(header?px(bookmarksBar?128:96):0);
    int viewport=std::max(0,int(client.bottom)-start);
    int next=tabs[active].viewport.offset;
    switch(key){
    case VK_UP: next-=px(48);break;
    case VK_DOWN: next+=px(48);break;
    case VK_PRIOR: next-=std::max(px(48),viewport-px(48));break;
    case VK_NEXT: next+=std::max(px(48),viewport-px(48));break;
    case VK_HOME: next=0;break;
    case VK_END: next=tabs[active].viewport.limit;break;
    case VK_SPACE: next+=backwards?-std::max(px(48),viewport-px(48)):std::max(px(48),viewport-px(48));break;
    default:return false;
    }
    auto& view=tabs[active].viewport;
    next=std::clamp(next,0,view.limit);
    if(next!=view.offset){
        view.offset=next;
        RECT area{0,start,client.right,client.bottom};
        InvalidateRect(window,&area,FALSE);
    }
    return true;
}
}
void runLoop(HWND w){
    MSG m;
    while(GetMessage(&m,nullptr,0,0)>0){
        wchar_t rootClass[32]{};
        if(m.hwnd&&GetAncestor(m.hwnd,GA_ROOT)!=w&&
           GetClassName(GetAncestor(m.hwnd,GA_ROOT),rootClass,32)&&
           wcscmp(rootClass,L"NanoBytePageSource")==0){
            TranslateMessage(&m);
            DispatchMessage(&m);
            continue;
        }
        if(permissions::relay(w,m)) continue;
        tooltip::relay(w,m);
        if(drag::state.index>=0&&(m.message==WM_KEYDOWN||m.message==WM_SYSKEYDOWN)){
            ReleaseCapture();
            if(m.wParam==VK_ESCAPE) continue;
        }
        if(movingTool>=0&&m.message==WM_KEYDOWN){ReleaseCapture();InvalidateRect(w,nullptr,FALSE);if(m.wParam==VK_ESCAPE) continue;}
        if(m.message==WM_SYSKEYDOWN&&(GetKeyState(VK_MENU)&0x8000)){
            if(m.wParam=='D'){reveal(w,true);SetFocus(edit);SendMessage(edit,EM_SETSEL,0,-1);continue;}
            if(m.wParam==VK_LEFT||m.wParam==VK_RIGHT){travel(w,m.wParam==VK_LEFT);continue;}
            if(m.wParam>='1'&&m.wParam<='9'){
                int i=m.wParam=='9'?count()-1:int(m.wParam-'1');
                if(i<count()) switchTab(w,i);
                continue;
            }
        }
        if(m.message==WM_KEYDOWN){
            bool ctrl=GetKeyState(VK_CONTROL)&0x8000,shift=GetKeyState(VK_SHIFT)&0x8000;
            if(ctrl&&!shift&&m.wParam=='C'&&m.hwnd==w&&copyDocumentSelection(w))continue;
            if(m.hwnd==w&&!ctrl&&!(GetKeyState(VK_MENU)&0x8000)&&!library::visible()&&
               (m.wParam==VK_APPS||(shift&&m.wParam==VK_F10))){
                POINT anchor{};
                auto url=focusedDocumentLink(&anchor);
                if(url.empty())GetCursorPos(&anchor);
                else ClientToScreen(w,&anchor);
                if(url.empty())pageMenu(w,anchor);
                else linkMenu(w,anchor,std::move(url));
                continue;
            }
            if(internal()==2&&!library::visible()){
                if(ctrl&&m.wParam=='F'){pageClick(w,searchSettings,L"");continue;}
                if(settingsTyping&&m.hwnd==w&&m.wParam==VK_ESCAPE){
                    settingsTyping=false;settingsQuery.clear();InvalidateRect(w,nullptr,FALSE);continue;
                }
            }
            if((m.hwnd==w||m.hwnd==edit)&&!library::visible()&&m.wParam==VK_F3){
                findDocumentText(w,{},shift,false);
                continue;
            }
            if(ctrl&&!shift&&(m.hwnd==w||m.hwnd==edit)&&!library::visible()&&m.wParam=='F'){
                Prompt query{L"Find in page",documentFindQuery()};
                if(prompt(w,query))findDocumentText(w,std::move(query.value),false,true);
                continue;
            }
            bool addressIntoPage=m.hwnd==edit&&m.wParam==VK_TAB&&!shift&&!dropdown;
            if(!ctrl&&!(GetKeyState(VK_MENU)&0x8000)&&!library::visible()&&
               (m.hwnd==w||isFormEditor(m.hwnd)||addressIntoPage)&&
               handleDocumentKey(w,m.wParam,shift))continue;
            if(m.hwnd==w&&!ctrl&&!(GetKeyState(VK_MENU)&0x8000)&&!library::visible()&&
               scrollDocumentKey(w,m.wParam,shift))continue;
            if(m.wParam==VK_F5||(ctrl&&m.wParam=='R')){
                if(!(m.lParam&(1L<<30))) reloadPage(w,ctrl&&m.wParam==VK_F5);
                continue;
            }
            if(m.wParam==VK_ESCAPE&&!dropdown&&!mode&&!library::visible()&&tabs[active].load){
                stopLoading(w);
                continue;
            }
            if(m.wParam==VK_F6){
                if(GetFocus()==edit) SetFocus(w);
                else {reveal(w,true);SetFocus(edit);SendMessage(edit,EM_SETSEL,0,-1);}
                continue;
            }
            if(ctrl&&shift){
                if(m.wParam=='N'){launchWindow(w,L"--restore");continue;}
                if(m.wParam=='P'){launchWindow(w,L"--private");continue;}
                if(m.wParam=='B'){bookmarksBar=!bookmarksBar;preferences(w);continue;}
                if(m.wParam=='A'){openPage(w,6);continue;}
                if(m.wParam=='K'){reveal(w,true);SetFocus(edit);SendMessage(edit,EM_SETSEL,0,-1);changeMode(w,2);continue;}
                if(m.wParam==VK_NEXT||m.wParam==VK_PRIOR){
                    int to=std::clamp(active+(m.wParam==VK_NEXT?1:-1),0,count()-1);
                    std::swap(tabs[active],tabs[to]);activate(w,to);continue;
                }
            }
            if(ctrl&&m.wParam=='N'){launchWindow(w,privateWindow?L"--private":L"--new");continue;}
            if(m.hwnd==edit&&shift&&m.wParam==VK_DELETE&&dropdown){removeSuggestion(w);continue;}
            if(m.hwnd==edit&&ctrl&&m.wParam==VK_RETURN){
                auto q=inputText();
                DWORD a=0,b=0;SendMessage(edit,EM_GETSEL,(WPARAM)&a,(LPARAM)&b);
                if(a&&b==q.size()) q.resize(a);
                if(!q.empty()) navigate(w,L"https://www."+q+L".com/");
                continue;
            }
        }
        if(library::keys(m)) continue;
        if(m.message==WM_KEYDOWN&&!(GetKeyState(VK_MENU)&0x8000)){
            if(GetKeyState(VK_CONTROL)&0x8000){
                if(library::visible()&&(wcschr(L"DTWPL123456789",wchar_t(m.wParam))||
                   m.wParam==VK_TAB||m.wParam==VK_NEXT||m.wParam==VK_PRIOR||
                   (m.wParam>=VK_NUMPAD1&&m.wParam<=VK_NUMPAD9))) library::hide();
            }
            if(library::visible()&&m.wParam==VK_F11) library::hide();
        }
        if(m.message==WM_KEYDOWN&&m.hwnd==w&&(GetKeyState(VK_CONTROL)&0x8000)&&m.wParam==VK_DOWN&&
           (internal()>=0||tabs[active].response)){
            tabs[active].viewport.offset=tabs[active].viewport.limit;InvalidateRect(w,nullptr,FALSE);continue;
        }
        if(m.message==WM_KEYDOWN&&m.hwnd==edit){
            bool ctrl=GetKeyState(VK_CONTROL)&0x8000;
            if(m.wParam==VK_DOWN||m.wParam==VK_UP){
                int direction=m.wParam==VK_DOWN?1:-1;
                if(ctrl) changeMode(w,(mode+direction+4)%4);
                else moveChoice(w,direction);
                continue;
            }
            if(m.wParam==VK_ESCAPE){
                if(dropdown) dismiss(w);
                else if(mode){ activate(w,active); }
                continue;
            }
            if(m.wParam==VK_RETURN){ accept(w); continue; }
        }
        if(m.message==WM_KEYDOWN && m.wParam==VK_F11){
            if(!(m.lParam&(1L<<30))) fullscreen(w);
            continue;
        }
        if(m.message==WM_KEYDOWN && (GetKeyState(VK_CONTROL)&0x8000) &&
           !(GetKeyState(VK_MENU)&0x8000)){
            bool shift=GetKeyState(VK_SHIFT)&0x8000;
            switch(m.wParam){
            case VK_OEM_PLUS: case VK_ADD: changeZoom(w,10); continue;
            case VK_OEM_MINUS: case VK_SUBTRACT: changeZoom(w,-10); continue;
            case '0': case VK_NUMPAD0: changeZoom(w,0); continue;
            case 'U': if(!shift)viewPageSource(w); continue;
            case 'P': if(!shift)printPage(w); continue;
            case 'D': bookmarkEditor(w); continue;
            case 'T': newTab(w,shift); continue;
            case 'W': case VK_F4: closeTab(w,active); session::save(w); continue;
            case 'A':
                if(m.hwnd==w&&selectAllDocumentText(w))continue;
                [[fallthrough]];
            case 'L':
                reveal(w,true);
                SetFocus(edit);
                SendMessage(edit,EM_SETSEL,0,-1);
                if(m.wParam=='L') suggest(w);
                continue;
            case VK_TAB: case VK_NEXT: case VK_PRIOR:{
                bool back=m.wParam==VK_PRIOR||(m.wParam==VK_TAB&&shift);
                switchTab(w,(active+count()+(back?-1:1))%count());
                continue;
            }
            }
            auto key=m.wParam;
            if(key>=VK_NUMPAD1&&key<=VK_NUMPAD9) key=key-VK_NUMPAD1+'1';
            if(key>='1'&&key<='9'){
                int index=key=='9'?count()-1:int(key-'1');
                if(index<count())switchTab(w,index);
                continue;
            }
        }
        if(m.message==WM_KEYDOWN && m.wParam==VK_RETURN) continue;
        TranslateMessage(&m);
        DispatchMessage(&m);
    }
}
