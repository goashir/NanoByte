#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include "transport.h"
#include "dns.h"
#include <future>
#include <vector>

namespace net {
std::string doq(const std::string&);
namespace {
struct Watch {
    std::atomic<unsigned> serial=1;
    HANDLE route=nullptr,address=nullptr;
    Watch(){
        NotifyRouteChange2(AF_UNSPEC,[](void* p,PMIB_IPFORWARD_ROW2,MIB_NOTIFICATION_TYPE){
            ++static_cast<Watch*>(p)->serial;
        },this,FALSE,&route);
        NotifyUnicastIpAddressChange(AF_UNSPEC,[](void* p,PMIB_UNICASTIPADDRESS_ROW,MIB_NOTIFICATION_TYPE){
            ++static_cast<Watch*>(p)->serial;
        },this,FALSE,&address);
    }
    ~Watch(){if(route)CancelMibChangeNotify2(route);if(address)CancelMibChangeNotify2(address);}
};
std::string doh(std::string query){
    Handle session,connection,req;
    session.h=WinHttpOpen(L"NanoByte DNS",WINHTTP_ACCESS_TYPE_NO_PROXY,nullptr,nullptr,0);
    if(!session.h||!modernTls(session.h))return {};
    WinHttpSetTimeouts(session.h,3500,3500,3500,4500);
    connection.h=WinHttpConnect(session.h,L"cloudflare-dns.com",443,0);
    if(!connection.h)return {};
    req.h=WinHttpOpenRequest(connection.h,L"POST",L"/dns-query",nullptr,nullptr,nullptr,WINHTTP_FLAG_SECURE);
    DWORD disable=WINHTTP_DISABLE_REDIRECTS|WINHTTP_DISABLE_AUTHENTICATION|WINHTTP_DISABLE_COOKIES;
    DWORD status=0,n=sizeof(status);
    if(!req.h||!WinHttpSetOption(req.h,WINHTTP_OPTION_DISABLE_FEATURE,&disable,sizeof(disable))||
       !WinHttpSendRequest(req.h,L"Content-Type: application/dns-message\r\nAccept: application/dns-message\r\n",-1,
            query.data(),DWORD(query.size()),DWORD(query.size()),0)||!WinHttpReceiveResponse(req.h,nullptr)||
       !WinHttpQueryHeaders(req.h,WINHTTP_QUERY_STATUS_CODE|WINHTTP_QUERY_FLAG_NUMBER,nullptr,&status,&n,nullptr)||status!=200)return {};
    std::string data;
    char buf[4096];
    while(WinHttpReadData(req.h,buf,sizeof(buf),&n)){
        if(!n)return data;
        if(data.size()+n>65535)return {};
        data.append(buf,n);
    }
    return {};
}
void add(std::string& list,int family,const void* ip){
    char out[64]{};
    if(!InetNtopA(family,const_cast<void*>(ip),out,sizeof(out)))return;
    if(!list.empty())list+=',';
    if(family==AF_INET6)list+='[';
    list+=out;
    if(family==AF_INET6)list+=']';
}
std::string encrypted(std::string name,int type,DnsMode mode){
    std::string q(12,0);
    q[2]=1;q[5]=1;
    if(name.ends_with('.'))name.pop_back();
    for(size_t i=0;i<name.size();){
        auto end=name.find('.',i);
        if(end==name.npos)end=name.size();
        if(end==i||end-i>63)return {};
        q+=char(end-i);q.append(name,i,end-i);i=end+1;
    }
    q.append("\0\0",2);q+=char(type);q.append("\0\1",2);
    auto a=mode==DnsMode::Https?doh(q):doq(q);
    auto word=[&](size_t i){return (unsigned char)a[i]*256+(unsigned char)a[i+1];};
    if(a.size()<q.size()||word(0)||(word(2)&0xfa0f)!=0x8000||word(4)!=1||a.compare(12,q.size()-12,q,12,q.size()-12))return {};
    std::string out;
    size_t i=q.size();
    for(int count=word(6);count>0&&out.size()<2048;--count){
        for(;;){
            if(i>=a.size())return {};
            unsigned len=(unsigned char)a[i++];
            if(!len)break;
            if(len>=192){++i;break;}
            if(len>63)return {};
            i+=len;
        }
        if(i+10>a.size())return {};
        int kind=word(i),cls=word(i+2),len=word(i+8);
        i+=10;
        if(i+len>a.size())return {};
        if(kind==type&&cls==1&&len==(type==1?4:16))add(out,type==1?AF_INET:AF_INET6,a.data()+i);
        i+=len;
    }
    return out;
}
}
unsigned networkId(){static Watch watch;return watch.serial;}
bool Resolver::resolve(const std::wstring& host,unsigned port,std::string& result){
    IN_ADDR v4{};
    if(host.find(L':')!=host.npos||InetPtonW(AF_INET,host.c_str(),&v4)==1)return true;
    wchar_t ascii[256]{};
    if(!IdnToAscii(IDN_USE_STD3_ASCII_RULES,host.c_str(),-1,ascii,256))return false;
    std::string name(ascii,ascii+wcslen(ascii)),ips;
    auto id=networkId();
    {
        std::lock_guard lock(guard);
        if(id!=version){cache.clear();version=id;}
        if(auto item=cache.find(host);item&&item->until>GetTickCount64())ips=item->value;
    }
    if(ips.empty()){
        if(mode==DnsMode::System){
            ADDRINFOW hints{},*answer=nullptr;
            hints.ai_socktype=SOCK_STREAM;
            if(GetAddrInfoW(ascii,nullptr,&hints,&answer))return false;
            for(auto p=answer;p&&ips.size()<4096;p=p->ai_next){
                if(p->ai_family==AF_INET)add(ips,AF_INET,&((sockaddr_in*)p->ai_addr)->sin_addr);
                if(p->ai_family==AF_INET6)add(ips,AF_INET6,&((sockaddr_in6*)p->ai_addr)->sin6_addr);
            }
            FreeAddrInfoW(answer);
        }else{
            auto six=std::async(std::launch::async,encrypted,name,28,mode);
            auto four=encrypted(name,1,mode);
            ips=six.get();
            if(!ips.empty()&&!four.empty())ips+=',';
            ips+=four;
        }
        if(ips.empty())return false;
        std::lock_guard lock(guard);
        // A lookup on the new route may have cleared the cache while this
        // lookup was still in flight. Never repopulate it with the old answer.
        if(id!=version||id!=networkId())return false;
        cache.put(host,{ips,GetTickCount64()+800000},ips.size()+sizeof(Entry));
    }
    result="+"+name+":"+std::to_string(port)+":"+ips;
    return true;
}
}
