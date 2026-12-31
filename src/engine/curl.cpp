#include <curl/curl.h>
#include "transport.h"
#include <algorithm>
#include <condition_variable>
#include <cstring>
#include <list>
#include <mutex>
#include <thread>
#include <vector>

namespace net {
namespace {
std::string utf8(const std::wstring& text){
    auto n=WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,text.data(),int(text.size()),nullptr,0,nullptr,nullptr);
    std::string result(n,0);
    if(n)WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,text.data(),int(text.size()),result.data(),n,nullptr,nullptr);
    return result;
}
std::wstring wide(const char* text){
    auto n=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,text,-1,nullptr,0);
    if(!n)return {};
    std::wstring result(n,0);
    MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,text,-1,result.data(),n);
    result.pop_back();
    return result;
}
std::wstring failure(CURLcode code){
    switch(code){
    case CURLE_PEER_FAILED_VERIFICATION:case CURLE_SSL_CONNECT_ERROR:case CURLE_SSL_CERTPROBLEM:
    case CURLE_SSL_CACERT_BADFILE:case CURLE_SSL_ISSUER_ERROR:
        return L"TLS or certificate verification failed";
    case CURLE_COULDNT_RESOLVE_HOST:return L"DNS lookup failed";
    case CURLE_COULDNT_RESOLVE_PROXY:return L"Proxy lookup failed";
    case CURLE_COULDNT_CONNECT:return L"Connection failed";
    case CURLE_OPERATION_TIMEDOUT:return L"Network timeout";
    case CURLE_QUIC_CONNECT_ERROR:return L"QUIC connection failed";
    case CURLE_HTTP3:return L"HTTP/3 stream error";
    case CURLE_PARTIAL_FILE:return L"Incomplete response";
    default:return L"Network error "+std::to_wstring(code);
    }
}
std::wstring redirect(const std::wstring& from,const std::wstring& to){
    std::unique_ptr<CURLU,decltype(&curl_url_cleanup)> url(curl_url(),curl_url_cleanup);
    auto dest=utf8(to);
    if(!url||dest.empty()||dest.find_first_of("\\\r\n\t")!=dest.npos||
       curl_url_set(url.get(),CURLUPART_URL,utf8(from).c_str(),CURLU_DISALLOW_USER)||
       curl_url_set(url.get(),CURLUPART_URL,dest.c_str(),CURLU_DISALLOW_USER))return {};
    char* absolute=nullptr;
    if(curl_url_get(url.get(),CURLUPART_URL,&absolute,0))return {};
    std::unique_ptr<char,decltype(&curl_free)> result(absolute,curl_free);
    return wide(absolute);
}

// All handles attached to a multi handle (including shared cookies) are used
// exclusively by its IO thread. A slow reader can pause just its own transfer.
struct Job {
    CURL* easy=curl_easy_init();
    curl_slist* headers=nullptr;
    curl_slist* addresses=nullptr;
    std::string upload;
    std::wstring host;
    unsigned resolvedOn=0;
    unsigned long long epoch=0;
    Metadata meta;
    std::array<char,65536> buffer;
    size_t head=0,used=0;
    bool omitCookies=false;
    bool attached=false,canceled=false,paused=false,headersReady=false,done=false;
    CURLcode result=CURLE_OK;
    std::condition_variable_any changed;
    ~Job(){cleanup();}
    void cleanup(){
        if(easy)curl_easy_cleanup(easy);
        curl_slist_free_all(headers);
        curl_slist_free_all(addresses);addresses=nullptr;
        easy=nullptr;headers=nullptr;
    }
    static size_t write(char* data,size_t size,size_t count,void* context){
        auto& j=*static_cast<Job*>(context);
        auto n=size*count;
        if(n>j.buffer.size()-j.used){
            j.paused=true;return CURL_WRITEFUNC_PAUSE;
        }
        auto end=(j.head+j.used)%j.buffer.size();
        auto first=std::min(n,j.buffer.size()-end);
        memcpy(j.buffer.data()+end,data,first);
        memcpy(j.buffer.data(),data+first,n-first);
        j.used+=n;
        j.changed.notify_one();
        return n;
    }
    static size_t header(char* data,size_t size,size_t count,void* context){
        auto& j=*static_cast<Job*>(context);
        auto n=size*count;
        if(!j.headersReady&&((n==2&&data[0]=='\r'&&data[1]=='\n')||(n==1&&data[0]=='\n'))){
            long status=0;
            if(curl_easy_getinfo(j.easy,CURLINFO_RESPONSE_CODE,&status)||status<200)return n;
            try{
                if(!j.capture(status))return CURL_WRITEFUNC_ERROR;
            }catch(...){return CURL_WRITEFUNC_ERROR;}
            j.headersReady=true;
            j.changed.notify_one();
        }
        return n;
    }
    bool capture(long status){
        meta.status=DWORD(status);
        long version=0;
        curl_easy_getinfo(easy,CURLINFO_HTTP_VERSION,&version);
        meta.http2=version==CURL_HTTP_VERSION_2_0;
        meta.http3=version==CURL_HTTP_VERSION_3;
        char* url=nullptr;
        if(curl_easy_getinfo(easy,CURLINFO_EFFECTIVE_URL,&url)||!url)return false;
        meta.finalUrl=wide(url);
        if(!valid(meta.finalUrl))return false;
        constexpr const char* names[]={"Content-Type","Cache-Control","Age","Set-Cookie","Vary","ETag",
                                        "Content-Length","Content-Encoding","Content-Range","Location","Last-Modified","Expires","Date",
                                        "Access-Control-Allow-Origin","Content-Security-Policy","X-Frame-Options","Content-Disposition"};
        static_assert(std::size(names)==size_t(Header::Count));
        for(size_t i=0;i<std::size(names);++i){
            curl_header* field=nullptr;
            auto& out=meta.fields[i];
            for(size_t k=0;curl_easy_header(easy,names[i],k,CURLH_HEADER,-1,&field)==CURLHE_OK;++k){
                if(i==size_t(Header::SetCookie)){out=L"present";break;}
                if(k)out+=L',';
                // Preserve header octets exactly for strong validators and If-Range.
                for(auto p=(const unsigned char*)field->value;*p;++p){
                    if(out.size()>=32768)return false;
                    out+=wchar_t(*p);
                }
                if(k+1==field->amount)break;
            }
        }
        return true;
    }
    bool prepare(const std::wstring& url,const std::wstring& proxy,const std::wstring& extra,bool download,bool secure,
                 const std::wstring& method,std::string_view body){
        auto address=utf8(url),route=utf8(proxy);
        if(!easy||address.empty()||(!proxy.empty()&&route.empty()))return false;
        for(size_t pos=0;pos<extra.size();){
            auto end=extra.find(L"\r\n",pos);
            auto line=extra.substr(pos,end-pos);
            if(line.empty()||line.find_first_of(L"\r\n")!=line.npos)return false;
            std::string raw(line.begin(),line.end());
            auto list=curl_slist_append(headers,raw.c_str());
            if(!list)return false;
            headers=list;
            if(end==extra.npos)break;
            pos=end+2;
        }
        // Let libcurl race QUIC against TCP. Never bypass a configured proxy.
        const auto protocol=secure&&route.empty()?CURL_HTTP_VERSION_3:CURL_HTTP_VERSION_2TLS;
#ifdef BROWSER_SMOKE_TEST
        if(secure&&host==L"127.0.0.1"){
            if(auto ca=_wgetenv(L"NANOBYTE_TEST_CA"))
                if(curl_easy_setopt(easy,CURLOPT_CAINFO,utf8(ca).c_str()))return false;
        }
#endif
        bool ready=!curl_easy_setopt(easy,CURLOPT_URL,address.c_str())&&
            !curl_easy_setopt(easy,CURLOPT_HTTP_VERSION,long(protocol))&&
            !curl_easy_setopt(easy,CURLOPT_SSL_OPTIONS,long(CURLSSLOPT_NATIVE_CA))&&
            !curl_easy_setopt(easy,CURLOPT_PROXY_SSL_OPTIONS,long(CURLSSLOPT_NATIVE_CA))&&
            !curl_easy_setopt(easy,CURLOPT_SSLVERSION,long(CURL_SSLVERSION_TLSv1_2|CURL_SSLVERSION_MAX_DEFAULT))&&
            !curl_easy_setopt(easy,CURLOPT_PROTOCOLS_STR,"http,https")&&
            !curl_easy_setopt(easy,CURLOPT_DISALLOW_USERNAME_IN_URL,1L)&&
            !curl_easy_setopt(easy,CURLOPT_USERAGENT,"NanoByte/0.01")&&
            !curl_easy_setopt(easy,CURLOPT_PROXY,route.c_str())&&
            !curl_easy_setopt(easy,CURLOPT_NOPROXY,"")&&
            !curl_easy_setopt(easy,CURLOPT_SUPPRESS_CONNECT_HEADERS,1L)&&
            !curl_easy_setopt(easy,CURLOPT_CONNECTTIMEOUT_MS,10000L)&&
            !curl_easy_setopt(easy,CURLOPT_LOW_SPEED_LIMIT,1L)&&
            !curl_easy_setopt(easy,CURLOPT_LOW_SPEED_TIME,10L)&&
            !curl_easy_setopt(easy,CURLOPT_HTTPHEADER,headers)&&
            (download||!curl_easy_setopt(easy,CURLOPT_ACCEPT_ENCODING,curlPreviewEncoding))&&
            !curl_easy_setopt(easy,CURLOPT_HEADERFUNCTION,header)&&
            !curl_easy_setopt(easy,CURLOPT_HEADERDATA,this)&&
            !curl_easy_setopt(easy,CURLOPT_WRITEFUNCTION,write)&&
            !curl_easy_setopt(easy,CURLOPT_WRITEDATA,this)&&
            !curl_easy_setopt(easy,CURLOPT_PRIVATE,this);
        if(!ready)return false;
        if(method==L"POST"){
            upload.assign(body);
            return !curl_easy_setopt(easy,CURLOPT_POST,1L)&&
                !curl_easy_setopt(easy,CURLOPT_POSTFIELDS,upload.data())&&
                !curl_easy_setopt(easy,CURLOPT_POSTFIELDSIZE_LARGE,curl_off_t(upload.size()));
        }
        return method==L"GET";
    }
};
struct CurlSession;
struct CurlStream final : Stream {
    CurlSession& owner;
    std::shared_ptr<Job> job;
    explicit CurlStream(CurlSession& s):owner(s),job(std::make_shared<Job>()){}
    ~CurlStream();
    bool read(Response&,char*,DWORD,DWORD&) override;
};
struct CurlSession final : Session {
    std::wstring proxy;
    Handle resolver;
    Resolver dns;
    unsigned network=networkId();
    std::unique_ptr<CURLM,decltype(&curl_multi_cleanup)> multi{curl_multi_init(),curl_multi_cleanup};
    using Share=std::unique_ptr<CURLSH,decltype(&curl_share_cleanup)>;
    std::list<std::pair<std::wstring,Share>> jars;
    std::mutex guard;
    std::vector<std::shared_ptr<Job>> jobs;
    std::jthread worker;
    explicit CurlSession(const std::wstring& address):proxy(address){
        if(proxy.empty()){
            resolver.h=WinHttpOpen(L"NanoByte/0.01",WINHTTP_ACCESS_TYPE_NO_PROXY,nullptr,nullptr,0);
            if(resolver.h)WinHttpSetTimeouts(resolver.h,5000,6000,8000,10000);
        }
        // Limit sockets and multiplexed streams separately per privacy context.
        if(multi&&(curl_multi_setopt(multi.get(),CURLMOPT_MAX_TOTAL_CONNECTIONS,12L)||
                   curl_multi_setopt(multi.get(),CURLMOPT_MAX_HOST_CONNECTIONS,6L)||
                   curl_multi_setopt(multi.get(),CURLMOPT_MAX_CONCURRENT_STREAMS,16L)))multi.reset();
        if(multi)worker=std::jthread([this](std::stop_token token){run(token);});
    }
    ~CurlSession(){
        if(worker.joinable()){
            worker.request_stop();
            wake();
            worker.join();
        }
    }
    void wake(){curl_multi_wakeup(multi.get());}
    void interrupt() override {
        Session::interrupt();
        wake();
    }
    // This small build has no public suffix database. Partition cookies by
    // exact hostname so a Domain cookie cannot reach a sibling site.
    CURLSH* cookies(const std::wstring& host){
        auto it=std::find_if(jars.begin(),jars.end(),[&](auto& jar){return jar.first==host;});
        if(it!=jars.end()){
            jars.splice(jars.begin(),jars,it);
            return jars.front().second.get();
        }
        if(jars.size()>=64){
            auto idle=std::find_if(jars.rbegin(),jars.rend(),[&](auto& jar){
                return std::none_of(jobs.begin(),jobs.end(),[&](auto& j){return j->attached&&j->host==jar.first;});
            });
            if(idle==jars.rend())return nullptr;
            jars.erase(std::prev(idle.base()));
        }
        Share jar(curl_share_init(),curl_share_cleanup);
        if(!jar||curl_share_setopt(jar.get(),CURLSHOPT_SHARE,CURL_LOCK_DATA_COOKIE))return nullptr;
        jars.emplace_front(host,std::move(jar));
        return jars.front().second.get();
    }
    bool attach(Job& j){
        if(!j.omitCookies){
            auto share=cookies(j.host);
            if(!share||curl_easy_setopt(j.easy,CURLOPT_SHARE,share)||
               curl_easy_setopt(j.easy,CURLOPT_COOKIEFILE,""))return false;
        }
        if(curl_multi_add_handle(multi.get(),j.easy)!=CURLM_OK)return false;
        j.attached=true;return true;
    }
    void finish(Job& j,CURLcode code){
        // When both attempts fail curl reports the first (often UDP) error.
        // Preserve a specific X509 failure from the TCP attempt as well.
        if(j.attached&&!j.headersReady&&code!=CURLE_OK&&code!=CURLE_ABORTED_BY_CALLBACK){
            long verify=0;
            // OpenSSL uses 0 for success and 1 for an unspecified result.
            if(!curl_easy_getinfo(j.easy,CURLINFO_SSL_VERIFYRESULT,&verify)&&verify>1)
                code=CURLE_PEER_FAILED_VERIFICATION;
        }
        if(j.attached)curl_multi_remove_handle(multi.get(),j.easy);
        j.attached=false;
        j.cleanup();
        j.result=code;
        j.done=true;
        j.changed.notify_one();
    }
    void run(std::stop_token token){
        std::unique_lock lock(guard);
        while(!token.stop_requested()){
            if(auto current=networkId();current!=network){
                curl_multi_setopt(multi.get(),CURLMOPT_NETWORK_CHANGED,CURLMNWC_CLEAR_ALL);
                network=current;
            }
            for(auto& ptr:jobs){
                auto& j=*ptr;
                if(j.canceled||j.epoch!=epoch){finish(j,CURLE_ABORTED_BY_CALLBACK);continue;}
                if(!j.attached){
                    if(j.addresses&&j.resolvedOn!=networkId()){finish(j,CURLE_COULDNT_RESOLVE_HOST);continue;}
                    try{if(!attach(j))finish(j,CURLE_FAILED_INIT);}
                    catch(...){finish(j,CURLE_OUT_OF_MEMORY);}
                }else if(j.paused&&j.buffer.size()-j.used>=CURL_MAX_WRITE_SIZE){
                    j.paused=false;
                    auto rc=curl_easy_pause(j.easy,CURLPAUSE_CONT);
                    if(rc)finish(j,rc);
                }
            }
            int running=0;
            auto rc=curl_multi_perform(multi.get(),&running);
            int pending=0;
            while(auto message=curl_multi_info_read(multi.get(),&pending)){
                if(message->msg!=CURLMSG_DONE)continue;
                Job* job=nullptr;
                curl_easy_getinfo(message->easy_handle,CURLINFO_PRIVATE,&job);
                finish(*job,message->data.result);
            }
            if(rc!=CURLM_OK)for(auto& j:jobs)if(!j->done)finish(*j,CURLE_RECV_ERROR);
            std::erase_if(jobs,[](auto& j){return j->done;});
            lock.unlock();
            auto polled=curl_multi_poll(multi.get(),nullptr,0,30000,nullptr);
            lock.lock();
            if(polled!=CURLM_OK){
                for(auto& j:jobs)finish(*j,CURLE_RECV_ERROR);
                jobs.clear();
            }
        }
        for(auto& j:jobs)finish(*j,CURLE_ABORTED_BY_CALLBACK);
    }
    std::unique_ptr<Stream> open(Response&,const std::wstring&,const std::wstring&,bool,
                                 const std::wstring&,std::string_view) override;
};

CurlStream::~CurlStream(){
    std::lock_guard lock(owner.guard);
    if(!job->done){job->canceled=true;owner.wake();}
}
bool CurlStream::read(Response& r,char* data,DWORD capacity,DWORD& bytes){
    auto& j=*job;
    std::unique_lock lock(owner.guard);
    if(!j.changed.wait(lock,r.stop,[&]{return j.used||j.done;}))return false;
    if(!j.used&&j.result!=CURLE_OK){r.error=failure(j.result);return false;}
    bytes=DWORD(std::min<size_t>(j.used,capacity));
    auto first=std::min<size_t>(bytes,j.buffer.size()-j.head);
    memcpy(data,j.buffer.data()+j.head,first);
    memcpy(data+first,j.buffer.data(),bytes-first);
    j.head=(j.head+bytes)%j.buffer.size();
    j.used-=bytes;
    if(j.paused)owner.wake();
    return true;
}
std::unique_ptr<Stream> CurlSession::open(Response& r,const std::wstring& input,const std::wstring& headers,bool download,
                                          const std::wstring& method,std::string_view body){
    std::wstring url=input,extra=headers;
    std::wstring requestMethod=method;
    std::string requestBody(body);
    bool secure=false;
    for(int hop=0;hop<=8;++hop){
        URL_COMPONENTS u{};
        if(!split(url,u)||(secure&&u.nScheme!=INTERNET_SCHEME_HTTPS))break;
        secure=u.nScheme==INTERNET_SCHEME_HTTPS;
        std::wstring route=proxy==L"direct"?L"":proxy;
        if(proxy.empty()&&!systemProxy(resolver.h,url,u,route)){
            r.error=L"Windows proxy lookup failed";return {};
        }
        if(r.interrupted())return {};
        auto stream=std::make_unique<CurlStream>(*this);
        auto& j=*stream->job;
        j.epoch=r.epoch;
        j.omitCookies=r.omitCookies;
        j.host.assign(u.lpszHostName,u.dwHostNameLength);
        for(auto& c:j.host)c=towlower(c);
        std::string addresses;
        j.resolvedOn=networkId();
        r.stage(route.empty()?Stage::Dns:Stage::Connect);
        if(route.empty()&&!dns.resolve(j.host,u.nPort,addresses)){
            r.error=L"DNS lookup failed";return {};
        }
        if(!addresses.empty())j.addresses=curl_slist_append(nullptr,addresses.c_str());
        if((!addresses.empty()&&!j.addresses)||!j.prepare(url,route,extra,download,secure,requestMethod,requestBody)||
           curl_easy_setopt(j.easy,CURLOPT_RESOLVE,j.addresses)||
           curl_easy_setopt(j.easy,CURLOPT_DNS_CACHE_TIMEOUT,800L)||
           curl_easy_setopt(j.easy,CURLOPT_IPRESOLVE,long(CURL_IPRESOLVE_WHATEVER))||
           curl_easy_setopt(j.easy,CURLOPT_HAPPY_EYEBALLS_TIMEOUT_MS,200L)){r.error=L"Cannot prepare HTTP request";return {};}
        {
            std::unique_lock lock(guard);
            r.stage(Stage::Waiting);
            jobs.push_back(stream->job);
            wake();
            if(!j.changed.wait(lock,r.stop,[&]{return j.headersReady||j.done;}))return {};
            if(!j.headersReady){
                r.error=j.result==CURLE_OK?L"Invalid HTTP response":failure(j.result);
                return {};
            }
            static_cast<Metadata&>(r)=std::move(j.meta);
        }
        auto& location=r.header(Header::Location);
        if(r.noRedirect||location.empty()||(r.status!=301&&r.status!=302&&r.status!=303&&r.status!=307&&r.status!=308))
            return stream;
        if(requestMethod==L"POST"&&(r.status==301||r.status==302||r.status==303)){
            requestMethod=L"GET";
            requestBody.clear();
            extra.clear();
        }
        url=redirect(r.finalUrl,location);
        // Never forward validators or range headers to another origin.
        URL_COMPONENTS next{};
        if(!split(url,next))break;
        if(u.nScheme!=next.nScheme||u.nPort!=next.nPort||j.host.size()!=next.dwHostNameLength||
            _wcsnicmp(j.host.c_str(),next.lpszHostName,next.dwHostNameLength))
            extra=download?L"Accept-Encoding: identity\r\n":L"";
    }
    r.error=L"Unsafe or excessive redirects";return {};
}
}
std::shared_ptr<Session> curlSession(const std::wstring& proxy){
    struct Runtime {
        CURLcode result=curl_global_init(CURL_GLOBAL_DEFAULT);
        ~Runtime(){if(result==CURLE_OK)curl_global_cleanup();}
    };
    static Runtime runtime;
    if(runtime.result!=CURLE_OK)return {};
    auto session=std::make_shared<CurlSession>(proxy);
    return session->multi?session:nullptr;
}
}
