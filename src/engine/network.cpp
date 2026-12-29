#include "network.h"
#include <algorithm>
#include <vector>
#include <deque>
#include <mutex>
#include <thread>
#include <condition_variable>
#include <list>
#include <cwctype>
namespace net {
namespace {
struct Cached {
    std::wstring key,title,body,etag;
    ULONGLONG until;
};
struct Context {
    std::shared_ptr<Session> session;
    std::list<Cached> cache;
};
struct Work {
    std::weak_ptr<Page> page;
    std::wstring url;
    bool priv;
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
    if(url.empty()||url.size()>32767||url.find_first_of(L"\r\n\t\\")!=url.npos) return false;
    u.dwStructSize=sizeof(u);
    u.dwHostNameLength=u.dwUrlPathLength=u.dwExtraInfoLength=u.dwUserNameLength=u.dwPasswordLength=DWORD(-1);
    return WinHttpCrackUrl(url.c_str(),0,0,&u)&&u.dwHostNameLength&&!u.dwUserNameLength&&!u.dwPasswordLength&&
           (u.nScheme==INTERNET_SCHEME_HTTP||u.nScheme==INTERNET_SCHEME_HTTPS);
}
std::wstring lower(std::wstring s){for(auto& c:s)c=towlower(c);return s;}
std::wstring decode(const std::string& data){
    if(data.empty()) return {};
    int len=MultiByteToWideChar(CP_UTF8,0,data.data(),int(data.size()),nullptr,0);
    std::wstring out(len,0);
    MultiByteToWideChar(CP_UTF8,0,data.data(),int(data.size()),out.data(),len);
    return out;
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
    c={};
}
void configure(bool off,const std::wstring& address){
    auto& s=service();std::lock_guard lock(s.guard);
    s.disconnected=off;
    if(address==s.proxy)return;
    s.proxy=address;
    for(auto& c:s.contexts){
        if(c.session)c.session->stopped=true;
        c.session.reset();
    }
}
std::wstring Response::header(DWORD code) const {
    DWORD n=0;
    WinHttpQueryHeaders(request.h,code,nullptr,nullptr,&n,nullptr);
    if(!n||n>65536)return {};
    std::wstring out(n/2,0);
    if(!WinHttpQueryHeaders(request.h,code,nullptr,out.data(),&n,nullptr))return {};
    out.resize(n/2);return out;
}
bool Response::open(std::wstring url,bool priv,const std::wstring& headers,bool download){
    URL_COMPONENTS u{};
    if(!split(url,u)){error=L"Invalid HTTP or HTTPS address";return false;}
    auto& s=service();
    {
        std::lock_guard lock(s.guard);
        if(s.disconnected){error=L"Offline";return false;}
        auto& current=s.contexts[priv].session;
        if(!current)current=std::make_shared<Session>(s.proxy);
        session=current;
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
    if(WinHttpReadData(request.h,buffer,capacity,&bytes))return true;
    error=reason(GetLastError());return false;
}
namespace {
void receive(Page& page,const std::wstring& url,bool priv){
    auto& s=service();
    auto& ctx=s.contexts[priv];
    Cached old{};
    {
        std::lock_guard lock(s.guard);
        auto& cache=ctx.cache;
        for(auto it=cache.begin();it!=cache.end();++it) if(it->key==url){
            cache.splice(cache.begin(),cache,it);
            old=cache.front();
            if(s.disconnected||old.until>GetTickCount64()){
                page.title=(s.disconnected?L"Offline copy   /   ":L"Cache   /   ")+old.title;
                page.body=old.body;
                return;
            }
            break;
        }
    }
    Response r;
    page.percent=8;
    if(!r.open(url,priv,old.etag.empty()?L"":L"If-None-Match: "+old.etag+L"\r\n")){
        page.title=r.error;return;
    }
    page.url=r.finalUrl;
    auto type=lower(r.header(WINHTTP_QUERY_CONTENT_TYPE));
    page.title=L"HTTP "+std::to_wstring(r.status)+L"   /   "+type;
    if(r.status==304&&!old.etag.empty()){
        page.body=old.body;page.title=L"Revalidated   /   "+old.title;return;
    }
    if(r.status==200){
        std::lock_guard lock(s.guard);
        ctx.cache.remove_if([&](auto& e){return e.key==url;});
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
    page.body=decode(body);
    if(truncated){page.body+=L"\n\n[Preview limited to 64 KiB]";return;}
    auto cc=lower(r.header(WINHTTP_QUERY_CACHE_CONTROL));
    auto at=cc.find(L"max-age=");
    if(r.status!=200||r.finalUrl!=url||at==cc.npos||cc.find(L"public")==cc.npos||
       cc.find(L"no-store")!=cc.npos||cc.find(L"no-cache")!=cc.npos||cc.find(L"private")!=cc.npos||
       cc.find(L"must-revalidate")!=cc.npos||!r.header(WINHTTP_QUERY_SET_COOKIE).empty()||
       !r.header(WINHTTP_QUERY_VARY).empty())return;
    auto ttl=std::min(3600ul,wcstoul(cc.c_str()+at+8,nullptr,10));
    auto age=wcstoul(r.header(WINHTTP_QUERY_AGE).c_str(),nullptr,10);
    std::lock_guard lock(s.guard);
    if(ctx.session!=r.session||page.cancel)return;
    ctx.cache.push_front({url,page.title,page.body,r.header(WINHTTP_QUERY_ETAG),GetTickCount64()+(ttl>age?ttl-age:0)*1000});
    if(ctx.cache.size()>32)ctx.cache.pop_back();
}
void run(std::stop_token stop){
    auto& s=service();
    for(;;){
        std::unique_lock lock(s.guard);
        if(!s.signal.wait(lock,stop,[&]{return !s.queue.empty();})||stop.stop_requested())return;
        auto work=std::move(s.queue.front());s.queue.pop_front();
        lock.unlock();
        if(auto page=work.page.lock();page&&!page->cancel){
            try{receive(*page,work.url,work.priv);}catch(...){page->title=L"Network request failed";}
            page->done=true;
        }
    }
}
}
std::shared_ptr<Page> fetch(std::wstring url,bool priv){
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
    auto& s=service();
    auto page=std::make_shared<Page>();
    std::lock_guard lock(s.guard);
    try{
        if(s.threads.empty())for(int i=0;i<3;i++)s.threads.emplace_back(run);
    }catch(...){page->title=L"Network service unavailable";page->done=true;return page;}
    std::erase_if(s.queue,[](auto& w){return w.page.expired();});
    s.queue.push_back({page,std::move(url),priv});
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
