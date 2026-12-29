#pragma once
#include <windows.h>
#include <winhttp.h>
#include <atomic>
#include <memory>
#include <string>
namespace net {
struct Handle {
    HINTERNET h=nullptr;
    ~Handle(){if(h) WinHttpCloseHandle(h);}
    Handle()=default;
    Handle(const Handle&)=delete;
};
struct Session {
    Handle pool;
    std::atomic<bool> stopped=false;
    explicit Session(const std::wstring&);
};
struct Response {
    std::shared_ptr<Session> session;
    Handle connection,request;
    DWORD status=0;
    std::wstring finalUrl,error;
    std::wstring header(DWORD code) const;
    bool open(std::wstring url,bool priv,const std::wstring& headers=L"",bool download=false,const unsigned long long* expected=nullptr);
    bool read(char* buffer,DWORD capacity,DWORD& bytes);
};
struct Page {
    std::atomic<bool> done=false,cancel=false;
    std::atomic<unsigned> percent=0;
    std::wstring title,body,url;
    std::string bytes;
    bool submitted=false,truncated=false;
};
bool external(std::wstring url);
struct CacheStats { size_t entries,bytes; };
CacheStats stats(bool priv);
void trimCaches();
void clearCache(bool priv);
bool valid(const std::wstring&);
bool offline();
std::wstring proxy();
void configure(bool,const std::wstring&);
void clear(bool priv);
void shutdown();
std::shared_ptr<Page> fetch(std::wstring,bool);
}
