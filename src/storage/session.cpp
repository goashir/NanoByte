#include "../shell.h"
#include "sqlite.h"
#include "../engine/network.h"

#include <utility>
#include <iomanip>
#include <process.h>
namespace session {
struct State {
    Identity window=0;
    bool offline=false;
    bool winHttp=false;
    int dns=0;
    std::wstring proxy;
    RECT rect{};
    int maximized=0, current=0;
    std::vector<Tab> open,recent;
};
struct Writer {
    HANDLE wake=nullptr,thread=nullptr;
    SRWLOCK lock=SRWLOCK_INIT;
    State queued;
    bool stopping=false,dirty=false;
    long long id=0;
    std::filesystem::path path;
    unsigned run();
    void save(HWND,bool);
    ~Writer(){
        if(thread)CloseHandle(thread);
        if(wake)CloseHandle(wake);
    }
};
bool enabled(){return browser().writer!=nullptr;}
void mark(HWND w){
    if(auto& writer=browser().writer;writer&&!writer->dirty)
        writer->dirty=SetTimer(w,timer,60000,nullptr)!=0;
}
std::wstring encode(const State& s){
    std::wostringstream out;
    auto r=s.rect;
    out<<r.left<<' '<<r.top<<' '<<r.right<<' '<<r.bottom<<' '<<s.maximized<<' '<<s.current<<' '<<s.open.size()<<' ';
    for(auto list:{&s.open,&s.recent}) for(auto& t:*list)
        out<<t.zoom<<' '<<t.muted<<' '<<t.googleSearch<<' '<<t.color<<' '<<std::quoted(t.group)<<' '<<std::quoted(t.address)<<' '<<std::quoted(t.location)<<' ';
    // Older readers stop at this nonnumeric extension and still restore tabs.
    out<<L"layout2 ";
    for(auto list:{&s.open,&s.recent}) for(auto& t:*list) out<<t.pinned<<' '<<t.collapsed<<' ';
    out<<L"ids1 "<<s.window<<' ';
    for(auto list:{&s.open,&s.recent}) for(auto& t:*list) out<<t.uid<<' ';
    out<<L"network1 "<<s.offline<<' '<<std::quoted(s.proxy);
    out<<L" transport1 "<<s.winHttp<<' '<<s.dns;
    return out.str();
}
bool decode(std::wstring text,State& s){
    std::wistringstream in(text);
    auto& r=s.rect;
    int n=0;
    if(!(in>>r.left>>r.top>>r.right>>r.bottom>>s.maximized>>s.current>>n)||n<1||n>50000) return false;
    Tab t;
    while(in>>t.zoom>>t.muted>>t.googleSearch>>t.color>>std::quoted(t.group)>>std::quoted(t.address)>>std::quoted(t.location)){
        if(t.color<0||t.color>=6||t.zoom<30||t.zoom>300||
           t.address.size()>32767||t.location.size()>32767||t.group.size()>42||s.recent.size()>=20)return false;
        t.uid=newIdentity();
        (int(s.open.size())<n?s.open:s.recent).push_back(t);
    }
    in.clear();
    std::wstring extension;
    if(in>>extension&&extension==L"layout2"){
        for(auto list:{&s.open,&s.recent}) for(auto& item:*list)
            if(!(in>>item.pinned>>item.collapsed)) return false;
    }
    if(in>>extension&&extension==L"ids1"){
        if(!(in>>s.window)||!s.window) return false;
        std::set<Identity> seen;
        for(auto list:{&s.open,&s.recent}) for(auto& item:*list)
            if(!(in>>item.uid)||!item.uid||!seen.insert(item.uid).second) item.uid=newIdentity();
    }
    if(in>>extension&&extension==L"network1") in>>s.offline>>std::quoted(s.proxy);
    if(in>>extension&&extension==L"transport1") in>>s.winHttp>>s.dns;
    return int(s.open.size())==n&&s.current>=0&&s.current<n;
}
unsigned Writer::run(){
    sqlite3* conn=nullptr;
    if(sqlite3_open16(path.c_str(),&conn)){ if(conn) sqlite3_close(conn); return 1; }
    sqlite3_exec(conn,"PRAGMA busy_timeout=3000; PRAGMA cache_size=-1024;",nullptr,nullptr,nullptr);
    std::wstring last;
    for(;;){
        WaitForSingleObject(wake,INFINITE);
        AcquireSRWLockExclusive(&lock);
        // A newer save may have replaced the snapshot between wait and lock.
        if(queued.open.empty()){ ReleaseSRWLockExclusive(&lock); continue; }
        auto state=std::exchange(queued,State{});
        bool done=stopping;
        ReleaseSRWLockExclusive(&lock);
        auto data=encode(state);
        if(data!=last||done){
            std::string sql="UPDATE windows SET data=?,pid="+std::to_string(done?0:GetCurrentProcessId())+
                ",stamp=(SELECT coalesce(max(stamp),0)+1 FROM windows) WHERE id="+std::to_string(id);
            sqlite3_stmt* stmt=nullptr;
            if(!sqlite3_prepare_v2(conn,sql.c_str(),-1,&stmt,nullptr)){
                sqlite3_bind_text16(stmt,1,data.c_str(),-1,nullptr);
                if(sqlite3_step(stmt)==101) last=std::move(data);
                sqlite3_finalize(stmt);
            }
        }
        if(done) break;
    }
    sqlite3_close(conn);
    return 0;
}
// Only fields in the on-disk format cross the worker boundary.
Tab persisted(const Tab& t){
    Tab out;
    out.uid=t.uid;
    out.pinned=t.pinned;
    out.collapsed=t.collapsed;
    out.zoom=t.zoom;
    out.muted=t.muted;
    out.googleSearch=t.googleSearch;
    out.color=t.color;
    out.group=t.group;
    out.address=t.address;
    out.location=t.location;
    return out;
}
void save(HWND w,bool done){
    if(auto writer=browser().writer){
        writer->save(w,done);
        if(done)browser().writer.reset();
    }
}
void Writer::save(HWND w,bool done){
    KillTimer(w,timer);
    dirty=false;
    WINDOWPLACEMENT wp{};
    wp.length=sizeof(wp);
    GetWindowPlacement(w,&wp);
    if(full) wp=previousPlacement;
    State next;
    next.window=browser().uid;
    next.offline=net::offline();
    next.dns=int(net::dnsMode());
    next.winHttp=net::backend()==net::Backend::WinHttp;
    next.proxy=net::proxy();
    next.rect=wp.rcNormalPosition;
    next.maximized=wp.showCmd==SW_SHOWMAXIMIZED||(wp.flags&WPF_RESTORETOMAXIMIZED);
    next.open.reserve(count());
    for(int i=0;i<count();++i) if(!tabs[i].privateMode){
        if(i==active) next.current=int(next.open.size());
        next.open.push_back(persisted(tabs[i]));
    }
    for(auto& t:closed) if(!t.privateMode) next.recent.push_back(persisted(t));
    if(next.open.empty()) next.open.emplace_back();
    AcquireSRWLockExclusive(&lock);
    queued=std::move(next);
    stopping=done;
    ReleaseSRWLockExclusive(&lock);
    SetEvent(wake);
    if(done){
        WaitForSingleObject(thread,INFINITE);
    }
}
struct Candidate { long long key=0; std::wstring data; };
int available(void* ptr,int,char** row,char**){
    auto& c=*(Candidate*)ptr;
    if(c.key) return 0;
    DWORD pid=strtoul(row[1],nullptr,10);
    if(pid){
        HANDLE proc=OpenProcess(SYNCHRONIZE,FALSE,pid);
        if(proc){
            bool live=WaitForSingleObject(proc,0)==WAIT_TIMEOUT;
            CloseHandle(proc);
            if(live) return 0;
        }else if(GetLastError()==ERROR_ACCESS_DENIED) return 0;
    }
    c.key=atoll(row[0]); c.data=wide(row[2]);
    return 0;
}
int start(HWND w,bool restore,bool explicitRequest){
    if(privateWindow) return 0;
    auto writer=std::make_shared<Writer>();
    auto& path=writer->path;
    auto& id=writer->id;
    path=markFile().parent_path()/L"sessions.sqlite";
    sqlite3* conn=nullptr;
    if(sqlite3_open16(path.c_str(),&conn)){ if(conn) sqlite3_close(conn); return 0; }
    auto run=[&](std::string sql){return sqlite3_exec(conn,sql.c_str(),nullptr,nullptr,nullptr)==0;};
    if(!run("PRAGMA busy_timeout=3000; PRAGMA cache_size=-1024; CREATE TABLE IF NOT EXISTS windows(id INTEGER PRIMARY KEY,pid INTEGER,stamp INTEGER,data TEXT); BEGIN IMMEDIATE;")){
        sqlite3_close(conn);return 0;
    }
    Candidate c;
    if(restore) sqlite3_exec(conn,"SELECT id,pid,data FROM windows WHERE data IS NOT NULL ORDER BY stamp DESC",available,&c,nullptr);
    State state;
    bool found=c.key&&decode(c.data,state);
    if(!found&&explicitRequest){ run("ROLLBACK");sqlite3_close(conn);return -1; }
    auto pid=std::to_string(GetCurrentProcessId());
    bool ok;
    if(found){
        id=c.key;
        ok=run("UPDATE windows SET pid="+pid+" WHERE id="+std::to_string(id));
    }else{
        ok=run("INSERT INTO windows(pid,stamp) VALUES("+pid+",0)");
        if(ok)ok=sqlite3_exec(conn,"SELECT last_insert_rowid()",[](void* dst,int,char** row,char**){*static_cast<long long*>(dst)=atoll(row[0]);return 0;},&id,nullptr)==0&&id>0;
    }
    if(ok) ok=run("DELETE FROM windows WHERE pid=0 AND id NOT IN (SELECT id FROM windows WHERE pid=0 ORDER BY stamp DESC LIMIT 20); COMMIT");
    sqlite3_close(conn);
    if(!ok) return 0;
    writer->wake=CreateEvent(nullptr,FALSE,FALSE,nullptr);
    if(writer->wake)writer->thread=(HANDLE)_beginthreadex(nullptr,0,
        [](void* data)->unsigned{return static_cast<Writer*>(data)->run();},writer.get(),0,nullptr);
    if(writer->thread)browser().writer=writer;
    if(!found)return 0;
    for(auto& t:state.open) t.sleeping=!t.location.empty()&&!t.location.starts_with(L"about:");
    if(state.window) browser().uid=state.window;
    if(state.dns>=0&&state.dns<=2)net::setDnsMode(net::DnsMode(state.dns));
    net::setBackend(state.winHttp?net::Backend::WinHttp:net::Backend::Curl);
    net::configure(state.offline,state.proxy);
    tabs=std::move(state.open); closed=std::move(state.recent);
    activate(w,state.current);
    RECT r=state.rect;
    if(MonitorFromRect(&r,MONITOR_DEFAULTTONULL)){
        WINDOWPLACEMENT wp{};
        wp.length=sizeof(wp);
        GetWindowPlacement(w,&wp);
        wp.rcNormalPosition=r;
        wp.showCmd=SW_HIDE;
        SetWindowPlacement(w,&wp);
    }
    return state.maximized?SW_SHOWMAXIMIZED:SW_SHOWNORMAL;
}
}
