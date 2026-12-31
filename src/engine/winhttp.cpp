#include "transport.h"
#include <algorithm>
#ifndef WINHTTP_PROTOCOL_FLAG_HTTP3
#define WINHTTP_PROTOCOL_FLAG_HTTP3 0x2
#endif
namespace net {
namespace {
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
struct WinStream final : Stream {
    Handle connection,request;
    DWORD chunk=4096;
    bool incremental=false;
    bool read(Response& r,char* buffer,DWORD capacity,DWORD& bytes) override {
        // A synchronous read may wait for a full buffer. Publish HTML as
        // soon as bytes are available, keeping direct reads for downloads.
        if(incremental){
            DWORD available=0;
            if(!WinHttpQueryDataAvailable(request.h,&available)){
                r.error=reason(GetLastError());return false;
            }
            if(!available){bytes=0;return true;}
            capacity=std::min(capacity,available);
        }
        auto start=GetTickCount64();
        if(!WinHttpReadData(request.h,buffer,std::min(chunk,capacity),&bytes)){
            r.error=reason(GetLastError());return false;
        }
        auto elapsed=GetTickCount64()-start;
        if(elapsed>=125)chunk=std::max(4096ul,chunk/2);
        else if(elapsed<50&&bytes==chunk)chunk=std::min(65536ul,chunk*2);
        return true;
    }
    std::wstring query(DWORD code,const wchar_t* name=nullptr) const;
};
std::wstring WinStream::query(DWORD code,const wchar_t* name) const {
    DWORD index=0;
    std::wstring result;
    for(;;){
        DWORD n=0,probe=index;
        WinHttpQueryHeaders(request.h,code,name,nullptr,&n,&probe);
        if(!n)return result;
        if(n>65536||result.size()+n/2>32768)
            return code==WINHTTP_QUERY_VARY||code==WINHTTP_QUERY_SET_COOKIE?L"*":L"";
        std::wstring out(n/2,0);
        auto before=index;
        if(!WinHttpQueryHeaders(request.h,code,name,out.data(),&n,&index))return {};
        if(!result.empty())result+=L",";
        result.append(out.data(),n/2);
        if((code!=WINHTTP_QUERY_CACHE_CONTROL&&code!=WINHTTP_QUERY_VARY&&code!=WINHTTP_QUERY_CUSTOM)||index<=before)return result;
    }
}

struct WinSession final : Session {
    Handle pool;
    explicit WinSession(const std::wstring& proxy);
    std::unique_ptr<Stream> open(Response&,const std::wstring&,const std::wstring&,bool,
                                 const std::wstring&,std::string_view) override;
};
WinSession::WinSession(const std::wstring& proxy){
    bool direct=proxy==L"direct";
    pool.h=WinHttpOpen(L"NanoByte/0.01",proxy.empty()?WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY:
        direct?WINHTTP_ACCESS_TYPE_NO_PROXY:WINHTTP_ACCESS_TYPE_NAMED_PROXY,
        proxy.empty()||direct?nullptr:proxy.c_str(),nullptr,0);
    if(pool.h){
        WinHttpSetTimeouts(pool.h,5000,6000,8000,10000);
        if(!modernTls(pool.h)){WinHttpCloseHandle(pool.h);pool.h=nullptr;return;}
        DWORD protocols=WINHTTP_PROTOCOL_FLAG_HTTP2|WINHTTP_PROTOCOL_FLAG_HTTP3;
        if(!WinHttpSetOption(pool.h,WINHTTP_OPTION_ENABLE_HTTP_PROTOCOL,&protocols,sizeof(protocols))){
            protocols=WINHTTP_PROTOCOL_FLAG_HTTP2;
            WinHttpSetOption(pool.h,WINHTTP_OPTION_ENABLE_HTTP_PROTOCOL,&protocols,sizeof(protocols));
        }
    }
}

std::unique_ptr<Stream> WinSession::open(Response& r,const std::wstring& url,const std::wstring& headers,bool download,
                                         const std::wstring& method,std::string_view body){
    URL_COMPONENTS u{};
    if(!split(url,u)){r.error=L"Invalid URL";return {};}
    auto stream=std::make_unique<WinStream>();
    auto& connection=stream->connection;
    auto& request=stream->request;
    auto fail=[&]()->std::unique_ptr<Stream>{r.error=reason(GetLastError());return {};};
    std::wstring host(u.lpszHostName,u.dwHostNameLength),path=L"/";
    if(u.dwUrlPathLength)path.assign(u.lpszUrlPath,u.dwUrlPathLength);
    if(u.dwExtraInfoLength)path.append(u.lpszExtraInfo,u.dwExtraInfoLength);
    if(auto pos=path.find(L'#');pos!=path.npos)path.resize(pos);
    connection.h=WinHttpConnect(pool.h,host.c_str(),u.nPort,0);
    if(!connection.h)return fail();
    request.h=WinHttpOpenRequest(connection.h,method.c_str(),path.c_str(),nullptr,nullptr,nullptr,
        u.nScheme==INTERNET_SCHEME_HTTPS?WINHTTP_FLAG_SECURE:0);
    if(!request.h)return fail();
    DWORD policy=WINHTTP_OPTION_REDIRECT_POLICY_DISALLOW_HTTPS_TO_HTTP,redirects=8;
    DWORD disabled=WINHTTP_DISABLE_AUTHENTICATION|(r.noRedirect?WINHTTP_DISABLE_REDIRECTS:0)|
        (r.omitCookies?WINHTTP_DISABLE_COOKIES:0);
    if(!WinHttpSetOption(request.h,WINHTTP_OPTION_REDIRECT_POLICY,&policy,sizeof(policy))||
       !WinHttpSetOption(request.h,WINHTTP_OPTION_MAX_HTTP_AUTOMATIC_REDIRECTS,&redirects,sizeof(redirects))||
       !WinHttpSetOption(request.h,WINHTTP_OPTION_DISABLE_FEATURE,&disabled,sizeof(disabled)))return fail();
    if(!download){
        DWORD compression=winPreviewCompression;
        if(!WinHttpSetOption(request.h,WINHTTP_OPTION_DECOMPRESSION,&compression,sizeof(compression)))return fail();
    }
    if(r.interrupted()){r.error=L"Session changed";return {};}
    r.stage(Stage::Connect);
    if(!WinHttpSendRequest(request.h,headers.empty()?nullptr:headers.c_str(),DWORD(headers.size()),
                           body.empty()?nullptr:const_cast<char*>(body.data()),DWORD(body.size()),DWORD(body.size()),0))return fail();
    r.stage(Stage::Waiting);
    if(!WinHttpReceiveResponse(request.h,nullptr))return fail();
    DWORD n=sizeof(r.status);
    if(!WinHttpQueryHeaders(request.h,WINHTTP_QUERY_STATUS_CODE|WINHTTP_QUERY_FLAG_NUMBER,nullptr,&r.status,&n,nullptr))return fail();
    std::wstring actual(32768,0);n=DWORD(actual.size()*2);
    if(!WinHttpQueryOption(request.h,WINHTTP_OPTION_URL,actual.data(),&n))return fail();
    r.finalUrl=actual.c_str();
    DWORD protocol=0;
    n=sizeof(protocol);
    if(WinHttpQueryOption(request.h,WINHTTP_OPTION_HTTP_PROTOCOL_USED,&protocol,&n)){
        r.http2=protocol&WINHTTP_PROTOCOL_FLAG_HTTP2;
        r.http3=protocol&WINHTTP_PROTOCOL_FLAG_HTTP3;
    }
    constexpr DWORD codes[]={WINHTTP_QUERY_CONTENT_TYPE,WINHTTP_QUERY_CACHE_CONTROL,WINHTTP_QUERY_AGE,
        WINHTTP_QUERY_SET_COOKIE,WINHTTP_QUERY_VARY,WINHTTP_QUERY_ETAG,WINHTTP_QUERY_CONTENT_LENGTH,
        WINHTTP_QUERY_CONTENT_ENCODING,WINHTTP_QUERY_CONTENT_RANGE,WINHTTP_QUERY_LOCATION,WINHTTP_QUERY_LAST_MODIFIED,WINHTTP_QUERY_EXPIRES,WINHTTP_QUERY_DATE};
    static_assert(std::size(codes)==size_t(Header::AllowOrigin));
    for(size_t i=0;i<std::size(codes);++i)r.fields[i]=stream->query(codes[i]);
    r.fields[size_t(Header::AllowOrigin)]=stream->query(WINHTTP_QUERY_CUSTOM,L"Access-Control-Allow-Origin");
    // A presence test avoids accepting oversized or repeated embedding policies.
    auto checkHeader=[&](Header key,const wchar_t* name){
        DWORD bytes=0;
        if(WinHttpQueryHeaders(stream->request.h,WINHTTP_QUERY_CUSTOM,name,nullptr,&bytes,nullptr)||
           GetLastError()!=ERROR_WINHTTP_HEADER_NOT_FOUND)r.fields[size_t(key)]=L"present";
    };
    checkHeader(Header::Csp,L"Content-Security-Policy");
    checkHeader(Header::FrameOptions,L"X-Frame-Options");
    checkHeader(Header::Disposition,L"Content-Disposition");
    stream->incremental=!download&&!_wcsnicmp(r.header(Header::Type).c_str(),L"text/html",9);
    return stream;
}
}
std::shared_ptr<Session> winSession(const std::wstring& proxy){
    auto session=std::make_shared<WinSession>(proxy);
    return session->pool.h?session:nullptr;
}
}
