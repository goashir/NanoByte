#pragma once
#include <windows.h>
#include "dns.h"
#include "budget.h"
#include "form_data.h"
#include "cachelog.h"
#include <array>
#include <atomic>
#include <memory>
#include <mutex>
#include <stop_token>
#include <string>
#include <vector>
#include <cstdint>
namespace web {class Worker;struct Document;struct ImageData;struct WebFont;}
namespace net {
inline constexpr auto windowBudgetMiB=budget::window;
inline constexpr auto pressureMiB=budget::pressure;
enum class Backend { Curl, WinHttp };
Backend backend();
void setBackend(Backend);
enum class Header { Type,CacheControl,Age,SetCookie,Vary,ETag,Length,Encoding,Range,Location,Modified,Expires,Date,AllowOrigin,Csp,FrameOptions,Disposition,Count };
struct Metadata {
    DWORD status=0;
    bool http2=false,http3=false;
    std::wstring finalUrl;
    std::array<std::wstring,size_t(Header::Count)> fields;
    const std::wstring& header(Header key) const {return fields[size_t(key)];}
};
struct Response;
struct Stream {
    virtual ~Stream()=default;
    virtual bool read(Response&,char*,DWORD,DWORD&)=0;
};
struct Session {
    std::atomic<unsigned long long> epoch=0;
    virtual void interrupt(){++epoch;}
    virtual ~Session()=default;
    virtual std::unique_ptr<Stream> open(Response&,const std::wstring&,const std::wstring&,bool,
                                         const std::wstring&,std::string_view)=0;
};
enum class Stage { Queued, Cache, Dns, Connect, Waiting, Receiving };
struct Response : Metadata {
    std::atomic<Stage>* progress=nullptr;
    void stage(Stage value){if(progress)progress->store(value,std::memory_order_relaxed);}
    bool noRedirect=false,omitCookies=false;
    std::shared_ptr<Session> session;
    std::unique_ptr<Stream> stream;
    std::wstring error;
    std::stop_token stop;
    unsigned long long epoch=0;
    explicit Response(std::stop_token token={}):stop(token){}
    Response(const Response&)=delete;
    Response& operator=(const Response&)=delete;
    bool interrupted() const {return stop.stop_requested()||(session&&epoch!=session->epoch);}
    bool open(std::wstring url,bool priv,const std::wstring& headers=L"",bool download=false,
              const unsigned long long* expected=nullptr,const std::wstring& method=L"GET",std::string_view body={});
    bool read(char* buffer,DWORD capacity,DWORD& bytes);
};
struct StylesheetBatch;
struct ImageResource {
    std::wstring url;
    std::shared_ptr<web::ImageData> decoded;
    bool ready=false,consumed=false;
    size_t decodedBytes=0;
};
struct FontResource {
    std::wstring key;
    std::shared_ptr<const web::WebFont> asset;
    unsigned elapsed=0;
    bool ready=false,consumed=false;
};
struct Page {
    std::atomic<bool> done=false;
    std::stop_source cancel;
    std::atomic<unsigned> percent=0;
    std::atomic<Stage> stage=Stage::Queued;
    std::shared_ptr<TabCache> cache;
    std::wstring title,body,url,mime;
    std::string bytes, source;
    bool sourceLimited=false,bypassCache=false,allowFrameFetch=false;
    bool truncated=false,failed=false;
    DWORD httpStatus=0;
    std::weak_ptr<web::Worker> worker;
    // Only the UI thread reads or replaces display snapshots.
    std::shared_ptr<web::Document> document;
    bool eagerImagesPending=false,hasLazyImages=false;
    std::vector<std::uint32_t> icon;
    bool waitingIcon=false;
    std::mutex imageGuard;
    std::vector<ImageResource> images;
    size_t imageBytes=0;
    std::mutex fontGuard;
    std::vector<FontResource> fonts;
    size_t fontBytes=0;
    std::stop_source stylesCancel;
    std::shared_ptr<StylesheetBatch> styles;
    unsigned long long stylesDeadline=0,generation=0;
};
bool external(std::wstring url);
struct CacheStats { size_t entries,bytes,hits,misses; };
void adapt(size_t committed);
void diskPath(std::wstring path);
CacheStats stats(bool priv);
void trimCaches();
void clearCache(bool priv);
void clearSiteCache(const std::wstring& url,bool priv,const std::shared_ptr<TabCache>& tab={});
bool valid(const std::wstring&);
bool offline();
std::wstring proxy();
void configure(bool,const std::wstring&);
void clear(bool priv);
void shutdown();
std::shared_ptr<Page> fetch(std::wstring,bool,std::weak_ptr<web::Worker> worker={},std::shared_ptr<TabCache> cache={},
                            std::wstring method=L"GET",std::string body={},bool bypassCache=false,web::FormEncoding encoding=web::FormEncoding::Url);
bool requestIcon(const std::shared_ptr<Page>&,std::wstring,bool);
void requestImages(const std::shared_ptr<Page>&,bool,const std::vector<unsigned>&,bool includeLazy=false);
void updateFonts(const std::shared_ptr<Page>&,bool);
void requestStyles(const std::shared_ptr<Page>&,bool);
void finishStyles(Page&);
}
