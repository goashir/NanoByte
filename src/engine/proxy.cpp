#include "transport.h"
#include <shlwapi.h>
#include <sstream>
namespace net {
namespace {
struct UserSettings : WINHTTP_CURRENT_USER_IE_PROXY_CONFIG {
    ~UserSettings(){
        GlobalFree(lpszAutoConfigUrl);
        GlobalFree(lpszProxy);
        GlobalFree(lpszProxyBypass);
    }
};
struct Resolved : WINHTTP_PROXY_INFO {
    ~Resolved(){GlobalFree(lpszProxy);GlobalFree(lpszProxyBypass);}
};
std::wstring selectProxy(const URL_COMPONENTS& u,LPCWSTR proxies,LPCWSTR bypass){
    if(!proxies)return {};
    std::wstring host(u.lpszHostName,u.dwHostNameLength);
    std::wstring endpoint=host+L":"+std::to_wstring(u.nPort);
    auto tokens=[](std::wstring list){
        for(auto& c:list)if(c==L';')c=L' ';
        return std::wistringstream(list);
    };
    if(bypass){
        auto list=tokens(bypass);
        for(std::wstring pattern;list>>pattern;){
            if(!_wcsicmp(pattern.c_str(),L"<local>")&&host.find_first_of(L".:")==host.npos)return {};
            if(PathMatchSpecW(host.c_str(),pattern.c_str())||PathMatchSpecW(endpoint.c_str(),pattern.c_str()))return {};
        }
    }
    auto list=tokens(proxies);
    auto scheme=u.nScheme==INTERNET_SCHEME_HTTPS?L"https=":L"http=";
    for(std::wstring entry;list>>entry;){
        if(entry.find(L'=')==entry.npos)return entry;
        if(!_wcsnicmp(entry.c_str(),scheme,wcslen(scheme)))return entry.substr(wcslen(scheme));
    }
    return {};
}
}
// Resolve Windows proxy policy for each destination, including redirect hops.
// Never enable automatic logon for PAC scripts or inherit curl's proxy env.
bool systemProxy(HINTERNET pool,const std::wstring& url,const URL_COMPONENTS& u,std::wstring& proxy){
    UserSettings settings{};
    if(!pool||!WinHttpGetIEProxyConfigForCurrentUser(&settings))return false;
    if(settings.lpszAutoConfigUrl||settings.fAutoDetect){
        WINHTTP_AUTOPROXY_OPTIONS options{};
        if(settings.lpszAutoConfigUrl){
            options.dwFlags=WINHTTP_AUTOPROXY_CONFIG_URL;
            options.lpszAutoConfigUrl=settings.lpszAutoConfigUrl;
        }else{
            options.dwFlags=WINHTTP_AUTOPROXY_AUTO_DETECT;
            options.dwAutoDetectFlags=WINHTTP_AUTO_DETECT_TYPE_DHCP|WINHTTP_AUTO_DETECT_TYPE_DNS_A;
        }
        Resolved result{};
        if(WinHttpGetProxyForUrl(pool,url.c_str(),&options,&result)){
            proxy=selectProxy(u,result.lpszProxy,result.lpszProxyBypass);
            return true;
        }
        if(settings.lpszAutoConfigUrl||GetLastError()!=ERROR_WINHTTP_AUTODETECTION_FAILED)return false;
    }
    proxy=selectProxy(u,settings.lpszProxy,settings.lpszProxyBypass);
    return true;
}
}
