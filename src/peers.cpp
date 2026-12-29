#include "navigation.h"
#include "ui/controls.h"
#include <iomanip>

namespace {
enum Request : ULONG_PTR { List=0x425201, Reply, Select, Transfer };
HWND awaiting=nullptr;
std::vector<Result>* incoming=nullptr;
bool peer(HWND h){
    wchar_t kind[64]{},path[32768]{},ours[32768]{};
    if(!GetClassName(h,kind,64)||wcscmp(kind,L"BrowserShell")) return false;
    DWORD id=0,n=std::size(path);
    GetWindowThreadProcessId(h,&id);
    HANDLE p=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,id);
    if(!p) return false;
    bool ok=QueryFullProcessImageNameW(p,0,path,&n)&&GetModuleFileName(nullptr,ours,std::size(ours))&&!_wcsicmp(path,ours);
    CloseHandle(p);
    return ok;
}
std::vector<HWND> peers(HWND w){
    std::vector<HWND> list;
    for(HWND h=nullptr;(h=FindWindowEx(nullptr,h,L"BrowserShell",nullptr));)
        if(h!=w&&peer(h)) list.push_back(h);
    return list;
}
bool send(HWND w,HWND target,Request cmd,std::wstring data){
    if(!peer(target)) return false;
    data=browser().profile+L"\n"+data;
    COPYDATASTRUCT msg{cmd,DWORD(data.size()*sizeof(wchar_t)),data.data()};
    DWORD_PTR ok=0;
    return SendMessageTimeout(target,WM_COPYDATA,(WPARAM)w,(LPARAM)&msg,SMTO_ABORTIFHUNG,cmd==Transfer?1500:100,&ok)&&ok;
}
bool move(HWND w,int index,HWND target){
    saveAddress();
    auto& t=tabs[index];
    if(t.privateMode!=privateWindow) return false;
    std::wostringstream out;
    out<<int(t.privateMode)<<' '<<t.uid<<' '<<t.zoom<<' '<<t.color<<' '<<t.pinned<<' '<<t.muted<<' '
       <<std::quoted(t.group)<<' '<<std::quoted(t.location)<<' '<<std::quoted(t.address);
    if(!send(w,target,Transfer,out.str())) return false;
    tabs[index].privateMode=true; // omit transferred tab from Recently Closed
    closeTab(w,index);
    session::save(w);
    SetForegroundWindow(target);
    return true;
}
}
LRESULT peerMessage(HWND w,HWND sender,const COPYDATASTRUCT* msg){
    if(!msg||!msg->lpData||msg->cbData%2||msg->cbData>4194304||!peer(sender)) return 0;
    std::wstring data((wchar_t*)msg->lpData,msg->cbData/2);
    if(!data.starts_with(browser().profile+L"\n")) return 0;
    std::wistringstream in(data.substr(browser().profile.size()+1));
    bool priv=false;
    if(!(in>>priv)||priv!=privateWindow) return 0;
    int index;
    Identity uid;
    std::wstring url;
    switch(msg->dwData){
    case List:{
        std::wostringstream out;
        out<<priv<<' ';
        for(int i=0;i<count();i++) if(tabs[i].privateMode==priv)
            out<<tabs[i].uid<<' '<<std::quoted(tabs[i].address)<<' ';
        return send(w,sender,Reply,out.str());
    }
    case Reply:
        if(!incoming||sender!=awaiting) return 0;
        while(in>>uid>>std::quoted(url))
            incoming->push_back({OpenTab,{L"Switch to tab  /  Other window",url},-1,sender,uid});
        return 1;
    case Select:
        if(!(in>>uid>>std::quoted(url))) return 0;
        for(index=0;index<count()&&tabs[index].uid!=uid;++index){}
        if(index>=count()||tabs[index].address!=url||tabs[index].privateMode!=priv) return 0;
        activate(w,index);
        if(IsIconic(w)) ShowWindow(w,SW_RESTORE);
        return 1;
    case Transfer:{
        Tab t;
        if(GetCapture()||!(in>>t.uid>>t.zoom>>t.color>>t.pinned>>t.muted>>std::quoted(t.group)>>std::quoted(t.location)>>std::quoted(t.address))
            ||!t.uid||std::any_of(tabs.begin(),tabs.end(),[&](auto& a){return a.uid==t.uid;})||t.color<0||t.color>=6||t.zoom<30||t.zoom>300||t.address.size()>32767||t.location.size()>32767||t.group.size()>42) return 0;
        t.privateMode=priv;
        t.sleeping=!t.location.empty()&&!t.location.starts_with(L"about:");
        saveAddress();snapshot();tabs.push_back(std::move(t));animate(w);activate(w,count()-1);
        session::save(w);
        if(IsIconic(w)) ShowWindow(w,SW_RESTORE);
        return 1;
    }
    }
    return 0;
}
void peerTabs(HWND w,std::vector<Result>& results,const std::wstring& q){
    if(tabs[active].privateMode!=privateWindow||incoming) return;
    std::vector<Result> found;
    incoming=&found;
    for(auto h:peers(w)){
        awaiting=h;
        send(w,h,List,privateWindow?L"1":L"0");
    }
    awaiting=nullptr;incoming=nullptr;
    for(auto& item:found) if(contains(item.site.url,q)) results.push_back(std::move(item));
}
void switchPeer(HWND w,const Result& r){
    std::wostringstream out;
    out<<privateWindow<<' '<<r.remote<<' '<<std::quoted(r.site.url);
    if(send(w,r.peer,Select,out.str())) SetForegroundWindow(r.peer);
}
void moveToPeer(HWND w,int index,POINT point){
    auto list=peers(w);
    std::vector<MenuRow> items;
    for(auto h:list){
        wchar_t title[128]{};
        GetWindowText(h,title,128);
        items.push_back({int(items.size())+1,title,std::to_wstring(items.size()+1)});
    }
    if(items.empty()){MessageBox(w,L"Open another browser window first.",L"Move tab",MB_OK);return;}
    int id=trackPopup(w,point,items,300);
    if(id&&!move(w,index,list[id-1])) MessageBox(w,L"Choose a responding window with the same privacy mode.",L"Move tab",MB_OK);
}
bool dropOnPeer(HWND w,int index,POINT point){
    ClientToScreen(w,&point);
    auto h=GetAncestor(WindowFromPoint(point),GA_ROOT);
    if(!h||h==w||!peer(h)) return false;
    if(!move(w,index,h)) MessageBeep(MB_ICONWARNING);
    return true;
}
#ifdef BROWSER_SMOKE_TEST
bool transferCheck(HWND w,HWND target){return move(w,active,target);}
#endif
