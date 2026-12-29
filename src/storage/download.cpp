#include "download.h"
#include "../ui/controls.h"
#include <winhttp.h>
#include <shlobj.h>
#include <thread>
#include <atomic>

namespace downloads {
namespace {
constexpr DWORD limit=128u<<20;
struct Connection {
    HINTERNET h;
    ~Connection(){if(h) WinHttpCloseHandle(h);}
};
struct Task {
    std::wstring url;
    std::filesystem::path target;
    Identity owner=0;
    ULONGLONG start=0;
    std::atomic<DWORD> bytes=0,total=0;
    std::atomic<int> result=0;
    std::jthread thread;
    bool notified=false;
};
std::unique_ptr<Task> current;
template<class Reader>
bool saveBody(Task& task,std::stop_token stop,DWORD size,Reader receive);
bool transfer(Task& task,std::stop_token stop){
    URL_COMPONENTS parts{};
    parts.dwStructSize=sizeof(parts);
    parts.dwHostNameLength=parts.dwUrlPathLength=parts.dwExtraInfoLength=parts.dwUserNameLength=parts.dwPasswordLength=DWORD(-1);
    if(!WinHttpCrackUrl(task.url.c_str(),0,0,&parts)||parts.nScheme!=INTERNET_SCHEME_HTTPS||
       !parts.dwHostNameLength||parts.dwUserNameLength||parts.dwPasswordLength) return false;
    std::wstring host(parts.lpszHostName,parts.dwHostNameLength),path=L"/";
    if(parts.dwUrlPathLength) path.assign(parts.lpszUrlPath,parts.dwUrlPathLength);
    if(parts.dwExtraInfoLength) path.append(parts.lpszExtraInfo,parts.dwExtraInfoLength);
    Connection session{WinHttpOpen(L"NanoByte/0.01",WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,nullptr,nullptr,0)};
    if(!session.h||!WinHttpSetTimeouts(session.h,5000,5000,5000,5000)) return false;
    Connection conn{WinHttpConnect(session.h,host.c_str(),parts.nPort,0)};
    if(!conn.h) return false;
    Connection req{WinHttpOpenRequest(conn.h,L"GET",path.c_str(),nullptr,nullptr,nullptr,WINHTTP_FLAG_SECURE)};
    DWORD disabled=WINHTTP_DISABLE_REDIRECTS|WINHTTP_DISABLE_COOKIES|WINHTTP_DISABLE_AUTHENTICATION;
    if(!req.h||!WinHttpSetOption(req.h,WINHTTP_OPTION_DISABLE_FEATURE,&disabled,sizeof(disabled))||
       stop.stop_requested()||!WinHttpSendRequest(req.h,nullptr,0,nullptr,0,0,0)||!WinHttpReceiveResponse(req.h,nullptr)) return false;
    DWORD code=0,len=sizeof(code);
    if(!WinHttpQueryHeaders(req.h,WINHTTP_QUERY_STATUS_CODE|WINHTTP_QUERY_FLAG_NUMBER,nullptr,&code,&len,nullptr)||code!=200) return false;
    DWORD size=0;
    len=sizeof(size);
    if(WinHttpQueryHeaders(req.h,WINHTTP_QUERY_CONTENT_LENGTH|WINHTTP_QUERY_FLAG_NUMBER,nullptr,&size,&len,nullptr)){
        if(size>limit) return false;
        task.total=size;
    }else if(GetLastError()!=ERROR_WINHTTP_HEADER_NOT_FOUND) return false;
    return saveBody(task,stop,size,[&](char* data,DWORD capacity,DWORD* read){
        return WinHttpReadData(req.h,data,capacity,read);
    });
}
template<class Reader>
bool saveBody(Task& task,std::stop_token stop,DWORD size,Reader receive){
    auto part=task.target.wstring()+L".part";
    HANDLE file=CreateFile(part.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(file==INVALID_HANDLE_VALUE) return false;
    char data[32768];
    DWORD read=0,written=0;
    bool complete=false;
    while(!stop.stop_requested()&&receive(data,sizeof(data),&read)){
        if(!read){complete=!size||size==task.bytes;break;}
        if(task.bytes>limit-read||!WriteFile(file,data,read,&written,nullptr)||written!=read) break;
        task.bytes+=read;
    }
    CloseHandle(file);
    if(complete&&!stop.stop_requested()){
        auto zone=CreateFile((part+L":Zone.Identifier").c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
        if(zone!=INVALID_HANDLE_VALUE){
            constexpr char mark[]="[ZoneTransfer]\r\nZoneId=3\r\n";
            bool ok=WriteFile(zone,mark,sizeof(mark)-1,&written,nullptr)&&written==sizeof(mark)-1;
            CloseHandle(zone);
            if(ok&&!stop.stop_requested()&&MoveFile(part.c_str(),task.target.c_str())) return true;
        }
    }
    DeleteFile(part.c_str());
    return false;
}
}
#ifdef BROWSER_SMOKE_TEST
bool checkDownload(){
    Task task;
    task.target=markFile().parent_path()/L"sample.download";
    task.url=L"http://example.invalid/";
    if(transfer(task,{})) return false;
    auto read=[&](char* data,DWORD,DWORD* n){
        *n=task.bytes?0:4;
        memcpy(data,"test",4);
        return true;
    };
    if(saveBody(task,{},9,read)||std::filesystem::exists(task.target.wstring()+L".part")) return false;
    task.bytes=0;
    if(!saveBody(task,{},4,read)) return false;
    std::ifstream file(task.target);
    std::string content;
    file>>content;
    file.close();
    task.bytes=0;
    bool overwrite=saveBody(task,{},4,read);
    std::filesystem::remove(task.target);
    return !overwrite&&content=="test";
}
#endif
bool running(){return current&&!current->result;}
void cancel(){if(running()) current->thread.request_stop();}
void begin(HWND w){
    if(running()){cancel();return;}
    if(tabs[active].privateMode){
        MessageBox(w,L"Use a regular tab to save a file.",L"Downloads",MB_OK);return;
    }
    Prompt p{L"Direct HTTPS URL (128 MiB max)",L"https://"};
    if(!prompt(w,p)) return;
    if(!p.value.starts_with(L"https://")||p.value.find_first_of(L"#\r\n")!=p.value.npos){
        MessageBox(w,L"Enter a direct HTTPS address without a fragment.",L"Downloads",MB_OK);return;
    }
    PWSTR folder=nullptr;
    if(FAILED(SHGetKnownFolderPath(FOLDERID_Downloads,KF_FLAG_CREATE,nullptr,&folder))) return;
    auto task=std::make_unique<Task>();
    task->target=std::filesystem::path(folder)/(L"NanoByte-"+std::to_wstring(newIdentity())+L".download");
    CoTaskMemFree(folder);
    task->url=p.value;
    task->owner=tabs[active].uid;
    task->start=GetTickCount64();
    try{
        task->thread=std::jthread([t=task.get()](std::stop_token stop){
            bool ok=false;
            try{ok=transfer(*t,stop);}catch(...){}
            t->result=ok?1:stop.stop_requested()?2:3;
        });
        current=std::move(task);
    }catch(...){MessageBox(w,L"Unable to start download.",L"Downloads",MB_OK);}
}
bool poll(){
    if(!current||current->notified||running()) return false;
    current->notified=true;
    current->url.clear();
    browser().emit({EventType::Download,current->owner,current->result.load()});
    return true;
}
std::wstring status(){
    if(!current) return {};
    auto& t=*current;
    if(t.result==1) return L"Saved "+t.target.filename().wstring();
    if(t.result==2) return L"Download canceled";
    if(t.result==3) return L"Failed. Check direct HTTPS link, size and folder.";
    auto ms=std::max<ULONGLONG>(1,GetTickCount64()-t.start);
    return (t.total?std::to_wstring(100ull*t.bytes/t.total)+L"%   ":L"")+std::to_wstring(t.bytes/1024)+L" KiB   /   "+std::to_wstring(1000ull*t.bytes/ms/1024)+L" KiB/s";
}
}
