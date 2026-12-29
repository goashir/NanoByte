#include "network.h"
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
    bool disconnected=false;
    std::wstring proxy;
    std::condition_variable_any signal;
    std::deque<Work> queue;
    std::vector<std::jthread> threads;
};
Service& service(){static Service s;return s;}
std::wstring reason(DWORD code){
    switch(code){
        case ERROR_WINHTTP_SECURE_FAILURE:case ERROR_WINHTTP_SECURE_CHANNEL_ERROR:
            return L"TLS or certificate verification failed";
        case ERROR_WINHTTP_NAME_NOT_RESOLVED:return L"DNS lookup failed";
        case ERROR_WINHTTP_TIMEOUT:return L"Network timeout";
        case ERROR_WINHTTP_REDIRECT_FAILED:return L"Unsafe or excessive redirects";
        case ERROR_WINHTTP_CANNOT_CONNECT:return L"Connection failed";
        default:return L"Network error "+std::to_wstring(code);
    }
}
bool split(const std::wstring& url,URL_COMPONENTS& u){
    if(url.empty()||url.size()>32767||url.find(wchar_t(0))!=url.npos||url.find_first_of(L"\r\n\t\\")!=url.npos) return false;
    u.dwStructSize=sizeof(u);
    u.dwHostNameLength=u.dwUrlPathLength=u.dwExtraInfoLength=u.dwUserNameLength=u.dwPasswordLength=DWORD(-1);
    return WinHttpCrackUrl(url.c_str(),0,0,&u)&&u.dwHostNameLength&&!u.dwUserNameLength&&!u.dwPasswordLength&&
           (u.nScheme==INTERNET_SCHEME_HTTP||u.nScheme==INTERNET_SCHEME_HTTPS);
}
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
bool valid(const std::wstring& url){URL_COMPONENTS u{};return split(url,u);}
Session::Session(const std::wstring& proxy){
    bool direct=proxy==L"direct";
    pool.h=WinHttpOpen(L"NanoByte/0.01",proxy.empty()?WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY:
        direct?WINHTTP_ACCESS_TYPE_NO_PROXY:WINHTTP_ACCESS_TYPE_NAMED_PROXY,
        proxy.empty()||direct?nullptr:proxy.c_str(),nullptr,0);
    if(pool.h) WinHttpSetTimeouts(pool.h,5000,6000,8000,10000);
}
bool offline(){auto& s=service();std::lock_guard lock(s.guard);return s.disconnected;}
std::wstring proxy(){auto& s=service();std::lock_guard lock(s.guard);return s.proxy;}
void clear(bool priv){
    auto& s=service();std::lock_guard lock(s.guard);
    auto& c=s.contexts[priv];
    if(c.session)c.session->stopped=true;
    c.session.reset();c.cache.clear();++c.generation;
}
void configure(bool off,const std::wstring& address){
    auto& s=service();std::lock_guard lock(s.guard);
    if(s.disconnected!=off)for(auto& ctx:s.contexts)++ctx.generation;
    s.disconnected=off;
    if(address==s.proxy)return;
    s.proxy=address;
    for(auto& c:s.contexts){
        if(c.session)c.session->stopped=true;
        c.session.reset();c.cache.clear();++c.generation;
    }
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
std::wstring Response::header(DWORD code) const {
    DWORD index=0;
    std::wstring result;
    for(;;){
        DWORD n=0,probe=index;
        WinHttpQueryHeaders(request.h,code,nullptr,nullptr,&n,&probe);
        if(!n)return result;
        if(n>65536||result.size()+n/2>32768)return {};
        std::wstring out(n/2,0);
        auto before=index;
        if(!WinHttpQueryHeaders(request.h,code,nullptr,out.data(),&n,&index))return {};
        if(!result.empty())result+=L",";
        result.append(out.data(),n/2);
        if(code!=WINHTTP_QUERY_CACHE_CONTROL||index<=before)return result;
    }
}
bool Response::open(std::wstring url,bool priv,const std::wstring& headers,bool download,const unsigned long long* expected){
    URL_COMPONENTS u{};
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
            auto generation=ctx.generation;
            lock.unlock();
            auto candidate=std::make_shared<Session>(address);
            lock.lock();
            if(generation!=ctx.generation){error=L"Session changed";return false;}
            if(!ctx.session&&candidate->pool.h)ctx.session=std::move(candidate);
            if(!ctx.session){error=L"Cannot initialize network session";return false;}
            session=ctx.session;
        }
    }
    auto fail=[&]{error=reason(GetLastError());return false;};
    if(!session->pool.h){error=L"Cannot initialize proxy or session";return false;}
    std::wstring host(u.lpszHostName,u.dwHostNameLength),path=L"/";
    if(u.dwUrlPathLength)path.assign(u.lpszUrlPath,u.dwUrlPathLength);
    if(u.dwExtraInfoLength)path.append(u.lpszExtraInfo,u.dwExtraInfoLength);
    if(auto pos=path.find(L'#');pos!=path.npos)path.resize(pos);
    connection.h=WinHttpConnect(session->pool.h,host.c_str(),u.nPort,0);
    if(!connection.h)return fail();
    request.h=WinHttpOpenRequest(connection.h,L"GET",path.c_str(),nullptr,nullptr,nullptr,
        u.nScheme==INTERNET_SCHEME_HTTPS?WINHTTP_FLAG_SECURE:0);
    if(!request.h)return fail();
    DWORD policy=WINHTTP_OPTION_REDIRECT_POLICY_DISALLOW_HTTPS_TO_HTTP,redirects=8;
    DWORD disabled=WINHTTP_DISABLE_AUTHENTICATION;
    if(!WinHttpSetOption(request.h,WINHTTP_OPTION_REDIRECT_POLICY,&policy,sizeof(policy))||
       !WinHttpSetOption(request.h,WINHTTP_OPTION_MAX_HTTP_AUTOMATIC_REDIRECTS,&redirects,sizeof(redirects))||
       !WinHttpSetOption(request.h,WINHTTP_OPTION_DISABLE_FEATURE,&disabled,sizeof(disabled)))return fail();
    if(!download){
        DWORD compression=WINHTTP_DECOMPRESSION_FLAG_GZIP|WINHTTP_DECOMPRESSION_FLAG_DEFLATE;
        WinHttpSetOption(request.h,WINHTTP_OPTION_DECOMPRESSION,&compression,sizeof(compression));
    }
    if(session->stopped||offline()){error=L"Session changed";return false;}
    if(!WinHttpSendRequest(request.h,headers.empty()?nullptr:headers.c_str(),DWORD(headers.size()),nullptr,0,0,0)||
       !WinHttpReceiveResponse(request.h,nullptr))return fail();
    DWORD n=sizeof(status);
    if(!WinHttpQueryHeaders(request.h,WINHTTP_QUERY_STATUS_CODE|WINHTTP_QUERY_FLAG_NUMBER,nullptr,&status,&n,nullptr))return fail();
    std::wstring actual(32768,0);n=DWORD(actual.size()*2);
    if(!WinHttpQueryOption(request.h,WINHTTP_OPTION_URL,actual.data(),&n))return fail();
    finalUrl=actual.c_str();
    if(session->stopped||offline()){error=L"Session changed";return false;}
    return true;
}
bool Response::read(char* buffer,DWORD capacity,DWORD& bytes){
    if(session->stopped||offline()){error=L"Session changed";return false;}
    if(WinHttpReadData(request.h,buffer,capacity,&bytes)){
        if(session->stopped||offline()){error=L"Session changed";return false;}
        return true;
    }
    error=reason(GetLastError());return false;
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
    Response r;
    page.percent=8;
    if(!r.open(url,priv,old.etag.empty()?L"":L"If-None-Match: "+old.etag+L"\r\n",false,&generation)){
        page.title=r.error;return;
    }
    page.url=r.finalUrl;
    auto type=lower(r.header(WINHTTP_QUERY_CONTENT_TYPE));
    page.title=L"HTTP "+std::to_wstring(r.status)+L"   /   "+type;
    auto cc=lower(r.header(WINHTTP_QUERY_CACHE_CONTROL));
    auto until=expiry(cc,r.header(WINHTTP_QUERY_AGE));
    bool eligible=r.finalUrl==url&&r.header(WINHTTP_QUERY_SET_COOKIE).empty()&&
                  r.header(WINHTTP_QUERY_VARY).empty();
    auto etag=r.header(WINHTTP_QUERY_ETAG);
    if(etag.size()>1024||etag.find_first_of(L"\r\n")!=etag.npos)etag.clear();
    auto store=[&](Cached entry){
        auto cost=entry.bytes.size()+(entry.title.size()+entry.etag.size())*sizeof(wchar_t);
        std::lock_guard lock(s.guard);
        if(ctx.generation==generation&&ctx.session==r.session&&!page.cancel)
            ctx.cache.put(url,std::move(entry),cost);
    };
    if(r.status==304&&eligible&&!old.etag.empty()&&(etag.empty()||etag==old.etag)){
        page.bytes=old.bytes;page.title=L"Revalidated   /   "+old.title;
        if(until){old.until=*until;store(std::move(old));return;}
        if(cc.empty())return;
    }
    if(r.status==200||r.status==304||r.status==404||r.status==410){
        std::lock_guard lock(s.guard);
        if(ctx.generation!=generation||page.cancel)return;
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
        if(page.cancel)return;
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
        if(auto page=work.page.lock();page&&!page->cancel){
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
