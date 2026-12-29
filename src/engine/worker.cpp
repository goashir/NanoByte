#include "worker.h"
#include "engine.h"
#include <windows.h>
#include <psapi.h>
#include <userenv.h>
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
    bool network;
    // The renderer receives bytes, never a network or storage handle.
    LONG inputSize,outputSize;
    char input[65536];
    wchar_t output[65536];
    alignas(8) LONG64 requests,allowed,denied,granted;
};
// An ephemeral profile unique to this renderer. No network or device capabilities.
struct Sandbox {
    SECURITY_CAPABILITIES caps{};
    wchar_t name[64]{};
    ~Sandbox(){
        if(caps.AppContainerSid){
            FreeSid(caps.AppContainerSid);
            DeleteAppContainerProfile(name);
        }
    }
    bool create(){
        GUID id{};
        if(FAILED(CoCreateGuid(&id)))return false;
        swprintf(name,64,L"NanoByte.Tab.%08lx%04x%04x%08lx",id.Data1,id.Data2,id.Data3,GetCurrentProcessId());
        return SUCCEEDED(CreateAppContainerProfile(name,name,name,nullptr,0,&caps.AppContainerSid));
    }
    bool verify(HANDLE process) const {
        HANDLE token=nullptr;
        if(!OpenProcessToken(process,TOKEN_QUERY,&token))return false;
        DWORD isolated=0,n=0;
        alignas(void*) BYTE info[sizeof(TOKEN_APPCONTAINER_INFORMATION)+SECURITY_MAX_SID_SIZE]{};
        auto app=reinterpret_cast<TOKEN_APPCONTAINER_INFORMATION*>(info);
        bool ok=GetTokenInformation(token,TokenIsAppContainer,&isolated,sizeof(isolated),&n)&&isolated&&
          GetTokenInformation(token,TokenAppContainerSid,info,sizeof(info),&n)&&app->TokenAppContainer&&
          EqualSid(app->TokenAppContainer,caps.AppContainerSid);
        CloseHandle(token);
        return ok;
    }
};
struct Process final : Worker {
    Sandbox sandbox;
    HANDLE process=nullptr,job=nullptr,changed=nullptr;
    Channel* data=nullptr;
    ~Process(){
        if(job) CloseHandle(job);
        if(changed) CloseHandle(changed);
        if(process){
            WaitForSingleObject(process,250);
            CloseHandle(process);
        }
        if(data) UnmapViewOfFile(data);
    }
    bool throttled=false;
    void background(bool enabled) override {
        if(enabled==throttled)return;
        SetPriorityClass(process,enabled?BELOW_NORMAL_PRIORITY_CLASS:NORMAL_PRIORITY_CLASS);
        JOBOBJECT_CPU_RATE_CONTROL_INFORMATION rate{};
        if(enabled){
            rate.ControlFlags=JOB_OBJECT_CPU_RATE_CONTROL_ENABLE|JOB_OBJECT_CPU_RATE_CONTROL_HARD_CAP;
            rate.CpuRate=200; // 2% of system CPU per background job
        }
        if(!SetInformationJobObject(job,JobObjectCpuRateControlInformation,&rate,sizeof(rate))&&!enabled){
            rate.ControlFlags=JOB_OBJECT_CPU_RATE_CONTROL_ENABLE|JOB_OBJECT_CPU_RATE_CONTROL_HARD_CAP;
            rate.CpuRate=10000;
            SetInformationJobObject(job,JobObjectCpuRateControlInformation,&rate,sizeof(rate));
        }
        throttled=enabled;
    }
    unsigned cpuLimit() const override {
        JOBOBJECT_CPU_RATE_CONTROL_INFORMATION rate{};
        if(!QueryInformationJobObject(job,JobObjectCpuRateControlInformation,&rate,sizeof(rate),nullptr)||
           !(rate.ControlFlags&JOB_OBJECT_CPU_RATE_CONTROL_HARD_CAP))return 0;
        return rate.CpuRate<10000?rate.CpuRate/100:0;
    }
    bool submit(std::string_view bytes) override {
        if(bytes.empty()||bytes.size()>sizeof(data->input))return false;
        memcpy(data->input,bytes.data(),bytes.size());
        InterlockedExchange(&data->inputSize,LONG(bytes.size()));
        return SetEvent(changed);
    }
    bool collect(std::wstring& text) override {
        // Use one bounded snapshot. Never trust a length reread from the child.
        auto count=InterlockedCompareExchange(&data->outputSize,0,0);
        if(count==0)return false;
        if(count<0||size_t(count)>std::size(data->output))text=L"Invalid response from tab";
        else text.assign(data->output,size_t(count));
        return true;
    }
    bool alive() const override {
        return WaitForSingleObject(process,0)==WAIT_TIMEOUT;
    }
    unsigned pid() const override { return GetProcessId(process); }
    size_t committed() const override {
        PROCESS_MEMORY_COUNTERS_EX m{};
        return GetProcessMemoryInfo(process,(PROCESS_MEMORY_COUNTERS*)&m,sizeof(m))?m.PrivateUsage:0;
    }
    unsigned progress() const override {return std::clamp<LONG>(InterlockedCompareExchange(&data->progress,0,0),0,1000);}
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
std::shared_ptr<Worker> launch(std::uint64_t tab,std::wstring_view url,bool network){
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
    p->data->version=2;
    p->data->network=network;
    p->data->tab=tab;
    if(!network)std::copy(url.begin(),url.end(),p->data->url);
    wchar_t exe[32768]{};
    GetModuleFileName(nullptr,exe,std::size(exe));
    auto cmd=L"\""+std::wstring(exe)+L"\" --engine="+std::to_wstring((UINT_PTR)h);
    auto& sandbox=p->sandbox;
    if(!sandbox.create()){CloseHandle(h);return {};}
    // Do not leak credentials or other application environment to the sandbox.
    wchar_t root[MAX_PATH]{};
    auto len=GetWindowsDirectory(root,MAX_PATH);
    if(!len||len>=MAX_PATH){CloseHandle(h);return {};}
    std::wstring environment;
    for(auto key:{L"ALLUSERSPROFILE",L"APPDATA",L"LOCALAPPDATA",L"ProgramData",L"ProgramFiles",
                  L"SystemDrive",L"SystemRoot",L"TEMP",L"TMP",L"USERPROFILE",L"windir"}){
        if(auto value=_wgetenv(key)){
            environment.append(key).append(L"=").append(value);
            environment.push_back(0);
        }
    }
    STARTUPINFOEX si{};
    si.StartupInfo.cb=sizeof(si);
    SIZE_T size=0;
    InitializeProcThreadAttributeList(nullptr,2,0,&size);
    std::vector<BYTE> storage(size);
    si.lpAttributeList=(LPPROC_THREAD_ATTRIBUTE_LIST)storage.data();
    PROCESS_INFORMATION pi{};
    if(InitializeProcThreadAttributeList(si.lpAttributeList,2,0,&size)){
        if(UpdateProcThreadAttribute(si.lpAttributeList,0,PROC_THREAD_ATTRIBUTE_SECURITY_CAPABILITIES,
                                     &sandbox.caps,sizeof(sandbox.caps),nullptr,nullptr)&&
           UpdateProcThreadAttribute(si.lpAttributeList,0,PROC_THREAD_ATTRIBUTE_HANDLE_LIST,handles,sizeof(handles),nullptr,nullptr))
            CreateProcess(exe,cmd.data(),nullptr,nullptr,TRUE,EXTENDED_STARTUPINFO_PRESENT|CREATE_SUSPENDED|CREATE_UNICODE_ENVIRONMENT|CREATE_NO_WINDOW,
                          environment.data(),root,&si.StartupInfo,&pi);
        DeleteProcThreadAttributeList(si.lpAttributeList);
    }
    CloseHandle(h);
    if(!pi.hProcess) return {};
    p->process=pi.hProcess;
    bool ok=sandbox.verify(pi.hProcess)&&AssignProcessToJobObject(p->job,pi.hProcess)&&ResumeThread(pi.hThread)!=DWORD(-1);
    CloseHandle(pi.hThread);
    if(!ok){TerminateProcess(pi.hProcess,1);return {};}
    return p;
}
int runWorker(const wchar_t* args){
    auto h=(HANDLE)(UINT_PTR)wcstoull(args,nullptr,10);
    auto c=(Channel*)MapViewOfFile(h,FILE_MAP_WRITE,0,0,sizeof(Channel));
    if(!c) return 2;
    CloseHandle(h);
    if(c->version!=2||!c->tab||c->url[32767]) return 3;
    if(c->network){
        for(;;){
            if(WaitForSingleObject(c->changed,INFINITE)!=WAIT_OBJECT_0)return 5;
            auto size=InterlockedExchange(&c->inputSize,0);
            if(!size)continue;
            if(size<0||size_t(size)>sizeof(c->input))return 6;
            int n=MultiByteToWideChar(CP_UTF8,0,c->input,size,c->output,int(std::size(c->output)));
            for(int i=0;i<n;++i)if(!c->output[i])c->output[i]=0xfffd;
            InterlockedExchange(&c->outputSize,n?n:-1);
        }
    }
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
