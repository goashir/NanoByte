#include "worker.h"
#include "engine.h"
#include <windows.h>
#include <psapi.h>
#include <algorithm>
#include <string>
#include <vector>

namespace web {
namespace {
// One inherited, anonymous mapping per navigation. No profile, filesystem
// handles or URLs on the command line. Only the broker owns the job.
struct Channel {
    DWORD version;
    std::uint64_t tab;
    wchar_t url[32768];
    HANDLE changed;
    LONG progress;
    alignas(8) LONG64 requests,allowed,denied,granted;
};
struct Process final : Worker {
    HANDLE process=nullptr,job=nullptr,changed=nullptr;
    Channel* data=nullptr;
    ~Process(){
        if(job) CloseHandle(job);
        if(changed) CloseHandle(changed);
        if(process) CloseHandle(process);
        if(data) UnmapViewOfFile(data);
    }
    bool alive() const override {
        return WaitForSingleObject(process,0)==WAIT_TIMEOUT;
    }
    unsigned pid() const override { return GetProcessId(process); }
    size_t committed() const override {
        PROCESS_MEMORY_COUNTERS_EX m{};
        return GetProcessMemoryInfo(process,(PROCESS_MEMORY_COUNTERS*)&m,sizeof(m))?m.PrivateUsage:0;
    }
    unsigned progress() const override {return InterlockedCompareExchange(&data->progress,0,0);}
    std::uint64_t requested() const override {return InterlockedCompareExchange64(&data->requests,0,0);}
    bool granted(int kind) const override {
        return kind>=0&&kind<40&&(InterlockedCompareExchange64(&data->granted,0,0)&(1LL<<kind));
    }
    void answer(int kind,bool allow) override {
        if(kind<0||kind>=40) return;
        LONG64 bit=1LL<<kind;
        InterlockedAnd64(allow?&data->denied:&data->allowed,~bit);
        InterlockedOr64(allow?&data->allowed:&data->denied,bit);
        SetEvent(changed);
    }
};
}
std::shared_ptr<Worker> launch(std::uint64_t tab,std::wstring_view url){
    if(!tab||url.empty()||url.size()>=32768) return {};
    auto p=std::make_shared<Process>();
    p->job=CreateJobObject(nullptr,nullptr);
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags=JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE|JOB_OBJECT_LIMIT_PROCESS_MEMORY|JOB_OBJECT_LIMIT_ACTIVE_PROCESS;
    limits.BasicLimitInformation.ActiveProcessLimit=1;
    limits.ProcessMemoryLimit=64ull<<20;
    if(!p->job||!SetInformationJobObject(p->job,JobObjectExtendedLimitInformation,&limits,sizeof(limits))) return {};
    SECURITY_ATTRIBUTES sa{sizeof(sa),nullptr,TRUE};
    p->changed=CreateEvent(&sa,FALSE,FALSE,nullptr);
    if(!p->changed) return {};
    auto h=CreateFileMapping(INVALID_HANDLE_VALUE,&sa,PAGE_READWRITE,0,sizeof(Channel),nullptr);
    if(!h) return {};
    p->data=(Channel*)MapViewOfFile(h,FILE_MAP_WRITE,0,0,sizeof(Channel));
    if(!p->data){CloseHandle(h);return {};}
    HANDLE handles[]={h,p->changed};
    p->data->changed=p->changed;
    p->data->version=1;
    p->data->tab=tab;
    std::copy(url.begin(),url.end(),p->data->url);
    wchar_t exe[32768]{};
    GetModuleFileName(nullptr,exe,std::size(exe));
    auto cmd=L"\""+std::wstring(exe)+L"\" --engine="+std::to_wstring((UINT_PTR)h);
    STARTUPINFOEX si{};
    si.StartupInfo.cb=sizeof(si);
    SIZE_T size=0;
    InitializeProcThreadAttributeList(nullptr,1,0,&size);
    std::vector<BYTE> storage(size);
    si.lpAttributeList=(LPPROC_THREAD_ATTRIBUTE_LIST)storage.data();
    PROCESS_INFORMATION pi{};
    if(InitializeProcThreadAttributeList(si.lpAttributeList,1,0,&size)){
        if(UpdateProcThreadAttribute(si.lpAttributeList,0,PROC_THREAD_ATTRIBUTE_HANDLE_LIST,handles,sizeof(handles),nullptr,nullptr))
            CreateProcess(exe,cmd.data(),nullptr,nullptr,TRUE,EXTENDED_STARTUPINFO_PRESENT|CREATE_SUSPENDED,
                          nullptr,nullptr,&si.StartupInfo,&pi);
        DeleteProcThreadAttributeList(si.lpAttributeList);
    }
    CloseHandle(h);
    if(!pi.hProcess) return {};
    p->process=pi.hProcess;
    bool ok=AssignProcessToJobObject(p->job,pi.hProcess)&&ResumeThread(pi.hThread)!=DWORD(-1);
    CloseHandle(pi.hThread);
    if(!ok){TerminateProcess(pi.hProcess,1);return {};}
    return p;
}
int runWorker(const wchar_t* args){
    auto h=(HANDLE)(UINT_PTR)wcstoull(args,nullptr,10);
    auto c=(Channel*)MapViewOfFile(h,FILE_MAP_WRITE,0,0,sizeof(Channel));
    if(!c) return 2;
    CloseHandle(h);
    if(c->version!=1||!c->tab||c->url[32767]) return 3;
    std::wstring_view url(c->url);
    auto pos=url.find(L"://");
    auto host=url.substr(pos==url.npos?0:pos+3);
    std::wstring name(host.substr(0,host.find_first_of(L"/?#")));
    for(auto& ch:name) ch=towlower(ch);
    InterlockedExchange64(&c->requests,name==L"meet.test"?3:name==L"push.test"?4:name==L"maps.test"?8:0);
    // Offline backend, no network or device access. Park after loading.
    auto request=offlineEngine().navigate(url,true,GetTickCount64());
    if(!request) return 4;
    auto applyPermissions=[&]{
        auto allow=InterlockedCompareExchange64(&c->allowed,0,0);
        auto deny=InterlockedCompareExchange64(&c->denied,0,0);
        InterlockedExchange64(&c->granted,c->requests&allow&~deny);
    };
    for(;;){
        auto progress=LONG(1000*request->progress(GetTickCount64()));
        InterlockedExchange(&c->progress,progress);
        if(progress>=1000) break;
        if(WaitForSingleObject(c->changed,30)==WAIT_OBJECT_0) applyPermissions();
    }
    while(WaitForSingleObject(c->changed,INFINITE)==WAIT_OBJECT_0) applyPermissions();
    return 0;
}
}
