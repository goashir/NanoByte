#include "ui/permissions.h"
#include "navigation.h"
#include "ui/controls.h"

HBRUSH fieldBrush=CreateSolidBrush(field);
HWND edit;
HFONT ui, headingFont;
int dpi=96, width, addressEnd, hover=-1;
Typography typeface;
bool privateWindow=false,overflow=false;
std::vector<int> order{0,1,2,3,4,5,6,7};
int mode=0, shown=0, engine=0;
std::vector<int> buttons={0,1};
int status[8]={2,2}; // absent, disabled, enabled
void applyTools(HWND w,bool save){
    buttons.clear();
    for(int i:order) if(status[i]==2) buttons.push_back(i);
    if(save&&!privateWindow){
        std::ofstream out(markFile().parent_path()/L"toolbar.txt");
        for(int value:status) out<<value<<' ';
    }
    hover=-1;
    layout(w);
}
void layout(HWND window) {
    RECT r;
    GetClientRect(window,&r);
    width=r.right;
    shown=std::min(int(buttons.size()),std::max(0,(width-px(490+logWidth()))/px(36)));
    overflow=shown<int(buttons.size());
    if(overflow&&shown) --shown;
    addressEnd=width-px(logWidth()+(shown||overflow?175+36*(shown+int(overflow)):164));
    placeAddress();
    InvalidateRect(window,nullptr,FALSE);
}
void scale(HWND window) {
    dpi=GetDpiForWindow(window);
    HFONT old=ui;
    typeface.update();
    resetPageFont();
    ui=typeface.create(2);
    for(auto& tab:tabs)tab.viewport.measuredWidth=0;
    SendMessage(edit,WM_SETFONT,(WPARAM)ui,FALSE);
    DeleteObject(old);
    DeleteObject(headingFont);
    headingFont=typeface.create(14);
    layout(window);
}
void refresh(HWND w){
    placeAddress();
    RECT r{0,0,width,px(96)};
    InvalidateRect(w,&r,FALSE);
}
bool zoomExpanded=false;
AddressIcons icons;
PageKind pageKind(){
    if((mode==3&&engine==0)||tabs[active].googleSearch) return PageKind::Google;
    auto& value=tabs[active].address;
    if(value.empty()||value==L"about:home"||value==L"about:newtab") return PageKind::Home;
    auto protocol=value.find(L"://");
    auto start=protocol==value.npos?0:protocol+3;
    auto domain=value.substr(start,value.find_first_of(L"/:?#",start)-start);
    for(auto& c:domain) c=wchar_t(towlower(c));
    if(domain==L"google.com"||domain.ends_with(L".google.com")||domain==L"google")
        return PageKind::Google;
    if(protocol!=value.npos||domain==L"localhost"||
        (domain.find(L'.')!=domain.npos&&domain.find(L' ')==domain.npos)) return PageKind::Site;
    return PageKind::Home;
}
std::wstring markAddress(){
    auto& value=tabs[active].address;
    if(!value.empty()) return value;
    return mode==3?L"https://www.google.com/":L"about:home";
}
void placeAddress(){
    if(!edit||!addressEnd) return;
    icons.kind=pageKind();
    icons.saved=marks().contains(markAddress());
    int pageAction=icons.kind==PageKind::Home?goAction:
                   icons.kind==PageKind::Google?globeAction:installAction;
    bool showStar=icons.saved||icons.kind==PageKind::Site;
    icons.primary=showStar?star:-1;
    icons.secondary=pageAction;
    icons.zoomRight=showStar?31:7;
    icons.zoomWidth=zoomExpanded?98:tabs[active].zoom!=100?50:0;
    icons.actionOffset=(showStar?41:17)+(icons.zoomWidth?icons.zoomWidth+5:0);
    icons.left=mode?98:permissions::indicated()?79:GetWindowTextLength(edit)?45:20;
    int left=px(icons.left);
    int W=std::max(1,addressEnd-left-px(icons.actionOffset+20));
    RECT r{};
    GetWindowRect(edit,&r);
    MapWindowPoints(nullptr,GetParent(edit),reinterpret_cast<POINT*>(&r),2);
    if(r.left!=left||r.top!=px(61)||r.right-r.left!=W||r.bottom-r.top!=px(21))
    {
        SetWindowPos(edit,nullptr,left,px(61),W,px(21),SWP_NOZORDER|SWP_NOACTIVATE|SWP_NOREDRAW);
        InvalidateRect(edit,nullptr,FALSE);
    }
}
void changeZoom(HWND w,int delta){
    session::mark(w);
    int& zoom=tabs[active].zoom;
    zoom=delta?std::clamp(zoom+delta,30,300):100;
    if(zoomExpanded) SetTimer(w,zoomTimer,350,nullptr);
    reveal(w,true);
    refresh(w);
    if(tabs[active].response)InvalidateRect(w,nullptr,FALSE);
}
std::wstring inputText(){
    std::wstring s;
    s.resize(GetWindowTextLength(edit)+1);
    int n=GetWindowText(edit,s.data(),int(s.size()));
    s.resize(n);
    return s;
}
void saveAddress(){
    if(mode!=2) tabs[active].address=inputText();
}
bool bookmarksBar=false;
void changeMode(HWND w,int value){
    mode=value;
    saveAddress();
    layout(w);
    SetFocus(edit);
    suggest(w);
}
int hit(int x,int y) {
    if(!header||x<0||x>=width||y<0) return -1;
    if(y>=px(46)){
        if(abs(y-px(71))>px(16)) return -1;
        if(icons.primary==star&&abs(x-addressEnd+px(17))<=px(12)) return star;
        int offset=addressEnd-x-px(icons.zoomRight);
        if(icons.zoomWidth&&offset>=0&&offset<px(icons.zoomWidth)){
            if(zoomExpanded&&offset<px(24)) return zoomMore;
            if(zoomExpanded&&offset>=px(74)) return zoomLess;
            return zoomBadge;
        }
        if(abs(x-addressEnd+px(icons.actionOffset))<=px(12)) return icons.secondary;
        for(int i=0;i<3;i++)
            if(abs(x-addressEnd-px(22+i*34))<=px(16)) return back+i;
        if(permissions::indicated()&&x>=px(43)&&x<px(77)) return permissions::button;
        if(icons.left>20&&x>=px(10)&&x<px(mode?94:42)) return selector;
        if(logWidth()&&x>=width-px(157)&&x<width-px(49))return 38;
        if(overflow&&abs(x-width+px(76+logWidth()))<=px(16)) return 36;
        for(int i=0;i<shown;i++) if(abs(x-width+px(toolOffset(i)))<=px(16)) return toolBase+i;
        return abs(x-width+px(27))<=px(16)?menu:-1;
    }
    if(x>=width-px(138)) return (width-1-x)/px(46);
    Strip s;
    if(x>=plusX(s)&&x<plusX(s)+px(32)) return add;
    for(int j=0;j<s.visible;++j){
        int i=s.index(j);
        if(i<0) continue;
        auto p=position(s,j);
        float gap=p.left+p.size-x;
        if(x>=p.left&&gap>0)
            return tabBase+3*i+(gap<=px(31)?1:tabs[i].showSound&&gap<=px(55)?2:0);
    }
    if(s.overflow&&x<s.left) return prev;
    if(s.overflow&&x>=s.right&&x<s.plus) return nextTab;
    return -1;
}
