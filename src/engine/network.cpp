#include "transport.h"
#include <algorithm>
#include <vector>
#include <deque>
#include <mutex>
#include <thread>
#include <condition_variable>
#include "../storage/lru.h"
#include <optional>
#include <cwctype>
namespace net {
namespace {
struct Cached {
    std::wstring title,etag;
    std::string bytes;
    ULONGLONG until;
};
struct Context {
    std::shared_ptr<Session> session;
    LruCache<Cached> cache{32,1u<<20};
    unsigned long long generation=0;
};
struct Work {
    std::weak_ptr<Page> page;
    std::wstring url;
    bool priv;
    unsigned long long generation;
};
struct Service {
    std::mutex guard;
    Context contexts[2];
    Backend backend=Backend::Curl;
    bool disconnected=false;
    std::wstring proxy;
    std::condition_variable_any signal;
    std::deque<Work> queue;
    std::vector<std::jthread> threads;
};
Service& service(){static Service s;return s;}
std::wstring lower(std::wstring s){for(auto& c:s)c=towlower(c);return s;}
// Only accept unambiguous public max-age responses. No heuristic caching.
std::optional<ULONGLONG> expiry(std::wstring cc,const std::wstring& age){
    std::optional<DWORD> ttl;
    bool shared=false;
    for(size_t from=0;from<cc.size();){
        auto end=cc.find(L',',from);
        auto directive=cc.substr(from,end-from);
        auto first=directive.find_first_not_of(L" \t");
        if(first==directive.npos)return {};
        directive=directive.substr(first,directive.find_last_not_of(L" \t")-first+1);
        if(directive==L"public")shared=true;
        else if(directive.starts_with(L"max-age=")){
            auto seconds=directive.substr(8);
            if(ttl||seconds.empty()||seconds.find_first_not_of(L"0123456789")!=seconds.npos)return {};
            ttl=std::min(3600ul,wcstoul(seconds.c_str(),nullptr,10));
        }else if(directive!=L"immutable")return {};
        if(end==cc.npos)break;
        from=end+1;
    }
    if(!ttl||!shared||age.find_first_not_of(L"0123456789")!=age.npos)return {};
    auto elapsed=wcstoul(age.c_str(),nullptr,10);
    return GetTickCount64()+(*ttl>elapsed?*ttl-elapsed:0)*1000ull;
}
}
bool split(const std::wstring& url,URL_COMPONENTS& u){
    if(url.empty()||url.size()>32767||url.find(wchar_t(0))!=url.npos||url.find_first_of(L"\r\n\t\\")!=url.npos) return false;
    u.dwStructSize=sizeof(u);
    u.dwHostNameLength=u.dwUrlPathLength=u.dwExtraInfoLength=u.dwUserNameLength=u.dwPasswordLength=DWORD(-1);
    return WinHttpCrackUrl(url.c_str(),0,0,&u)&&u.dwHostNameLength&&!u.dwUserNameLength&&!u.dwPasswordLength&&
           (u.nScheme==INTERNET_SCHEME_HTTP||u.nScheme==INTERNET_SCHEME_HTTPS);
}
bool valid(const std::wstring& url){URL_COMPONENTS u{};return split(url,u);}
Backend backend(){auto& s=service();std::lock_guard lock(s.guard);return s.backend;}
namespace {
void invalidate(Context& c){
    if(c.session)c.session->interrupt();
    c.session.reset();c.cache.clear();++c.generation;
}
}
void setBackend(Backend value){
    auto& s=service();std::lock_guard lock(s.guard);
    if(value==s.backend)return;
    s.backend=value;
    for(auto& c:s.contexts)invalidate(c);
}
bool offline(){auto& s=service();std::lock_guard lock(s.guard);return s.disconnected;}
std::wstring proxy(){auto& s=service();std::lock_guard lock(s.guard);return s.proxy;}
void clear(bool priv){
    auto& s=service();std::lock_guard lock(s.guard);
    invalidate(s.contexts[priv]);
}
void configure(bool off,const std::wstring& address){
    auto& s=service();std::lock_guard lock(s.guard);
    if(s.disconnected!=off)for(auto& ctx:s.contexts){
        ++ctx.generation;
        if(off&&ctx.session)ctx.session->interrupt();
    }
    s.disconnected=off;
    if(address==s.proxy)return;
    s.proxy=address;
    for(auto& c:s.contexts)invalidate(c);
}
CacheStats stats(bool priv){
    auto& s=service();std::lock_guard lock(s.guard);
    auto& cache=s.contexts[priv].cache;
    return {cache.size(),cache.bytes()};
}
void clearCache(bool priv){
    auto& s=service();std::lock_guard lock(s.guard);
    auto& c=s.contexts[priv];
    c.cache.clear();++c.generation;
}
void trimCaches(){
    auto& s=service();std::lock_guard lock(s.guard);
    for(auto& c:s.contexts)c.cache.clear();
}
bool Response::open(std::wstring url,bool priv,const std::wstring& headers,bool download,const unsigned long long* expected){
    URL_COMPONENTS u{};
    stream.reset();
    session.reset();
    static_cast<Metadata&>(*this)={};
    error.clear();
    if(!split(url,u)){error=L"Invalid HTTP or HTTPS address";return false;}
    auto& s=service();
    {
        std::unique_lock lock(s.guard);
        if(s.disconnected){error=L"Offline";return false;}
        auto& ctx=s.contexts[priv];
        if(expected&&*expected!=ctx.generation){error=L"Session changed";return false;}
        session=ctx.session;
        if(!session){
            auto address=s.proxy;
            auto backend=s.backend;
            auto generation=ctx.generation;
            lock.unlock();
            auto candidate=backend==Backend::Curl?curlSession(address):winSession(address);
            lock.lock();
            if(generation!=ctx.generation){error=L"Session changed";return false;}
            if(!ctx.session)ctx.session=std::move(candidate);
            if(!ctx.session){error=L"Cannot initialize network session";return false;}
            session=ctx.session;
        }
        epoch=session->epoch;
    }
    if(!interrupted())stream=session->open(*this,url,headers,download);
    if(interrupted()){error=L"Session changed";return false;}
    return bool(stream);
}
bool Response::read(char* buffer,DWORD capacity,DWORD& bytes){
    bytes=0;
    if(!stream||interrupted()){error=L"Session changed";return false;}
    bool ok=stream->read(*this,buffer,capacity,bytes);
    if(interrupted()){error=L"Session changed";return false;}
    return ok;
}
namespace {
void receive(Page& page,const std::wstring& url,bool priv,unsigned long long generation){
    auto& s=service();
    auto& ctx=s.contexts[priv];
    page.url=url;
    Cached old{};
    {
        std::lock_guard lock(s.guard);
        if(generation!=ctx.generation){page.title=L"Session changed";return;}
        if(auto item=ctx.cache.find(url)){
            if(s.disconnected||item->until>GetTickCount64()){
                page.title=(s.disconnected?L"Offline copy   /   ":L"Cache   /   ")+item->title;
                page.bytes=item->bytes;
                return;
            }
            if(!item->etag.empty())old=*item;
        }
    }
    Response r(page.cancel.get_token());
    page.percent=8;
    if(!r.open(url,priv,old.etag.empty()?L"":L"If-None-Match: "+old.etag+L"\r\n",false,&generation)){
        page.title=r.error;return;
    }
    page.url=r.finalUrl;
    auto type=lower(r.header(Header::Type));
    page.title=(r.http3?L"HTTP/3 ":r.http2?L"HTTP/2 ":L"HTTP ")+std::to_wstring(r.status)+L"   /   "+type;
    auto cc=lower(r.header(Header::CacheControl));
    auto until=expiry(cc,r.header(Header::Age));
    bool eligible=r.finalUrl==url&&r.header(Header::SetCookie).empty()&&
                  r.header(Header::Vary).empty();
    auto etag=r.header(Header::ETag);
    if(etag.size()>1024||etag.find_first_of(L"\r\n")!=etag.npos)etag.clear();
    auto store=[&](Cached entry){
        auto cost=entry.bytes.size()+(entry.title.size()+entry.etag.size())*sizeof(wchar_t);
        std::lock_guard lock(s.guard);
        if(ctx.generation==generation&&ctx.session==r.session&&!page.cancel.stop_requested())
            ctx.cache.put(url,std::move(entry),cost);
    };
    if(r.status==304&&eligible&&!old.etag.empty()&&(etag.empty()||etag==old.etag)){
        page.bytes=old.bytes;page.title=L"Revalidated   /   "+old.title;
        if(until){old.until=*until;store(std::move(old));return;}
        if(cc.empty())return;
    }
    if(r.status==200||r.status==304||r.status==404||r.status==410){
        std::lock_guard lock(s.guard);
        if(ctx.generation!=generation||page.cancel.stop_requested())return;
        ctx.cache.erase(url);
        if(r.status==304)return;
    }
    if(!type.starts_with(L"text/")&&type.find(L"json")==type.npos&&type.find(L"xml")==type.npos){
        page.body=L"Binary response. Use Ctrl+J and Download URL to save this file.";return;
    }
    std::string body;
    char data[16384];DWORD n=0;
    constexpr size_t limit=64*1024;
    for(;;){
        if(page.cancel.stop_requested())return;
        if(!r.read(data,sizeof(data),n)){page.title=r.error;return;}
        if(!n)break;
        body.append(data,n);
        page.percent=std::min<unsigned>(95,15+body.size()/900);
        if(body.size()>limit)break;
    }
    bool truncated=body.size()>limit;
    if(truncated)body.resize(limit);
    page.bytes=std::move(body);
    page.truncated=truncated;
    if(!truncated&&eligible&&until&&r.status==200)store({page.title,etag,page.bytes,*until});
}
void run(std::stop_token stop){
    auto& s=service();
    for(;;){
        std::unique_lock lock(s.guard);
        if(!s.signal.wait(lock,stop,[&]{return !s.queue.empty();})||stop.stop_requested())return;
        auto work=std::move(s.queue.front());s.queue.pop_front();
        lock.unlock();
        if(auto page=work.page.lock();page&&!page->cancel.stop_requested()){
            try{receive(*page,work.url,work.priv,work.generation);}catch(...){page->title=L"Network request failed";}
            page->done=true;
        }
    }
}
}
bool external(std::wstring url){
    auto protocol=url.find(L"://");
    if(protocol==url.npos)url=L"https://"+url;
    else if(lower(url.substr(0,protocol))!=L"http"&&lower(url.substr(0,protocol))!=L"https")return {};
    URL_COMPONENTS u{};
    if(!split(url,u))return {};
    auto name=lower(std::wstring(u.lpszHostName,u.dwHostNameLength));
    if(name.ends_with(L"."))name.pop_back();
    if(name.ends_with(L".test")||name.ends_with(L".example")||name.ends_with(L".invalid"))return {};
#ifdef BROWSER_SMOKE_TEST
    if(name!=L"127.0.0.1"&&name!=L"localhost")return {};
#endif
    return true;
}
std::shared_ptr<Page> fetch(std::wstring url,bool priv){
    if(!external(url))return {};
    if(url.find(L"://")==url.npos)url=L"https://"+url;
    if(auto pos=url.find(L'#');pos!=url.npos)url.resize(pos);
    auto& s=service();
    auto page=std::make_shared<Page>();
    std::lock_guard lock(s.guard);
    try{
        if(s.threads.empty())for(int i=0;i<3;i++)s.threads.emplace_back(run);
    }catch(...){page->title=L"Network service unavailable";page->done=true;return page;}
    std::erase_if(s.queue,[](auto& w){return w.page.expired();});
    s.queue.push_back({page,std::move(url),priv,s.contexts[priv].generation});
    s.signal.notify_one();
    return page;
}
void shutdown(){
    configure(true,L"");
    clear(false);clear(true);
    for(auto& thread:service().threads)thread.request_stop();
    service().threads.clear();
}
}
