#pragma once
#include "network.h"
#include <winhttp.h>
namespace net {
struct Handle {
    HINTERNET h=nullptr;
    ~Handle(){if(h) WinHttpCloseHandle(h);}
    Handle()=default;
    Handle(const Handle&)=delete;
};
bool split(const std::wstring& url,URL_COMPONENTS& u);
bool systemProxy(HINTERNET,const std::wstring&,const URL_COMPONENTS&,std::wstring&);
std::shared_ptr<Session> curlSession(const std::wstring& proxy);
std::shared_ptr<Session> winSession(const std::wstring& proxy);
}
