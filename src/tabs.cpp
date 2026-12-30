#include "ui/permissions.h"
#include "navigation.h"
#include "engine/network.h"
#include "drag.h"
#include "ui/controls.h"

Identity newIdentity(){
    GUID g{};
    if(FAILED(CoCreateGuid(&g))) std::terminate();
    Identity id;
    memcpy(&id,g.Data4,sizeof(id));
    return id;
}
WindowState& browser(){ static WindowState state; return state; }
int first=0, pressed=-1;
bool follow=true;
// Freeze only the geometry. The tab vector always determines the packed order.
int frozenCount=0;
std::vector<Position> origins;
float oldPlus=0, progress=1;
ULONGLONG started=0;
Position position(const Strip& s,int j){
    float x=float(s.left+j*s.step), size=float(s.step);
    int i=s.index(j);
    if(progress>=1||i<0) return {x,size};
    Position from=origins[i];
    if(!from.size) from={x+size*.12f,size*.88f};
    return {from.left+(x-from.left)*progress,from.size+(size-from.size)*progress};
}
float plusX(const Strip& s){ return oldPlus+(s.plus-oldPlus)*progress; }
void snapshot(){
    Strip s;
    std::vector<Position> current(count());
    for(int j=0;j<s.visible;++j)
        if(s.index(j)>=0) current[s.index(j)]=position(s,j);
    oldPlus=plusX(s);
    origins.swap(current);
}
void animate(HWND w){
    frozenCount=0;
    follow=true;
    origins.resize(count());
    started=GetTickCount64();
    progress=animations&&SetTimer(w,2,15,nullptr)?0.f:1.f;
}
bool overStrip(HWND w){
    POINT p;
    GetCursorPos(&p);
    ScreenToClient(w,&p);
    return header&&p.y>=0&&p.y<px(46)&&p.x>=0&&p.x<width-px(138);
}
void releaseSlots(HWND w){
    if(!frozenCount) return;
    snapshot();
    animate(w);
    hover=-1;
    InvalidateRect(w,nullptr,FALSE);
}
void mapTabs(){
    stripMap.clear();
    std::set<std::pair<bool,std::wstring>> seen;
    for(int i=0;i<count();i++){
        auto& t=tabs[i];
        if(!t.group.empty()&&t.collapsed&&!seen.emplace(t.privateMode,t.group).second) continue;
        stripMap.push_back(i);
    }
    if(int(stripMap.size())==count()) stripMap.clear();
}
int mostRecent(int fallback){
    for(int i=0;i<count();++i) if(tabs[i].used>tabs[fallback].used) fallback=i;
    return fallback;
}
void sleepTab(HWND w,int i){
    if(i==active) return;
    auto& t=tabs[i];
    t.load={};
    if(t.response)t.response->cancel.request_stop();
    t.response.reset();
    t.viewport.blocks.clear();
    t.viewport.blocks.shrink_to_fit();
    t.worker.reset();
    t.permissions.clear();
    t.sleeping=true;
    browser().events.emit({EventType::Sleeping,t.uid});
    std::vector<unsigned>().swap(t.preview);
    t.back.shrink_to_fit(); t.forward.shrink_to_fit();
    refresh(w);
}
namespace {
enum class TabFocus { Address, Content };
void activateTab(HWND w,int index,TabFocus focus){
    permissions::dismiss();
    auto& serial=browser().activity;
    tabs[index].used=++serial;
    bool waking=tabs[index].sleeping;
    tabs[index].sleeping=false;
    if(tabs[index].collapsed){
        for(int k=0;k<index;k++) if(tabs[index].sameGroup(tabs[k])){
            for(auto& t:tabs) if(t.sameGroup(tabs[index])) t.collapsed=false;
            break;
        }
    }
    if(!std::is_partitioned(tabs.begin(),tabs.end(),[](auto& t){return t.pinned;})){
        std::stable_partition(tabs.begin(),tabs.end(),[](auto& t){return t.pinned;});
        index=int(std::find_if(tabs.begin(),tabs.end(),[serial](auto& t){return t.used==serial;})-tabs.begin());
        progress=1;
    }
    mapTabs();
    session::mark(w);
    KillTimer(w,zoomTimer);
    zoomExpanded=false;
    dismiss(w);
    // Closing the last visible tab can leave the old index outside tabs.
    active=index;
    browser().events.emit({EventType::Activated,tabs[index].uid});
    if(mode){ mode=0; layout(w); }
    syncing=true;
    for(auto& t:tabs) t.selected=false;
    InvalidateRect(w,nullptr,FALSE);
    follow=true;
    reveal(w,true);
    hover=-1;
    if(focus==TabFocus::Content||GetFocus()==edit)SetFocus(w);
    auto value=tabs[active].address;
    SetWindowText(edit,value.c_str());
    syncing=false;
    if(waking) reloadPage(w);
    if(focus==TabFocus::Address){
        SetFocus(edit);
        SendMessage(edit,EM_SETSEL,0,value.empty()?0:-1);
    }
    refresh(w);
}
}
void activate(HWND w,int index){
    activateTab(w,index,TabFocus::Address);
}
void switchTab(HWND w,int index){
    if(index==active)return;
    saveAddress();
    activateTab(w,index,TabFocus::Content);
}
void newTab(HWND w,bool reopen,bool priv){
    if(reopen && closed.empty()) return;
    saveAddress();
    snapshot();
    tabs.emplace_back().privateMode=priv||privateWindow;
    if(reopen){
        tabs.back()=std::move(closed.back());
        closed.pop_back();
        tabs.back().sleeping=false;
    }
    animate(w);
    activate(w,count()-1);
    if(reopen){
        if(tabs[active].location.empty()&&!tabs[active].address.empty())accept(w);
        else reloadPage(w);
    }
}
void closeTab(HWND w,int index){
    permissions::dismiss();
    tabs[index].permissions.clear();
    dismiss(w);

    saveAddress();
    session::mark(w);
    tabs[index].load={};
    if(tabs[index].response)tabs[index].response->cancel.request_stop();
    tabs[index].response.reset();
    tabs[index].viewport={};
    tabs[index].worker.reset();
    browser().events.emit({EventType::Stopped,tabs[index].uid});
    std::vector<unsigned>().swap(tabs[index].preview);
    bool freeze=stripMap.empty()&&overStrip(w);
    if(freeze){
        if(!frozenCount){
            frozenCount=count();
            KillTimer(w,2);
            progress=1;
        }
        TRACKMOUSEEVENT tracking{sizeof(tracking),TME_LEAVE,w,0};
        TrackMouseEvent(&tracking);
    }else{
        snapshot();
        origins.erase(origins.begin()+index);
    }
    if(!privateWindow&&!tabs[index].privateMode){
        if(closed.size()==20) closed.erase(closed.begin());
        closed.push_back(std::move(tabs[index]));
    }
    if(count()==1){
        // Keep the explicitly closed tab in Recently Closed only.
        KillTimer(w,2);
        progress=1;
        tabs.front()=Tab{};
        PostMessage(w,WM_CLOSE,0,0);
        return;
    }
    tabs.erase(tabs.begin()+index);
    mapTabs();
    InvalidateRect(w,nullptr,FALSE);
    if(!freeze) animate(w);
    else first=std::min(first,count()-1);
    if(std::none_of(tabs.begin(),tabs.end(),[](auto& t){ return t.privateMode; })) {browser().privateMarks.clear();clearPrivateTree();net::clear(true);}
    if(index==active) activateTab(w,mostRecent(std::min(active,count()-1)),TabFocus::Content);
    else {
        if(index<active) --active;
        hover=-1;
        refresh(w);
    }
    if(freeze){
        POINT p;
        GetCursorPos(&p);
        ScreenToClient(w,&p);
        hover=hit(p.x,p.y);
    }
}
void scrollTabs(HWND w,int amount){
    frozenCount=0; progress=1; KillTimer(w,2);
    Strip s;
    first=std::clamp(first+amount,0,displayed()-s.visible);
    hover=-1;
    refresh(w);
}
