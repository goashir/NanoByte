#include "websocket.h"
namespace net {
namespace {
constexpr size_t limit=1024*1024;
bool utf8(const std::string& s){
    return s.empty()||MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,s.data(),int(s.size()),nullptr,0)>0;
}
}
bool WebSocket::connect(std::wstring url){
    if(pool.h||offline()||url.find(L'#')!=url.npos)return false;
    bool secure=!_wcsnicmp(url.c_str(),L"wss://",6);
    if(!secure&&_wcsnicmp(url.c_str(),L"ws://",5))return false;
    url.replace(0,2,L"http");
    URL_COMPONENTS u{};
    if(!split(url,u))return false;
    auto route=proxy();
    bool direct=route==L"direct";
    pool.h=WinHttpOpen(L"NanoByte/0.01",route.empty()?WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY:
        direct?WINHTTP_ACCESS_TYPE_NO_PROXY:WINHTTP_ACCESS_TYPE_NAMED_PROXY,
        direct||route.empty()?nullptr:route.c_str(),nullptr,0);
    if(!pool.h||!modernTls(pool.h)||!WinHttpSetTimeouts(pool.h,5000,6000,8000,10000))return false;
    std::wstring host(u.lpszHostName,u.dwHostNameLength),path=L"/";
    if(u.dwUrlPathLength)path.assign(u.lpszUrlPath,u.dwUrlPathLength);
    if(u.dwExtraInfoLength)path.append(u.lpszExtraInfo,u.dwExtraInfoLength);
    connection.h=WinHttpConnect(pool.h,host.c_str(),u.nPort,0);
    if(!connection.h)return false;
    Handle req;
    req.h=WinHttpOpenRequest(connection.h,L"GET",path.c_str(),nullptr,nullptr,nullptr,secure?WINHTTP_FLAG_SECURE:0);
    DWORD disabled=WINHTTP_DISABLE_AUTHENTICATION|WINHTTP_DISABLE_COOKIES|WINHTTP_DISABLE_REDIRECTS;
    DWORD status=0,n=sizeof(status);
    if(!req.h||!WinHttpSetOption(req.h,WINHTTP_OPTION_DISABLE_FEATURE,&disabled,sizeof(disabled))||
       !WinHttpSetOption(req.h,WINHTTP_OPTION_UPGRADE_TO_WEB_SOCKET,nullptr,0)||offline()||
       !WinHttpSendRequest(req.h,nullptr,0,nullptr,0,0,0)||!WinHttpReceiveResponse(req.h,nullptr)||
       !WinHttpQueryHeaders(req.h,WINHTTP_QUERY_STATUS_CODE|WINHTTP_QUERY_FLAG_NUMBER,nullptr,&status,&n,nullptr)||
       status!=101||offline())return false;
    socket.h=WinHttpWebSocketCompleteUpgrade(req.h,0);
    return socket.h!=nullptr;
}
bool WebSocket::send(const std::string& data,bool binary){
    if(!socket.h||closed||offline()||data.size()>limit||(!binary&&!utf8(data)))return false;
    auto type=binary?WINHTTP_WEB_SOCKET_BINARY_MESSAGE_BUFFER_TYPE:WINHTTP_WEB_SOCKET_UTF8_MESSAGE_BUFFER_TYPE;
    return WinHttpWebSocketSend(socket.h,type,const_cast<char*>(data.data()),DWORD(data.size()))==NO_ERROR;
}
bool WebSocket::receive(std::string& data,bool& binary){
    std::string message;
    char buffer[8192];
    while(socket.h&&!closed&&!offline()){
        DWORD count=0;
        WINHTTP_WEB_SOCKET_BUFFER_TYPE type{};
        if(WinHttpWebSocketReceive(socket.h,buffer,sizeof(buffer),&count,&type)!=NO_ERROR||
            type==WINHTTP_WEB_SOCKET_CLOSE_BUFFER_TYPE||message.size()+count>limit){close();return false;}
        message.append(buffer,count);
        if(type==WINHTTP_WEB_SOCKET_BINARY_FRAGMENT_BUFFER_TYPE||type==WINHTTP_WEB_SOCKET_UTF8_FRAGMENT_BUFFER_TYPE)continue;
        binary=type==WINHTTP_WEB_SOCKET_BINARY_MESSAGE_BUFFER_TYPE;
        if(!binary&&!utf8(message)){close();return false;}
        data.swap(message);return true;
    }
    return false;
}
void WebSocket::close(){
    if(socket.h&&!closed.exchange(true))WinHttpWebSocketShutdown(socket.h,1000,nullptr,0);
}
}
