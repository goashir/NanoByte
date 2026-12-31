#include "transport.h"
#include "worker.h"
#include "web_font.h"
#include "markup_urls.h"
#include "inline_svg.h"
#include "cachelog.h"
#include "../storage/http_cache.h"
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
struct StylesheetBatch {
    std::mutex guard;
    web::Sheets sheets;
    size_t pending=0,cutoff=web::sheetLimit,remainingBytes=web::stylesheetBudget;
    unsigned round=0;
    bool published=false;

    void publish(Page& page){
        if(published)return;
        published=true;
        if(!page.cancel.stop_requested())
            if(auto worker=page.worker.lock())worker->submitStyles(sheets);
        sheets={};
    }
};
namespace {
enum class CacheResult { Miss,Hit,Revalidated };
struct Context {
    std::shared_ptr<Session> session;
    LruCache<Cached> cache{8192,budget::http*budget::MiB};
    LruCache<std::pair<std::shared_ptr<const web::WebFont>,long long>> fonts{96,budget::fonts*budget::MiB};
    size_t hits=0,misses=0;
    void record(const std::wstring& url,CacheResult result,bool disk,TabCache* tab){
        const bool hit=result!=CacheResult::Miss;
        if(hit)++hits;else ++misses;
        if(!tab)return;
        SYSTEMTIME t{};GetLocalTime(&t);
        wchar_t stamp[16];
        swprintf(stamp,16,L"%02d:%02d:%02d",t.wHour,t.wMinute,t.wSecond);
        URL_COMPONENTS u{};
        std::wstring label=result==CacheResult::Revalidated?L"Hit · 304 · ":hit?L"Hit · ":L"Miss   ";
        if(hit)label+=disk?L"Disk   ":L"RAM   ";
        if(split(url,u))label.append(u.lpszHostName,std::min<DWORD>(48,u.dwHostNameLength));
        if(hit)++tab->hits;else ++tab->misses;
        tab->log.push_front({label,stamp});
        if(tab->log.size()>12)tab->log.pop_back();
    }
    std::atomic<unsigned long long> generation=0,cacheEpoch=0;
};
struct Work {
    std::weak_ptr<Page> page;
    std::wstring url;
    bool priv=false;
    unsigned long long generation=0;
    enum class Kind { Document, Stylesheet, Font, Icon, Image };
    std::vector<std::pair<std::wstring,web::FontContainer>> fontSources;
    ULONGLONG fontStart=0;
    Kind kind=Kind::Document;
    unsigned sheetSlots=0;
    bool frame=false;
    std::shared_ptr<StylesheetBatch> batch;
    unsigned imageSlot=0;
    web::FormEncoding encoding=web::FormEncoding::Url;
    std::wstring method=L"GET";
    std::string body;
    Work(std::weak_ptr<Page> owner={},std::wstring target={},bool privateMode=false,unsigned long long epoch=0,
         Kind type=Kind::Document,unsigned slots=0,std::wstring requestMethod=L"GET",std::string requestBody={},unsigned image=0)
        :page(std::move(owner)),url(std::move(target)),priv(privateMode),generation(epoch),kind(type),sheetSlots(slots),imageSlot(image),
         method(std::move(requestMethod)),body(std::move(requestBody)){}
};
struct Service {
    std::mutex guard;
    DiskCache disk;
    Context contexts[2];
    DnsMode dns=DnsMode::System;
    Backend backend=Backend::Curl;
    bool disconnected=false;
    std::wstring proxy;
    std::condition_variable_any signal;
    std::deque<Work> queue;
    std::vector<std::jthread> threads;
};
Service& service(){static Service s;return s;}
// Called under the service lock. Preserve FIFO within each priority.
void enqueue(Service& s,Work work){
    auto position=std::find_if(s.queue.begin(),s.queue.end(),[&](const Work& queued){
        return queued.kind>work.kind;
    });
    s.queue.insert(position,std::move(work));
    s.signal.notify_one();
}
std::wstring lower(std::wstring s){for(auto& c:s)c=towlower(c);return s;}
// HTTP dates use UTC so persistent entries survive process and system restarts.
long long date(const std::wstring& text){
    SYSTEMTIME t{};FILETIME ft{};
    if(text.empty()||!WinHttpTimeToSystemTime(text.c_str(),&t)||!SystemTimeToFileTime(&t,&ft))return 0;
    return ((static_cast<long long>(ft.dwHighDateTime)<<32)|ft.dwLowDateTime)/10000000-11644473600LL;
}
std::optional<long long> expiry(std::wstring cc,const Metadata& r,bool& strict){
    const auto& age=r.header(Header::Age);
    auto now=std::time(nullptr),sent=date(r.header(Header::Date));
    bool check=false;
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
        }else if(directive==L"must-revalidate")strict=true;
        else if(directive==L"no-cache")strict=check=true;
        // This is a browser cache. Shared-cache lifetimes don't override
        // max-age, and we revalidate stale entries before showing them online.
        else if(directive!=L"immutable"&&directive!=L"proxy-revalidate"&&
                !directive.starts_with(L"s-maxage=")&&!directive.starts_with(L"stale-while-revalidate=")&&
                !directive.starts_with(L"stale-if-error="))return {};
        if(end==cc.npos)break;
        from=end+1;
    }
    if(check)ttl=0;
    if(!ttl){
        auto exp=date(r.header(Header::Expires));
        if(exp)ttl=DWORD(std::clamp<long long>(exp-(sent?sent:now),0,3600));
    }
    if(!ttl||!shared||age.find_first_not_of(L"0123456789")!=age.npos)return {};
    auto elapsed=wcstoul(age.c_str(),nullptr,10);
    return now+*ttl-std::max<long long>(elapsed,sent?now-sent:0);
}
}
bool split(const std::wstring& url,URL_COMPONENTS& u){
    if(url.empty()||url.size()>32767||url.find(wchar_t(0))!=url.npos||url.find_first_of(L"\r\n\t\\")!=url.npos) return false;
    u.dwStructSize=sizeof(u);
    u.dwHostNameLength=u.dwUrlPathLength=u.dwExtraInfoLength=u.dwUserNameLength=u.dwPasswordLength=DWORD(-1);
    return WinHttpCrackUrl(url.c_str(),0,0,&u)&&u.dwHostNameLength&&!u.dwUserNameLength&&!u.dwPasswordLength&&
           (u.nScheme==INTERNET_SCHEME_HTTP||u.nScheme==INTERNET_SCHEME_HTTPS);
}
void diskPath(std::wstring path){service().disk.open(path);}
void adapt(size_t committed){
    auto mib=committed>>20;
    auto limit=budget::cacheMiB(mib);
    auto& s=service();std::lock_guard lock(s.guard);
    for(auto& c:s.contexts){c.cache.resize(limit<<20);c.fonts.resize(std::min(budget::fonts,limit)<<20);}
}
bool valid(const std::wstring& url){URL_COMPONENTS u{};return split(url,u);}
Backend backend(){auto& s=service();std::lock_guard lock(s.guard);return s.backend;}
namespace {
void invalidate(Context& c){
    if(c.session)c.session->interrupt();
    c.session.reset();c.cache.clear();c.fonts.clear();c.hits=c.misses=0;++c.generation;
}
}
DnsMode dnsMode(){auto& s=service();std::lock_guard lock(s.guard);return s.dns;}
void setDnsMode(DnsMode mode){
    auto& s=service();std::lock_guard lock(s.guard);
    if(mode==s.dns)return;
    s.dns=mode;
    for(auto& c:s.contexts)invalidate(c);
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
    if(!priv)s.disk.clear();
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
TabCache cacheSnapshot(const std::shared_ptr<TabCache>& tab,bool includeLog){
    auto& s=service();std::lock_guard lock(s.guard);
    if(!tab)return {};
    if(includeLog)return *tab;
    return {tab->hits,tab->misses,{}};
}
CacheStats stats(bool priv){
    auto& s=service();std::lock_guard lock(s.guard);
    auto& cache=s.contexts[priv].cache;
    return {cache.size(),cache.bytes(),s.contexts[priv].hits,s.contexts[priv].misses};
}
void clearCache(bool priv){
    auto& s=service();std::lock_guard lock(s.guard);
    auto& c=s.contexts[priv];
    c.cache.clear();c.fonts.clear();c.hits=c.misses=0;++c.generation;
    if(!priv)s.disk.clear();
}
void trimCaches(){
    auto& s=service();std::lock_guard lock(s.guard);
    for(auto& c:s.contexts){c.cache.clear();c.fonts.clear();}
}
bool Response::open(std::wstring url,bool priv,const std::wstring& headers,bool download,
                    const unsigned long long* expected,const std::wstring& method,std::string_view body){
    URL_COMPONENTS u{};
    stream.reset();
    session.reset();
    static_cast<Metadata&>(*this)={};
    error.clear();
    if((method!=L"GET"&&method!=L"POST")||body.size()>web::formLimit){error=L"Unsupported request";return false;}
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
            auto generation=ctx.generation.load();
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
    if(!interrupted())stream=session->open(*this,url,headers,download,method,body);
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
bool imageMedia(std::wstring_view media){
    return media==L"image/png"||media==L"image/jpeg"||media==L"image/gif"||
           media==L"image/webp"||media==L"image/avif"||media==L"image/svg+xml";
}
bool sameOrigin(const std::wstring&,const std::wstring&);
void receive(Page& page,const std::wstring& url,bool priv,unsigned long long generation,bool css=false,
             const std::wstring& method=L"GET",std::string_view requestBody={},web::FormEncoding formEncoding=web::FormEncoding::Url){
    auto& s=service();
    auto& ctx=s.contexts[priv];
    const bool cacheable=method==L"GET";
    page.url=url;
    page.stage=Stage::Cache;
    std::wstring encoding;
    Cached old{};
    std::optional<Cached> saved;
    unsigned long long cacheEpoch=0;
    {
        std::lock_guard lock(s.guard);
        // RAM is cleared on transport changes. The shared disk cache must
        // match the advertised encoding list for Vary: Accept-Encoding.
        encoding=previewEncoding(s.backend);
        cacheEpoch=ctx.cacheEpoch;
        if(cacheable&&!page.bypassCache)if(auto item=ctx.cache.find(url))saved=*item;
    }
    bool disk=cacheable&&!page.bypassCache&&!priv&&!saved;
    if(disk)saved=s.disk.get(url,encoding);
    {
        std::lock_guard lock(s.guard);
        if(generation!=ctx.generation){page.failed=true;page.title=L"Session changed";return;}
        if(ctx.cacheEpoch!=cacheEpoch)saved.reset();
        if(saved){
            if(disk)ctx.cache.put(url,*saved,saved->cost());
            if(saved->until>std::time(nullptr)||(s.disconnected&&!saved->revalidate)){
                ctx.record(url,CacheResult::Hit,disk,page.cache.get());
                page.title=(s.disconnected?L"Offline copy   /   ":L"Cache   /   ")+saved->title;
                page.bytes=std::move(saved->bytes);
                page.mime=saved->mime;
                return;
            }
            old=std::move(*saved);
        }
    }
    // A conditional request is a hit only when we reuse the stored body.
    auto record=[&](CacheResult result){
        std::lock_guard lock(s.guard);
        if(cacheable&&generation==ctx.generation&&!page.cancel.stop_requested())
            ctx.record(url,result,disk,page.cache.get());
    };
    Response r(page.cancel.get_token());
    r.noRedirect=css;
    r.progress=&page.stage;
    page.percent=8;
    auto requestHeaders=method==L"POST"?L"Content-Type: application/x-www-form-urlencoded\r\n":
        old.etag.empty()?(old.modified.empty()?L"":L"If-Modified-Since: "+old.modified+L"\r\n"):
        L"If-None-Match: "+old.etag+L"\r\n";
    if(method==L"POST"&&formEncoding==web::FormEncoding::Plain)
        requestHeaders=L"Content-Type: text/plain\r\n";
    if(method==L"POST"&&formEncoding==web::FormEncoding::Multipart){
        // Only a locally generated ASCII delimiter can become a header.
        auto end=requestBody.find("\r\n");
        auto boundary=requestBody.substr(0,end);
        if(end!=34||!boundary.starts_with("--")||boundary.substr(2).find_first_not_of("0123456789abcdef")!=boundary.npos){
            page.failed=true;page.title=L"Invalid form boundary";return;
        }
        requestHeaders=L"Content-Type: multipart/form-data; boundary="+std::wstring(boundary.begin()+2,boundary.end())+L"\r\n";
    }
    if(page.bypassCache)requestHeaders+=L"Cache-Control: no-cache\r\nPragma: no-cache\r\n";
    if(!r.open(url,priv,requestHeaders,false,&generation,method,requestBody)){
        record(CacheResult::Miss);page.failed=true;page.title=r.error;return;
    }
    page.stage=Stage::Receiving;
    page.url=r.finalUrl;
    page.httpStatus=r.status;
    // Cached HTML lacks embedding policy metadata. Only a fresh response
    // with no CSP may authorize subdocument requests.
    page.allowFrameFetch=!css&&r.status==200&&r.header(Header::Csp).empty();
    if(css&&(r.status==301||r.status==302||r.status==303||r.status==307||r.status==308)){
        web::markup::Urls base(web::markup::utf8(url));
        auto target=base.target(web::markup::utf8(r.header(Header::Location)));
        if(sameOrigin(url,target))page.url=std::move(target);
        record(CacheResult::Miss);
        return;
    }
    auto type=lower(r.header(Header::Type));
    page.mime=type.substr(0,511);
    page.title=(r.http3?L"HTTP/3 ":r.http2?L"HTTP/2 ":L"HTTP ")+std::to_wstring(r.status)+L"   /   "+type;
    auto cc=lower(r.header(Header::CacheControl));
    bool strict=false;
    auto until=expiry(cc,r,strict);
    auto modified=r.header(Header::Modified);
    if(modified.size()>128||modified.find_first_of(L"\r\n")!=modified.npos||!date(modified))modified.clear();
    auto vary=lower(r.header(Header::Vary));
    auto first=vary.find_first_not_of(L" \t");
    bool supported=vary.empty()||(first!=vary.npos&&
        vary.substr(first,vary.find_last_not_of(L" \t")-first+1)==L"accept-encoding");
    bool eligible=cacheable&&r.finalUrl==url&&r.header(Header::SetCookie).empty()&&supported;
    auto etag=r.header(Header::ETag);
    if(etag.size()>1024||etag.find_first_of(L"\r\n")!=etag.npos)etag.clear();
    auto store=[&](Cached entry){
        if(!cacheable)return;
        auto cost=entry.cost();
        std::lock_guard lock(s.guard);
        if(ctx.cacheEpoch==cacheEpoch&&ctx.generation==generation&&ctx.session==r.session&&!page.cancel.stop_requested()){
            if(!priv)s.disk.put(url,&entry,ctx.generation,generation);
            ctx.cache.put(url,std::move(entry),cost);
        }
    };
    bool validated=r.status==304&&eligible&&(!old.etag.empty()||!old.modified.empty())&&
                   (old.etag.empty()||etag.empty()||etag==old.etag);
    record(validated?CacheResult::Revalidated:CacheResult::Miss);
    if(validated){
        page.bytes=old.bytes;page.mime=old.mime;page.title=L"Revalidated   /   "+old.title;
        // A Last-Modified validation may supply the first ETag. Keep the
        // existing expiry and strictness if Cache-Control wasn't replaced.
        if(until||cc.empty()){
            bool changed=(!etag.empty()&&etag!=old.etag)||(!modified.empty()&&modified!=old.modified)||
                         (!vary.empty()&&old.acceptEncoding!=encoding);
            if(!vary.empty())old.acceptEncoding=encoding;
            if(!etag.empty())old.etag=etag;
            if(!modified.empty())old.modified=modified;
            if(until){old.revalidate=strict;old.until=*until;}
            if(until||changed)store(std::move(old));
            return;
        }
    }
    if(cacheable&&(r.status==200||r.status==304||r.status==404||r.status==410)){
        std::lock_guard lock(s.guard);
        if(ctx.cacheEpoch==cacheEpoch&&!priv&&saved&&!page.cancel.stop_requested())
            s.disk.put(url,nullptr,ctx.generation,generation);
        if(ctx.generation!=generation||page.cancel.stop_requested())return;
        if(ctx.cacheEpoch==cacheEpoch)ctx.cache.erase(url);
        if(r.status==304)return;
    }
    // HTTP error responses can carry a complete site-provided document.
    // Subresources still apply their own status and MIME checks.
    if(css&&(r.status!=200||type.substr(0,type.find_first_of(L"; \t"))!=L"text/css"))return;
    const auto media=type.substr(0,type.find_first_of(L"; \t"));
    const bool image=imageMedia(media);
    if(!type.starts_with(L"text/")&&type.find(L"json")==type.npos&&type.find(L"xml")==type.npos&&!image){
        page.body=L"Binary response. Use Ctrl+J and Download URL to save this file.";return;
    }
    std::string body;
    char data[16384];DWORD n=0;
    const bool html=media==L"text/html";
    const size_t limit=html?web::htmlLimit:css?web::sheetBytes:image?web::imageLimit:web::textLimit;
    for(;;){
        if(page.cancel.stop_requested())return;
        if(!r.read(data,sizeof(data),n)){page.failed=true;page.title=r.error;return;}
        if(!n)break;
        body.append(data,n);
        page.percent=std::min<unsigned>(95,15+body.size()*80/limit);
        if(body.size()>limit)break;
        if(html)if(auto worker=page.worker.lock())worker->submit(body,page.url,page.mime,false);
    }
    bool truncated=body.size()>limit;
    if(truncated)body.resize(limit);
    page.bytes=std::move(body);
    page.truncated=truncated;
    if(!truncated&&eligible&&until&&r.status==200)
        store({page.title,etag,page.bytes,*until,modified,strict,vary.empty()?L"":encoding,page.mime});
}
bool sameOrigin(const std::wstring& document,const std::wstring& url){
    URL_COMPONENTS a{},b{};
    return split(document,a)&&split(url,b)&&a.nScheme==b.nScheme&&a.nPort==b.nPort&&
           a.dwHostNameLength==b.dwHostNameLength&&!_wcsnicmp(a.lpszHostName,b.lpszHostName,a.dwHostNameLength);
}
std::wstring fontOrigin(const std::wstring& url){
    URL_COMPONENTS parts{};
    if(!split(url,parts))return {};
    bool secure=parts.nScheme==INTERNET_SCHEME_HTTPS;
    std::wstring host=lower(std::wstring(parts.lpszHostName,parts.dwHostNameLength));
    if(host.find(L':')!=host.npos&&!host.starts_with(L'['))host=L"["+host+L"]";
    std::wstring origin=(secure?L"https://":L"http://")+host;
    if(parts.nPort!=(secure?443:80))origin+=L":"+std::to_wstring(parts.nPort);
    return origin;
}
std::shared_ptr<const web::WebFont> fetchFont(Page& page,const Work& work,
        std::wstring url,web::FontContainer format){
    const auto origin=fontOrigin(page.url);
    if(origin.empty())return {};
    const auto key=origin+L"\n"+std::to_wstring(unsigned(format))+L"\n"+url;
    auto& state=service();
    unsigned long long cacheEpoch=0;
    {
        std::lock_guard lock(state.guard);
        auto& context=state.contexts[work.priv];
        if(context.generation!=work.generation)return {};
        cacheEpoch=context.cacheEpoch;
        if(!page.bypassCache)if(auto cached=context.fonts.find(key);cached&&cached->second>std::time(nullptr))return cached->first;
    }
    bool redirected=false,tainted=false;
    for(unsigned hop=0;hop<8;++hop){
        const auto destination=fontOrigin(url);
        if(destination.empty()||(origin.starts_with(L"https:")&&!destination.starts_with(L"https:")))return {};
        const bool cross=tainted||destination!=origin;
        const auto requestOrigin=tainted?std::wstring(L"null"):origin;
        Response response(page.cancel.get_token());
        response.noRedirect=true;
        response.omitCookies=cross;
        std::wstring headers=cross?L"Origin: "+requestOrigin+L"\r\n":L"";
        if(page.bypassCache)headers+=L"Cache-Control: no-cache\r\nPragma: no-cache\r\n";
        if(!response.open(url,work.priv,headers,false,&work.generation))return {};
        const auto& allowed=response.header(Header::AllowOrigin);
        if(cross&&allowed!=L"*"&&allowed!=requestOrigin)return {};
        if(response.status==301||response.status==302||response.status==303||
           response.status==307||response.status==308){
            web::markup::Urls base(web::markup::utf8(url));
            auto next=base.target(web::markup::utf8(response.header(Header::Location)));
            if(next.empty()||(destination.starts_with(L"https:")&&!next.starts_with(L"https:")))return {};
            tainted|=cross&&fontOrigin(next)!=destination;
            redirected=true;
            url=std::move(next);
            continue;
        }
        if(response.status!=200)return {};
        std::string bytes;
        char buffer[16384];
        for(;;){
            DWORD count=0;
            if(!response.read(buffer,sizeof(buffer),count)||bytes.size()+count>web::fontTransferLimit)return {};
            if(!count)break;
            bytes.append(buffer,count);
        }
        auto asset=web::unpackWebFont(bytes,format);
        if(asset&&!redirected&&response.header(Header::SetCookie).empty()){
            bool strict=false;
            const auto vary=lower(response.header(Header::Vary));
            const auto until=expiry(lower(response.header(Header::CacheControl)),response,strict);
            if(until&&*until>std::time(nullptr)&&(vary.empty()||vary==L"origin")){
                std::lock_guard lock(state.guard);
                auto& context=state.contexts[work.priv];
                if(context.generation==work.generation&&context.cacheEpoch==cacheEpoch)context.fonts.put(key,{asset,*until},asset->bytes);
            }
        }
        return asset;
    }
    return {};
}
}

void clearSiteCache(const std::wstring& url,bool priv,const std::shared_ptr<TabCache>& tab){
    const auto origin=fontOrigin(url);
    if(origin.empty())return;
    auto& state=service();
    std::lock_guard lock(state.guard);
    auto& context=state.contexts[priv];
    ++context.cacheEpoch;
    auto belongs=[&](const std::wstring& key){return fontOrigin(key)==origin;};
    context.cache.eraseIf(belongs);
    context.fonts.eraseIf([&](const std::wstring& key){
        if(key.starts_with(origin+L"\n"))return true;
        const auto end=key.rfind(L'\n');
        return end!=key.npos&&belongs(key.substr(end+1));
    });
    if(!priv)state.disk.eraseIf(belongs);
    if(tab)*tab={};
}

namespace {
void receiveFont(Page& page,const Work& work){
    std::shared_ptr<const web::WebFont> asset;
    try{
        for(const auto& [url,format]:work.fontSources){
            if(page.cancel.stop_requested())break;
            asset=fetchFont(page,work,url,format);
            if(asset)break;
        }
    }catch(...){asset.reset();}
    std::lock_guard lock(page.fontGuard);
    auto& resource=page.fonts[work.imageSlot];
    if(asset&&asset->bytes<=web::fontDocumentBudget-page.fontBytes){
        page.fontBytes+=asset->bytes;
        resource.asset=std::move(asset);
    }
    resource.elapsed=unsigned(std::min<ULONGLONG>(60000,GetTickCount64()-work.fontStart));
    resource.ready=true;
}
std::string fetchStaticFrame(Page& page,const Work& work){
    if(!page.allowFrameFetch||!sameOrigin(page.url,work.url))return {};
    Response response(page.stylesCancel.get_token());
    response.noRedirect=true;
    response.omitCookies=true;
    if(!response.open(work.url,work.priv,L"Accept: text/html\r\n",false,&work.generation)||
       response.status!=200||!sameOrigin(page.url,response.finalUrl)||
       !response.header(Header::Csp).empty()||!response.header(Header::FrameOptions).empty()||
       !response.header(Header::Disposition).empty())return {};
    auto media=lower(response.header(Header::Type));
    std::erase_if(media,[](wchar_t c){return c==L' '||c==L'\t';});
    if(media!=L"text/html"&&media!=L"text/html;charset=utf-8")return {};
    std::string html;
    char buffer[8192];
    DWORD n=0;
    for(;;){
        if(!response.read(buffer,sizeof(buffer),n)||html.size()+n>(128u<<10))return {};
        if(!n)break;
        html.append(buffer,n);
    }
    if(!MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,html.data(),int(html.size()),nullptr,0))return {};
    return html;
}
void receiveStyles(Page& page,const Work& work){
    std::string bytes;
    std::wstring finalUrl=work.url;
    std::stop_callback stop(page.cancel.get_token(),[&]{page.stylesCancel.request_stop();});
    if(!page.stylesCancel.stop_requested()){
        try{
            if(work.frame)bytes=fetchStaticFrame(page,work);
            else for(unsigned hop=0;hop<8&&!page.stylesCancel.stop_requested();++hop){
                Page resource;
                resource.bypassCache=page.bypassCache;
                resource.cancel=page.stylesCancel;
                resource.cache=page.cache;
                receive(resource,finalUrl,work.priv,work.generation,true);
                if(resource.failed||resource.truncated)break;
                if(resource.url!=finalUrl){
                    finalUrl=std::move(resource.url);
                    continue;
                }
                if(resource.mime.substr(0,resource.mime.find_first_of(L"; \t"))==L"text/css")
                    bytes=std::move(resource.bytes);
                break;
            }
        }catch(...){ /* A missing stylesheet must not discard the HTML. */ }
    }
    auto& batch=*work.batch;
    std::lock_guard lock(batch.guard);
    if(batch.published)return;
    // Keep a deterministic prefix even when responses arrive out of order.
    size_t remaining=batch.remainingBytes;
    for(unsigned i=0;i<batch.cutoff;++i){
        auto& sheet=batch.sheets[i];
        const bool incoming=(work.sheetSlots&(1u<<i))!=0;
        if((incoming?bytes.size():sheet.bytes.size())>remaining){
            batch.cutoff=i;
            for(unsigned j=i;j<web::sheetLimit;++j)batch.sheets[j]={};
            break;
        }
        if(incoming)sheet={bytes,finalUrl};
        remaining-=sheet.bytes.size();
    }
    if(--batch.pending==0)batch.publish(page);
}
void receiveIcon(Page& page,const Work& work){
    Response r(page.cancel.get_token());
    r.noRedirect=true;
    std::string data;
    const auto headers=page.bypassCache?L"Cache-Control: no-cache\r\nPragma: no-cache\r\n":L"";
    if(r.open(work.url,work.priv,headers,false,&work.generation)&&r.status==200){
        char buffer[8192];DWORD n=0;
        for(;;){
            if(!r.read(buffer,sizeof(buffer),n)||data.size()+n>web::iconLimit){data.clear();break;}
            if(!n)break;
            data.append(buffer,n);
        }
    }
    if(auto worker=page.worker.lock())worker->submitIcon(data);
}
void receiveImage(Page& page,const Work& work){
    std::shared_ptr<web::ImageData> decoded;
    Page resource;
    resource.bypassCache=page.bypassCache;
    resource.cache=page.cache;
    std::stop_callback stop(page.cancel.get_token(),[&]{resource.cancel.request_stop();});
    if(work.url.starts_with(web::markup::inlineSvgPrefix)){
        resource.mime=L"image/svg+xml";
        resource.bytes=web::markup::svgPayload(work.url);
    }else receive(resource,work.url,work.priv,work.generation);
    auto media=lower(resource.mime.substr(0,resource.mime.find_first_of(L"; \t")));
    if(!resource.failed&&(resource.httpStatus==0||resource.httpStatus==200)&&!resource.truncated&&
       !resource.bytes.empty()&&resource.bytes.size()<=web::imageLimit&&
       imageMedia(media)){
        auto result=std::make_shared<web::ImageData>();
        bool ok=media==L"image/svg+xml"?
            web::decodeSvgImage(resource.bytes.data(),unsigned(resource.bytes.size()),*result):
            web::decodeImage(resource.bytes.data(),unsigned(resource.bytes.size()),*result);
        if(ok)decoded=std::move(result);
    }
    std::lock_guard lock(page.imageGuard);
    if(work.imageSlot<page.images.size()){
        auto& image=page.images[work.imageSlot];
        auto cost=decoded?decoded->pixels.size()*sizeof(std::uint32_t):0;
        constexpr auto decodedLimit=budget::images*budget::MiB;
        if(cost<=decodedLimit-std::min(page.imageBytes,decodedLimit)){
            image.decoded=std::move(decoded);
            page.imageBytes+=cost;
            image.decodedBytes=cost;
        }else image.decodedBytes=0;
        image.ready=true;
    }
}
void failImage(Page& page,unsigned slot){
    std::lock_guard lock(page.imageGuard);
    if(slot<page.images.size())page.images[slot].ready=true;
}
void run(std::stop_token stop){
    auto& s=service();
    for(;;){
        std::unique_lock lock(s.guard);
        if(!s.signal.wait(lock,stop,[&]{return !s.queue.empty();})||stop.stop_requested())return;
        auto work=std::move(s.queue.front());s.queue.pop_front();
        lock.unlock();
        if(auto page=work.page.lock();page&&!page->cancel.stop_requested()){
            if(work.kind==Work::Kind::Stylesheet){
                receiveStyles(*page,work);
                continue;
            }
            if(work.kind==Work::Kind::Font){receiveFont(*page,work);continue;}
            if(work.kind==Work::Kind::Icon){
                try{receiveIcon(*page,work);}catch(...){if(auto worker=page->worker.lock())worker->submitIcon({});}
                continue;
            }
            if(work.kind==Work::Kind::Image){
                try{receiveImage(*page,work);}catch(...){failImage(*page,work.imageSlot);}
                continue;
            }
            try{
                receive(*page,work.url,work.priv,work.generation,false,work.method,work.body,work.encoding);
                if(auto worker=page->worker.lock();worker&&!page->bytes.empty()&&
                   !worker->submit(page->bytes,page->url,page->mime,true)){
                    page->failed=true;page->title=L"Unable to deliver document";page->bytes.clear();
                }
            }catch(...){page->failed=true;page->title=L"Network request failed";page->bytes.clear();}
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
    const auto live=_wgetenv(L"NANOBYTE_COMPARE_SOURCE");
    if(name!=L"127.0.0.1"&&name!=L"localhost"&&
       (!live||wcscmp(live,L"1")||!url.starts_with(L"https://")))return {};
#endif
    return true;
}
std::shared_ptr<Page> fetch(std::wstring url,bool priv,std::weak_ptr<web::Worker> worker,std::shared_ptr<TabCache> cache,
                            std::wstring method,std::string body,bool bypassCache,web::FormEncoding encoding){
    if(!external(url))return {};
    if((method!=L"GET"&&method!=L"POST")||body.size()>web::formLimit)return {};
    if(url.find(L"://")==url.npos)url=L"https://"+url;
    if(auto pos=url.find(L'#');pos!=url.npos)url.resize(pos);
    // Match the request target and effective URL for bare origins.
    auto path=url.find_first_of(L"/?",url.find(L"://")+3);
    if(path==url.npos)url+=L'/';
    else if(url[path]==L'?')url.insert(path,1,L'/');
    auto& s=service();
    auto page=std::make_shared<Page>();
    page->bypassCache=bypassCache;
    page->worker=std::move(worker);
    page->cache=std::move(cache);
    std::lock_guard lock(s.guard);
    try{
        if(s.threads.empty())for(int i=0;i<3;i++)s.threads.emplace_back(run);
    }catch(...){page->failed=true;page->title=L"Network service unavailable";page->done=true;return page;}
    std::erase_if(s.queue,[](auto& w){return w.page.expired();});
    page->generation=s.contexts[priv].generation;
    Work work{page,std::move(url),priv,page->generation};
    work.method=std::move(method);
    work.body=std::move(body);
    work.encoding=encoding;
    enqueue(s,std::move(work));
    return page;
}
void updateFonts(const std::shared_ptr<Page>& page,bool priv){
    if(!page->document||!page->document->meta.complete)return;
    auto& doc=*page->document;
    bool changed=false;
    {
        std::lock_guard lock(page->fontGuard);
        for(auto& resource:page->fonts)if(resource.ready&&!resource.consumed){
            resource.consumed=true;
            doc.webFonts[resource.key]=resource.asset;
            doc.fontLoadTimes[resource.key]=resource.elapsed;
            changed|=bool(resource.asset);
            doc.fontsDirty=true;
        }
    }
    if(changed){++doc.fontRevision;doc.invalidateLayout();}
    if(!doc.fontsDirty)return;
    doc.fontsDirty=false;
    std::vector<Work> requests;
    for(auto index:web::requiredWebFonts(doc)){
        const auto& face=doc.fontFaces[index];
        auto key=web::webFontKey(doc,face);
        std::lock_guard lock(page->fontGuard);
        if(page->fonts.size()>=web::fontFaceLimit||std::any_of(page->fonts.begin(),page->fonts.end(),
            [&](const FontResource& resource){return resource.key==key;}))continue;
        Work work{page,L"",priv,page->generation,Work::Kind::Font};
        work.imageSlot=unsigned(page->fonts.size());
        work.fontStart=GetTickCount64();
        for(unsigned i=0;i<face.sourceCount;++i)
            work.fontSources.emplace_back(doc.read(face.sources[i].url),face.sources[i].format);
        page->fonts.push_back({std::move(key),{},0,false,false});
        requests.push_back(std::move(work));
    }
    if(requests.empty())return;
    auto& state=service();
    std::lock_guard lock(state.guard);
    for(auto& work:requests)enqueue(state,std::move(work));
}
void requestStyles(const std::shared_ptr<Page>& page,bool priv){
    auto& doc=*page->document;
    if(page->styles&&page->styles->round>=doc.meta.styleRound)return;
    auto batch=std::make_shared<StylesheetBatch>();
    batch->round=doc.meta.styleRound;
    batch->remainingBytes=doc.meta.styleBytesLeft;
    std::vector<Work> requests;
    for(unsigned i=0;i<std::min(doc.meta.pendingStyles,web::sheetLimit);++i){
        auto ref=doc.read(doc.meta.sheets[i]);
        if(ref.empty()||ref.size()>4096)continue;
        std::wstring url(ref.substr(0,ref.find(L'#')));
        if(!external(url))continue;
        bool frame=(doc.meta.frameSlots&(1u<<i))!=0;
        if(frame&&(!page->allowFrameFetch||!sameOrigin(page->url,url)||page->url==url))continue;
        auto existing=std::find_if(requests.begin(),requests.end(),[&](const Work& work){
            return work.frame==frame&&work.url==url;
        });
        if(existing!=requests.end())existing->sheetSlots|=1u<<i;
        else{
            requests.emplace_back(page,std::move(url),priv,page->generation,Work::Kind::Stylesheet,1u<<i);
            requests.back().frame=frame;
        }
    }
    for(auto& request:requests)request.batch=batch;
    batch->pending=requests.size();
    page->styles=batch;
    if(requests.empty()){
        batch->publish(*page);
        return;
    }
    auto& s=service();
    std::lock_guard lock(s.guard);
    for(auto& work:requests)enqueue(s,std::move(work));
}
void finishStyles(Page& page){
    if(!page.styles)return;
    page.stylesCancel.request_stop();
    std::lock_guard lock(page.styles->guard);
    page.styles->publish(page);
}
bool requestIcon(const std::shared_ptr<Page>& page,std::wstring url,bool priv){
    if(!sameOrigin(page->url,url))return false;
    auto& s=service();
    std::lock_guard lock(s.guard);
    if(s.disconnected)return false;
    enqueue(s,{page,std::move(url),priv,page->generation,Work::Kind::Icon});
    return true;
}
void requestImages(const std::shared_ptr<Page>& page,bool priv,const std::vector<unsigned>& items,bool includeLazy){
    if(!page||!page->document)return;
    std::vector<Work> requests;
    {
        std::lock_guard lock(page->imageGuard);
        for(auto index:items){
            if(index>=page->document->items.size())continue;
            const auto& item=page->document->items[index];
            if(item.kind!=web::Kind::Open&&item.kind!=web::Kind::Image)continue;
            bool full=false;
            for(auto reference:{item.lazyImage&&!includeLazy?web::Span{}:item.image,item.backgroundImage,item.markerImage()}){
                if(!reference.length)continue;
                auto raw=page->document->read(reference);
                const bool embedded=raw.starts_with(web::markup::inlineSvgPrefix);
                if(raw.empty()||raw.size()>(embedded?web::markup::inlineSvgLimit:4096))continue;
                std::wstring url(raw.substr(0,raw.find(L'#')));
                if(std::any_of(page->images.begin(),page->images.end(),[&](const auto& image){return image.url==url;}))continue;
                if(!embedded&&!external(url))continue;
                unsigned slot=unsigned(page->images.size());
                if(page->images.size()>=32){
                    auto stale=std::find_if(page->images.begin(),page->images.end(),[&](const auto& image){
                        if(!image.ready)return false;
                        return !std::any_of(page->document->items.begin(),page->document->items.end(),[&](const auto& current){
                            for(auto used:{current.image,current.backgroundImage,current.markerImage()})if(used.length){
                                auto ref=page->document->read(used);
                                ref=ref.substr(0,ref.find(L'#'));
                                if(ref==image.url)return true;
                            }
                            return false;
                        });
                    });
                    if(stale==page->images.end()){full=true;break;}
                    slot=unsigned(stale-page->images.begin());
                    page->imageBytes-=std::min(page->imageBytes,stale->decodedBytes);
                    stale->url=url;
                    stale->decoded.reset();
                    stale->ready=false;
                    stale->consumed=false;
                    stale->decodedBytes=0;
                }else page->images.push_back({url,{},false,false,0});
                requests.emplace_back(page,url,priv,page->generation,Work::Kind::Image,0,L"GET",std::string{},slot);
            }
            if(full)break;
        }
    }
    if(requests.empty())return;
    auto& s=service();
    std::lock_guard lock(s.guard);
    for(auto& work:requests)enqueue(s,std::move(work));
}
void shutdown(){
    configure(true,L"");
    {auto& s=service();std::lock_guard lock(s.guard);for(auto& c:s.contexts)invalidate(c);}
    for(auto& thread:service().threads)thread.request_stop();
    service().threads.clear();
}
}
