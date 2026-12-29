#pragma once
#include "network.h"
#include <winhttp.h>
namespace net {
inline constexpr char curlPreviewEncoding[]="gzip, deflate, br, zstd";
inline constexpr DWORD winPreviewCompression=WINHTTP_DECOMPRESSION_FLAG_GZIP|WINHTTP_DECOMPRESSION_FLAG_DEFLATE;
inline std::wstring previewEncoding(Backend backend){
    if(backend==Backend::WinHttp)return L"gzip, deflate";
    return {curlPreviewEncoding,curlPreviewEncoding+sizeof(curlPreviewEncoding)-1};
}
struct Handle {
    HINTERNET h=nullptr;
    ~Handle(){if(h) WinHttpCloseHandle(h);}
    Handle()=default;
    Handle(const Handle&)=delete;
};
inline bool modernTls(HINTERNET pool){
    DWORD tls=WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2|WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_3;
    if(WinHttpSetOption(pool,WINHTTP_OPTION_SECURE_PROTOCOLS,&tls,sizeof(tls)))return true;
    tls=WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2;
    return WinHttpSetOption(pool,WINHTTP_OPTION_SECURE_PROTOCOLS,&tls,sizeof(tls));
}
bool split(const std::wstring& url,URL_COMPONENTS& u);
bool systemProxy(HINTERNET,const std::wstring&,const URL_COMPONENTS&,std::wstring&);
std::shared_ptr<Session> curlSession(const std::wstring& proxy);
std::shared_ptr<Session> winSession(const std::wstring& proxy);
}
