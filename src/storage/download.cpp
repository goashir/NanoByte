#include "download.h"
#include "../ui/controls.h"
#include "../engine/network.h"
#include <shlobj.h>
#include <thread>
#include <wincrypt.h>
#include <iomanip>
#include <atomic>
#include <utility>

namespace downloads {
namespace {
using Bytes=unsigned long long;
enum Phase {Queued,Active,Paused,Failed,Finished,Canceled};
constexpr int concurrency=3;
struct Task {
    Identity id=newIdentity(),owner=0;
    std::wstring url,validator,finalUrl,error;
    std::filesystem::path target,part;
    HANDLE file=INVALID_HANDLE_VALUE;
    std::atomic<Bytes> bytes=0,total=0,cap=0;
    std::atomic<Phase> result=Queued;
    std::atomic<bool> cancel=false;
    Phase phase=Queued;
    bool held=false;
    int retries=0;
    Bytes last=0,speed=0,stamp=0,next=0;
    std::jthread thread;
    void discard(){
        if(file!=INVALID_HANDLE_VALUE){CloseHandle(file);file=INVALID_HANDLE_VALUE;}
        if(!part.empty()){DeleteFile(part.c_str());part.clear();}
    }
    ~Task(){
        if(thread.joinable()){thread.request_stop();thread.join();}
        discard();
    }
};
}

struct Manager {
    std::vector<std::unique_ptr<Task>> tasks;
    bool dirty=false;
};
namespace {
Manager& manager(){
    auto& transfers=browser().transfers;
    if(!transfers)transfers=std::make_shared<Manager>();
    return *transfers;
}
std::wstring sizeText(Bytes n){
    wchar_t b[48];
    auto unit=n>=(1ull<<30)?30:n>=1048576?20:n>=1024?10:0;
    swprintf(b,48,L"%.1f %ls",double(n)/(1ull<<unit),unit==30?L"GiB":unit==20?L"MiB":unit?L"KiB":L"B");
    return b;
}
bool commit(Task& t){
    if(!FlushFileBuffers(t.file))return false;
    CloseHandle(t.file);t.file=INVALID_HANDLE_VALUE;
    auto zone=CreateFile((t.part.wstring()+L":Zone.Identifier").c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(zone==INVALID_HANDLE_VALUE)return false;
    constexpr char mark[]="[ZoneTransfer]\r\nZoneId=3\r\n";
    DWORD written=0;
    bool ok=WriteFile(zone,mark,sizeof(mark)-1,&written,nullptr)&&written==sizeof(mark)-1;
    CloseHandle(zone);
    if(!ok||t.cancel||!MoveFile(t.part.c_str(),t.target.c_str()))return false;
    t.part.clear();return true;
}
bool strongValidator(std::wstring_view value){
    return value.size()>=2&&value.size()<=1024&&value.front()==L'"'&&value.back()==L'"'&&
        std::all_of(value.begin()+1,value.end()-1,[](wchar_t c){
            return c>=0x21&&c<=0xff&&c!=0x7f&&c!=L'"';
        });
}
bool rangeMatches(const std::wstring& header,Bytes offset,Bytes expected,Bytes length){
    if(offset>=expected||length!=expected-offset)return false;
    return header==L"bytes "+std::to_wstring(offset)+L"-"+std::to_wstring(expected-1)+L"/"+std::to_wstring(expected);
}
Phase transfer(Task& t,std::stop_token stop){
    auto fail=[&](std::wstring text){t.error=std::move(text);return Failed;};
    if(t.file==INVALID_HANDLE_VALUE){
        auto path=t.target.wstring()+L".part";
        t.file=CreateFile(path.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
        if(t.file==INVALID_HANDLE_VALUE)return fail(L"Cannot create partial file");
        t.part=path;
        t.bytes=0;t.total=0;
    }
    auto offset=t.bytes.load();
    // Never finalize from an offset alone. A prior connection could have failed
    // before EOF, or a previous disk write could have been partial.
    bool resume=offset&&offset<t.total&&strongValidator(t.validator);
    net::Response r(stop);
    std::wstring headers=L"Accept-Encoding: identity\r\n";
    if(resume)headers+=L"Range: bytes="+std::to_wstring(offset)+L"-\r\nIf-Range: "+t.validator+L"\r\n";
    if(!r.open(t.url,false,headers,true))return r.interrupted()?Paused:fail(r.error);
    auto etag=r.header(net::Header::ETag);
    auto length=r.header(net::Header::Length);
    if(length.find_first_not_of(L"0123456789")!=length.npos)return fail(L"Invalid content length");
    auto encoding=r.header(net::Header::Encoding);
    if(!encoding.empty()&&_wcsicmp(encoding.c_str(),L"identity"))return fail(L"Unexpected content encoding");
    Bytes size=wcstoull(length.c_str(),nullptr,10);
    if(size>0x7fffffffffffffffULL)return fail(L"File too large");
    if(r.status==206){
        if(!resume||r.finalUrl!=t.finalUrl||etag!=t.validator||
           !rangeMatches(r.header(net::Header::Range),offset,t.total,size)){
            t.validator.clear();return fail(L"Invalid range. Retry to restart");
        }
    }else if(r.status==200){
        if(!SetFilePointerEx(t.file,{},nullptr,FILE_BEGIN)||!SetEndOfFile(t.file))return fail(L"Cannot reset file");
        t.bytes=0;t.total=size;t.validator=etag;t.finalUrl=r.finalUrl;
    }else{
        if(r.status==416)t.validator.clear();
        return fail(L"HTTP "+std::to_wstring(r.status));
    }
    auto epoch=GetTickCount64();
    Bytes sent=0,rate=0;
    char data[65536];
    while(!stop.stop_requested()){
        DWORD read=0,written=0;
        if(!r.read(data,sizeof(data),read)){
            if(r.interrupted())return Paused;
            return fail(r.error);
        }
        if(stop.stop_requested())return Paused;
        if(!read){
            if(!length.empty()&&t.bytes!=t.total)return fail(L"Incomplete response");
            if(commit(t))return Finished;
            t.discard();return fail(L"Cannot mark or save file");
        }
        if((!length.empty()&&(t.bytes>t.total||read>t.total-t.bytes))||!WriteFile(t.file,data,read,&written,nullptr)||written!=read){
            t.validator.clear();return fail(L"Write failed. Check free space");
        }
        t.bytes+=read;
        if(rate!=t.cap){rate=t.cap;epoch=GetTickCount64();sent=0;}
        sent+=read;
        while(rate&&rate==t.cap&&!stop.stop_requested()&&GetTickCount64()-epoch<sent*1000/rate)Sleep(25);
    }
    return Paused;
}
void start(Task& t){
    t.phase=Active;t.result=Active;t.stamp=GetTickCount64();t.last=t.bytes;t.speed=0;
    try{
        t.thread=std::jthread([&t](std::stop_token stop){
            try{t.result=transfer(t,stop);}catch(...){t.result=Failed;}
        });
    }catch(...){t.phase=Failed;t.error=L"Cannot start transfer";}
}
Row describe(Task& t){
    auto bytes=t.bytes.load(),total=t.total.load();
    int percent=total?int(100.*bytes/total):0;
    auto detail=sizeText(bytes)+(total?L" / "+sizeText(total):L"");
    std::wstring action=L"Pause";
    switch(t.phase){
    case Active:
        detail+=L"   "+sizeText(t.speed)+L"/s";
        if(total>bytes&&t.speed)detail+=L"   "+std::to_wstring((total-bytes)/t.speed)+L"s left";
        if(t.thread.get_stop_token().stop_requested())detail=t.cancel?L"Canceling...":L"Pausing...";
        break;
    case Paused:detail=L"Paused   "+detail;action=L"Resume";break;
    case Queued:detail=(t.next?L"Retrying   ":L"Queued   ")+detail;break;
    case Failed:detail=t.error;action=L"Retry";break;
    default:break;
    }
    if(t.cap)detail+=L"   Limited";
    auto name=t.target.filename().wstring();
    if(name.starts_with(L"NB-"))name.erase(0,name.find(L'-',3)+1);
    if(t.phase==Failed&&t.error.empty())detail=L"Transfer failed";
    if(total)name=std::to_wstring(percent)+L"%   "+name;
    return {t.id,name,detail,action,percent};
}
}
bool pending(){return browser().transfers&&!manager().tasks.empty();}
bool stopping(){
    if(!pending())return false;
    bool busy=false;
    for(auto& task:manager().tasks)if(task->phase==Active){
        task->thread.request_stop();
        busy=true;
    }
    return busy;
}
void options(HWND w,Identity id,POINT point){
    auto& queue=manager().tasks;
    if(!id)return;
    auto action=trackPopup(w,point,{{1,L"Move to front",L""},{2,L"Unlimited speed",L""},
        {3,L"Limit to 256 KiB/s",L""},{4,L"Limit to 1 MiB/s",L""},{5,L"Limit to 5 MiB/s",L""},
        {6,L"Pause all",L""},{7,L"Resume all",L""}},248);
    if(!action)return;
    if(action==6||action==7){
        for(auto& t:queue)if((action==6&&(t->phase==Active||t->phase==Queued))||
            (action==7&&t->phase==Paused))control(t->id,false);
        return;
    }
    for(auto i=queue.begin();i!=queue.end();++i)if((*i)->id==id){
        if(action==1)std::rotate(queue.begin(),i,i+1);
        else (*i)->cap=action==3?262144:action==4?1048576:action==5?5242880:0;
        manager().dirty=true;return;
    }
}
namespace {
std::filesystem::path manifest(){
    return markFile().parent_path()/(L"transfers-"+std::to_wstring(browser().uid)+L".bin");
}
std::wstring fingerprint(HANDLE file){
    BY_HANDLE_FILE_INFORMATION info{};
    if(!GetFileInformationByHandle(file,&info)||info.nNumberOfLinks!=1||
       (info.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT))return {};
    return std::to_wstring(info.dwVolumeSerialNumber)+L"-"+
           std::to_wstring((Bytes(info.nFileIndexHigh)<<32)|info.nFileIndexLow)+L"-"+
           std::to_wstring((Bytes(info.nFileSizeHigh)<<32)|info.nFileSizeLow)+L"-"+
           std::to_wstring((Bytes(info.ftLastWriteTime.dwHighDateTime)<<32)|info.ftLastWriteTime.dwLowDateTime);
}
}
bool park(){
    auto& queue=manager().tasks;
    if(!pending())return true;
    if(privateWindow||!session::enabled())return false;
    for(auto& t:queue)t->thread.request_stop();
    for(auto& t:queue)if(t->thread.joinable()){
        t->thread.join();
        t->phase=t->result==Finished?Finished:Paused;
    }
    std::erase_if(queue,[](auto& t){return t->cancel||t->phase==Finished||t->phase==Canceled;});
    if(queue.empty())return true;
    std::wostringstream out;
    for(auto& t:queue){
        t->phase=Paused;
        std::wstring stamp;
        if(t->file!=INVALID_HANDLE_VALUE){
            if(!FlushFileBuffers(t->file))return false;
            CloseHandle(t->file);
            t->file=CreateFile(t->part.c_str(),GENERIC_WRITE|FILE_READ_ATTRIBUTES,0,nullptr,OPEN_EXISTING,
                               FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
            stamp=fingerprint(t->file);
            if(stamp.empty()||!SetFilePointerEx(t->file,{},nullptr,FILE_END))return false;
        }
        out<<std::quoted(t->target.wstring())<<' '<<std::quoted(t->url)<<' '<<std::quoted(t->finalUrl)<<' '
           <<std::quoted(t->validator)<<' '<<t->bytes<<' '<<t->total<<' '<<t->cap<<' '<<std::quoted(stamp)<<'\n';
    }
    auto text=out.str();
    DATA_BLOB input{DWORD(text.size()*sizeof(wchar_t)),(BYTE*)text.data()},blob{};
    if(!CryptProtectData(&input,L"NanoByte queue",nullptr,nullptr,nullptr,CRYPTPROTECT_UI_FORBIDDEN,&blob))return false;
    auto tmp=manifest().wstring()+L".tmp";
    std::ofstream file(std::filesystem::path(tmp),std::ios::binary);
    file.write((char*)blob.pbData,blob.cbData);file.close();
    LocalFree(blob.pbData);
    if(!file||!MoveFileEx(tmp.c_str(),manifest().c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)){
        DeleteFile(tmp.c_str());
        return false;
    }
    for(auto& t:queue)t->part.clear();
    queue.clear();
    return true;
}
void restore(){
    auto& queue=manager().tasks;
    if(privateWindow||!session::enabled())return;
    auto path=manifest();
    std::ifstream file(path,std::ios::binary|std::ios::ate);
    if(!file||file.tellg()<=0||file.tellg()>8*1024*1024)return;
    std::vector<BYTE> bytes(size_t(file.tellg()));
    file.seekg(0);
    if(!file.read((char*)bytes.data(),bytes.size()))return;
    file.close();
    DATA_BLOB input{DWORD(bytes.size()),bytes.data()},blob{};
    if(!CryptUnprotectData(&input,nullptr,nullptr,nullptr,nullptr,CRYPTPROTECT_UI_FORBIDDEN,&blob))return;
    std::wistringstream data(std::wstring((wchar_t*)blob.pbData,blob.cbData/sizeof(wchar_t)));
    LocalFree(blob.pbData);
    while(queue.size()<32){
        auto t=std::make_unique<Task>();
        std::wstring target,stamp;
        Bytes offset=0,total=0,cap=0;
        if(!(data>>std::quoted(target)>>std::quoted(t->url)>>std::quoted(t->finalUrl)>>
             std::quoted(t->validator)>>offset>>total>>cap>>std::quoted(stamp)))break;
        if(!net::valid(t->url)||!target.ends_with(L".download"))continue;
        t->target=target;t->cap=cap;t->phase=Paused;
        if(!stamp.empty()){
            auto part=target+L".part";
            HANDLE h=CreateFile(part.c_str(),GENERIC_WRITE|FILE_READ_ATTRIBUTES,0,nullptr,OPEN_EXISTING,
                                FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
            if(h==INVALID_HANDLE_VALUE||fingerprint(h)!=stamp||!SetFilePointerEx(h,{},nullptr,FILE_END)){
                if(h!=INVALID_HANDLE_VALUE)CloseHandle(h);
                t->phase=Failed;t->error=L"Partial file missing or changed";
            }else{
                t->part=part;t->file=h;t->bytes=offset;t->total=total;
            }
        }
        queue.push_back(std::move(t));
    }
    DeleteFile(path.c_str());
}
void shutdown(){
    if(!pending())return;
    for(auto& t:manager().tasks)t->thread.request_stop();
    browser().transfers.reset();
}
std::vector<Row> rows(){
    auto& queue=manager().tasks;
    std::vector<Row> result;
    for(auto& t:queue)result.push_back(describe(*t));
    return result;
}
Row row(Identity id){
    auto& queue=manager().tasks;
    for(auto& t:queue)if(t->id==id)return describe(*t);
    return {};
}
void control(Identity id,bool cancel){
    auto& queue=manager().tasks;
    for(auto& item:queue)if(item->id==id){
        auto& t=*item;
        manager().dirty=true;
        if(cancel)t.cancel=true;
        if(t.phase==Active){t.held=true;t.thread.request_stop();}
        else if(cancel)t.phase=Canceled;
        else if(t.phase==Queued)t.phase=Paused;
        else if(t.phase==Paused||t.phase==Failed){
            t.phase=Queued;t.held=false;t.next=0;t.retries=0;
        }
        return;
    }
}
bool poll(){
    auto& queue=manager().tasks;
    if(queue.empty())return std::exchange(manager().dirty,false);
    auto now=GetTickCount64();
    bool off=net::offline()||browser().closing;
    int activeCount=0;
    for(auto& item:queue){
        auto& t=*item;
        if(t.phase!=Active)continue;
        if(off)t.thread.request_stop();
        if(t.result==Active){
            ++activeCount;
            if(now-t.stamp>=500){
                auto bytes=t.bytes.load();
                t.speed=bytes>=t.last?(bytes-t.last)*1000/(now-t.stamp):0;
                t.last=bytes;t.stamp=now;
            }
            continue;
        }
        t.thread.join();
        t.phase=t.result;
        if(t.phase!=Finished){
            if(t.cancel)t.phase=Canceled;
            else if(t.held)t.phase=Paused;
            else if(off||t.phase==Paused)t.phase=Queued;
            else if(t.retries<3&&(t.error.starts_with(L"Network")||t.error.starts_with(L"HTTP 5")||
                t.error==L"Incomplete response"||t.error==L"Session changed")){
                t.phase=Queued;t.next=now+(1000ull<<t.retries++);
            }
        }
        manager().dirty=true;
    }
    std::vector<BrowserEvent> completed;
    std::erase_if(queue,[&](auto& t){
        if(t->phase!=Finished&&t->phase!=Canceled)return false;
        completed.push_back({EventType::Download,t->owner,t->phase==Finished?1:2});
        return true;
    });
    if(!off)for(auto& t:queue){
        if(activeCount>=concurrency)break;
        if(t->phase==Queued&&t->next<=now){start(*t);++activeCount;manager().dirty=true;}
    }
    for(auto e:completed)browser().events.emit(e);
    return std::exchange(manager().dirty,false);
}
std::wstring status(){
    auto& queue=manager().tasks;
    if(net::offline())return L"Offline   /   Transfers suspended";
    if(queue.empty())return {};
    Bytes rate=0;int active=0;
    for(auto& t:queue)if(t->phase==Active){rate+=t->speed;++active;}
    return std::to_wstring(active)+L" active   /   "+std::to_wstring(queue.size())+L" tasks   /   "+sizeText(rate)+L"/s";
}
void begin(HWND w){
    auto& queue=manager().tasks;
    if(browser().closing||tabs[active].privateMode||queue.size()>=32){
        MessageBox(w,L"Use a regular tab with fewer than 32 queued tasks.",L"Downloads",MB_OK);return;
    }
    auto value=tabs[active].location;
    if(!net::valid(value)&&net::valid(L"https://"+value))value=L"https://"+value;
    Prompt p{L"Download HTTP / HTTPS URL",net::valid(value)?value:L"https://"};
    if(!prompt(w,p))return;
    if(!net::valid(p.value)){MessageBox(w,L"Enter a valid HTTP or HTTPS address.",L"Downloads",MB_OK);return;}
    if(!_wcsnicmp(p.value.c_str(),L"http://",7)&&MessageBox(w,L"This link uses unencrypted HTTP. Download anyway?",L"Downloads",MB_YESNO|MB_DEFBUTTON2|MB_ICONWARNING)!=IDYES)return;
    PWSTR folder=nullptr;
    if(FAILED(SHGetKnownFolderPath(FOLDERID_Downloads,KF_FLAG_CREATE,nullptr,&folder))){
        MessageBox(w,L"Cannot open the Downloads folder.",L"Downloads",MB_OK);return;
    }
    auto task=std::make_unique<Task>();
    auto path=p.value.substr(0,p.value.find_first_of(L"?#"));
    auto name=path.substr(path.find_last_of(L'/')+1,100);
    for(auto& c:name)if(!iswalnum(c)&&c!=L'.'&&c!=L'-')c=L'_';
    if(name.empty())name=L"file";
    task->target=std::filesystem::path(folder)/(L"NB-"+std::to_wstring(task->id%1000000)+L"-"+name+L".download");
    CoTaskMemFree(folder);
    task->owner=tabs[active].uid;task->url=p.value;
    queue.push_back(std::move(task));manager().dirty=true;
    poll();
}
#ifdef BROWSER_SMOKE_TEST
bool checkDownload(){
    return strongValidator(L"\"v1\"")&&!strongValidator(L"W/\"weak\"")&&!strongValidator(L"\"unterminated")&&
        !net::valid(L"file:///tmp")&&rangeMatches(L"bytes 5-9/10",5,10,5)&&
        !rangeMatches(L"bytes 0-9/10",5,10,10)&&!rangeMatches(L"bytes 5-9/11",5,10,5);
}
bool checkHttps(){
    Task task;
    task.target=markFile().parent_path()/L"intro.png.download";
    task.url=L"https://raw.githubusercontent.com/goashir/NanoByte/7afc56480788c3e73c7d294e3786750625e06c23/intro.png";
    auto phase=transfer(task,{});
    if(phase!=Finished){
        std::wofstream("build/https.log")<<task.error;
        return false;
    }
    std::ifstream actual(task.target,std::ios::binary),expected("intro.png",std::ios::binary);
    bool ok=task.bytes>0&&actual&&expected&&std::equal(std::istreambuf_iterator<char>(actual),{},
            std::istreambuf_iterator<char>(expected),std::istreambuf_iterator<char>());
    std::wofstream("build/https.log")<<task.bytes<<L" bytes. Matches local file: "<<ok;
    actual.close();std::filesystem::remove(task.target);
    return ok;
}
bool checkTransfer(std::wstring url,TransferCheck mode){
    auto& queue=manager().tasks;
    auto t=std::make_unique<Task>();
    auto path=markFile().parent_path()/L"sample.download";
    t->target=path;t->url=url;
    auto id=t->id;
    queue.push_back(std::move(t));
    for(int i=0;i<600;i++){
        poll();
        if(queue.empty())return false;
        if(queue.front()->bytes>=4096)break;
        Sleep(10);
    }
    if(!queue.front()->bytes)return false;
    if(mode==TransferCheck::Switch){
        net::setBackend(net::backend()==net::Backend::Curl?net::Backend::WinHttp:net::Backend::Curl);
    }else if(mode==TransferCheck::Pause){
        control(id,false);
        for(int i=0;i<300&&!queue.empty()&&queue.front()->phase==Active;i++){Sleep(10);poll();}
        if(queue.empty()||queue.front()->phase!=Paused||!queue.front()->bytes)return false;
        if(!park()||pending())return false;
        restore();
        if(queue.empty()||queue.front()->phase!=Paused||!queue.front()->bytes)return false;
        control(queue.front()->id,false);
    }
    for(int i=0;i<1000&&pending();i++){poll();Sleep(10);}
    std::ifstream input(path,std::ios::binary);
    std::string data((std::istreambuf_iterator<char>(input)),{});
    input.close();std::filesystem::remove(path);
    return data==std::string(262144,'X');
}
#endif
}
