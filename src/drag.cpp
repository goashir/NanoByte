#include "drag.h"
#include "engine/network.h"
#include "ui/controls.h"

// The child receives only an inherited anonymous mapping. No address is written
// to the command line or to a session file, including for private tabs.
namespace windows {
struct Pending {
    HANDLE process=nullptr;
    Transfer* data=nullptr;
    Tab backup;
} pending;
Transfer* incoming=nullptr;
RECT placement(POINT p){
    MONITORINFO mi{};
    mi.cbSize=sizeof(mi);
    GetMonitorInfo(MonitorFromPoint(p,MONITOR_DEFAULTTONEAREST),&mi);
    auto r=mi.rcWork;
    LONG W=std::min<LONG>(px(1080),(r.right-r.left)*9/10);
    LONG H=std::min<LONG>(px(740),(r.bottom-r.top)*9/10);
    LONG x=std::clamp<LONG>(p.x-px(96),r.left,r.right-W);
    LONG y=std::clamp<LONG>(p.y-px(23),r.top,r.bottom-H);
    return {x,y,x+W,y+H};
}
bool receive(LPWSTR args){
    constexpr wchar_t prefix[]=L"--detached=";
    if(wcsncmp(args,prefix,std::size(prefix)-1)) return true;
    HANDLE h=(HANDLE)(UINT_PTR)wcstoull(args+std::size(prefix)-1,nullptr,10);
    incoming=(Transfer*)MapViewOfFile(h,FILE_MAP_WRITE,0,0,sizeof(Transfer));
    if(!incoming) return false;
    CloseHandle(h);
    if(incoming->version!=4||!incoming->uid||incoming->address[32767]||incoming->location[32767]||incoming->group[47]) return false;
    auto& t=tabs[0];
    t.uid=incoming->uid;
    t.address=incoming->address; t.location=incoming->location;
    t.sleeping=!t.location.empty()&&!t.location.starts_with(L"about:");
    t.group=incoming->group; t.color=std::clamp(incoming->color,0,5); t.showSound=incoming->sound; t.muted=incoming->muted;
    t.privateMode=incoming->priv; t.googleSearch=incoming->googleSearch; t.zoom=std::clamp(incoming->zoom,30,300);
    return true;
}
bool launch(HWND w,const Tab& tab,POINT p){
    if(pending.process||tab.address.size()>=32768) return false;
    SECURITY_ATTRIBUTES security{sizeof(security),nullptr,TRUE};
    HANDLE h=CreateFileMapping(INVALID_HANDLE_VALUE,&security,PAGE_READWRITE,0,sizeof(Transfer),nullptr);
    if(!h) return false;
    auto data=(Transfer*)MapViewOfFile(h,FILE_MAP_WRITE,0,0,sizeof(Transfer));
    if(!data){ CloseHandle(h); return false; }
    data->version=4;
    data->uid=tab.uid;
    data->color=tab.color;
    lstrcpynW(data->group,tab.group.c_str(),48);
    lstrcpynW(data->location,tab.location.c_str(),32768);
    data->zoom=tab.zoom;
    data->point=p;
    data->priv=tab.privateMode;
    data->sound=tab.showSound;
    data->muted=tab.muted;
    data->googleSearch=tab.googleSearch;
    std::copy(tab.address.begin(),tab.address.end(),data->address);
    wchar_t exe[32768]{};
    GetModuleFileName(nullptr,exe,std::size(exe));
    std::wstring cmd=L"\""+std::wstring(exe)+L"\" --detached="+std::to_wstring((UINT_PTR)h)+L" --profile="+browser().profile;
    STARTUPINFOEX si{};
    si.StartupInfo.cb=sizeof(si);
    SIZE_T size=0;
    InitializeProcThreadAttributeList(nullptr,1,0,&size);
    std::vector<BYTE> storage(size);
    si.lpAttributeList=(LPPROC_THREAD_ATTRIBUTE_LIST)storage.data();
    PROCESS_INFORMATION pi{};
    if(InitializeProcThreadAttributeList(si.lpAttributeList,1,0,&size)){
        if(UpdateProcThreadAttribute(si.lpAttributeList,0,PROC_THREAD_ATTRIBUTE_HANDLE_LIST,&h,sizeof(h),nullptr,nullptr))
            CreateProcess(exe,cmd.data(),nullptr,nullptr,TRUE,EXTENDED_STARTUPINFO_PRESENT,
                          nullptr,nullptr,&si.StartupInfo,&pi);
        DeleteProcThreadAttributeList(si.lpAttributeList);
    }
    CloseHandle(h);
    if(!pi.hProcess){ UnmapViewOfFile(data); return false; }
    CloseHandle(pi.hThread);
    pending={pi.hProcess,data,tab};
    pending.backup.worker.reset();
    pending.backup.response.reset();
    SetTimer(w,checkTimer,50,nullptr);
    return true;
}
void check(HWND w){
    if(!pending.process) return;
    bool exited=WaitForSingleObject(pending.process,0)==WAIT_OBJECT_0;
    bool ready=InterlockedCompareExchange(&pending.data->ready,0,0)!=0;
    if(!ready&&!exited) return;
    KillTimer(w,checkTimer);
    CloseHandle(pending.process);
    UnmapViewOfFile(pending.data);
    if(!ready){
        snapshot();
        tabs.push_back(std::move(pending.backup));
        animate(w);
        activate(w,count()-1);
    }
    pending={};
}
void detach(HWND w,int index,POINT point){
    ClientToScreen(w,&point);
    if(count()==1){
        if(full) fullscreen(w);
        if(IsZoomed(w)) ShowWindow(w,SW_RESTORE);
        auto r=placement(point);
        SetWindowPos(w,HWND_TOP,r.left,r.top,r.right-r.left,r.bottom-r.top,0);
        return;
    }
    saveAddress();
    if(!launch(w,tabs[index],point)){ MessageBeep(MB_ICONWARNING); return; }
    snapshot();
    origins.erase(origins.begin()+index);
    session::mark(w);
    tabs.erase(tabs.begin()+index);
    mapTabs();
    animate(w);
    if(index==active) activate(w,std::min(active,count()-1));
    else{
        if(index<active) --active;
        refresh(w);
    }
    if(std::none_of(tabs.begin(),tabs.end(),[](auto& t){ return t.privateMode; })) {browser().privateMarks.clear();clearPrivateTree();net::clear(true);}
}
}
namespace drag {
Gesture state;
void cancel(HWND w){
    KillTimer(w,scrollTimer);
    bool repaint=state.moving;
    state={};
    if(repaint) refresh(w);
}
void begin(int index,int x,int y){
    Strip s;
    state.index=state.target=index;
    state.start={x,y};
    for(int j=0;j<s.visible;++j)
        if(s.index(j)==index) state.offset=x-int(position(s,j).left);
}
void move(HWND w,int x,int y){
    auto& d=state;
    if(d.index<0||d.index>=count()) return;
    if(!d.moving){
        if(abs(x-d.start.x)<px(5)&&abs(y-d.start.y)<px(5)) return;
        if(!stripMap.empty()){
            for(auto& t:tabs) t.collapsed=false;
            mapTabs();
        }
        d.moving=true;
        frozenCount=0;
        follow=false;
        KillTimer(w,2);
        progress=1;
        hover=-1;
    }
    Strip s;
    d.point={x,y};
    d.outside=y>=px(92)||y<-px(22)||x<-px(12)||x>=width+px(12);
    int direction=0;
    if(!d.outside){
        int center=x-std::min(d.offset,s.step)+s.step/2;
        d.target=first+std::clamp((center-s.left)/s.step,0,s.visible-1);
        if(s.overflow){
            if(x<s.left+px(18)&&first>0) direction=-1;
            if(x>s.right-px(18)&&first+s.visible<count()) direction=1;
        }
    }
    if(direction!=d.direction){
        d.direction=direction;
        if(direction) SetTimer(w,scrollTimer,135,nullptr);
        else KillTimer(w,scrollTimer);
    }
    SetCursor(LoadCursor(nullptr,d.outside?IDC_SIZEALL:IDC_HAND));
    refresh(w);
}
void scroll(HWND w){
    if(!state.moving||!state.direction) return;
    first+=state.direction;
    move(w,state.point.x,state.point.y);
}
// Project the proposed order without mutating tab data before button-up.
int preview(int slot){
    if(!state.moving||state.outside) return slot;
    int a=state.index,b=state.target;
    if(slot==b) return a;
    if(slot>=a&&slot<b) return slot+1;
    if(slot>a&&slot<=b) return slot-1;
    return slot;
}
void finish(HWND w,Gesture d){
    if(d.index>=count()||d.target>=count()) return;
    if(d.outside&&dropOnPeer(w,d.index,d.point)) return;
    if(d.outside){ windows::detach(w,d.index,d.point); return; }
    saveAddress();
    auto item=std::move(tabs[d.index]);
    tabs.erase(tabs.begin()+d.index);
    tabs.insert(tabs.begin()+d.target,std::move(item));
    activate(w,d.target);
}
}
