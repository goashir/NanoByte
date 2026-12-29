#define _Pre_defensive_
#include <msquic.h>
#include <bit>
#include <shlobj.h>
#include <filesystem>
#include <array>
#include <string>

namespace net {
namespace {
struct Api {
    HMODULE dll=nullptr;
    const QUIC_API_TABLE* api=nullptr;
    using Close=void(QUIC_API*)(const void*);
    Close release=nullptr;
    Api(){
        dll=LoadLibraryExW(L"msquic.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
        PWSTR root=nullptr;
        if(!dll&&SUCCEEDED(SHGetKnownFolderPath(FOLDERID_ProgramFiles,0,nullptr,&root))){
            auto dir=std::filesystem::path(root)/L"dotnet/shared/Microsoft.NETCore.App";
            CoTaskMemFree(root);
            std::error_code ec;
            for(auto& d:std::filesystem::directory_iterator(dir,ec)){
                if(!d.path().filename().wstring().starts_with(L"10."))continue;
                dll=LoadLibraryExW((d.path()/L"msquic.dll").c_str(),nullptr,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_SYSTEM32);
                if(dll)break;
            }
        }
        if(!dll)return;
        using Open=QUIC_STATUS(QUIC_API*)(uint32_t,const void**);
        auto open=std::bit_cast<Open>(GetProcAddress(dll,"MsQuicOpenVersion"));
        release=std::bit_cast<Close>(GetProcAddress(dll,"MsQuicClose"));
        const void* table=nullptr;
        if(open&&release&&QUIC_SUCCEEDED(open(2,&table)))api=static_cast<const QUIC_API_TABLE*>(table);
    }
    ~Api(){if(api)release(api);if(dll)FreeLibrary(dll);}
};
struct Exchange {
    HANDLE done=CreateEventW(nullptr,TRUE,FALSE,nullptr);
    std::array<unsigned char,65537> data{};
    size_t size=0;
    bool complete=false;
    ~Exchange(){if(done)CloseHandle(done);}
    static QUIC_STATUS QUIC_API connection(HQUIC,void* context,QUIC_CONNECTION_EVENT* e){
        if(e->Type==QUIC_CONNECTION_EVENT_SHUTDOWN_COMPLETE)SetEvent(static_cast<Exchange*>(context)->done);
        return QUIC_STATUS_SUCCESS;
    }
    static QUIC_STATUS QUIC_API stream(HQUIC,void* context,QUIC_STREAM_EVENT* e){
        auto& self=*static_cast<Exchange*>(context);
        if(e->Type==QUIC_STREAM_EVENT_RECEIVE){
            for(unsigned i=0;i<e->RECEIVE.BufferCount;++i){
                auto& b=e->RECEIVE.Buffers[i];
                if(b.Length>self.data.size()-self.size)return QUIC_STATUS_INVALID_PARAMETER;
                memcpy(self.data.data()+self.size,b.Buffer,b.Length);
                self.size+=b.Length;
            }
        }else if(e->Type==QUIC_STREAM_EVENT_PEER_SEND_SHUTDOWN){
            self.complete=true;SetEvent(self.done);
        }
        return QUIC_STATUS_SUCCESS;
    }
};
}
std::string doq(const std::string& query){
    static Api library;
    auto q=library.api;
    Exchange x;
    if(!q||!x.done)return {};
    HQUIC reg=nullptr,config=nullptr,conn=nullptr,stream=nullptr;
    QUIC_BUFFER alpn{3,(uint8_t*)"doq"};
    QUIC_CREDENTIAL_CONFIG creds{};
    creds.Flags=QUIC_CREDENTIAL_FLAG_CLIENT;
    std::string packet{char(query.size()>>8),char(query.size())};
    packet+=query;
    QUIC_BUFFER send{uint32_t(packet.size()),(uint8_t*)packet.data()};
    if(QUIC_SUCCEEDED(q->RegistrationOpen(nullptr,&reg))&&
       QUIC_SUCCEEDED(q->ConfigurationOpen(reg,&alpn,1,nullptr,0,nullptr,&config))&&
       QUIC_SUCCEEDED(q->ConfigurationLoadCredential(config,&creds))&&
       QUIC_SUCCEEDED(q->ConnectionOpen(reg,Exchange::connection,&x,&conn))&&
       QUIC_SUCCEEDED(q->ConnectionStart(conn,config,QUIC_ADDRESS_FAMILY_UNSPEC,"dns.adguard-dns.com",853))&&
       QUIC_SUCCEEDED(q->StreamOpen(conn,QUIC_STREAM_OPEN_FLAG_NONE,Exchange::stream,&x,&stream))&&
       QUIC_SUCCEEDED(q->StreamStart(stream,QUIC_STREAM_START_FLAG_NONE))&&
       QUIC_SUCCEEDED(q->StreamSend(stream,&send,1,QUIC_SEND_FLAG_FIN,nullptr)))WaitForSingleObject(x.done,4500);
    if(conn)q->ConnectionShutdown(conn,QUIC_CONNECTION_SHUTDOWN_FLAG_SILENT,0);
    if(stream)q->StreamClose(stream);
    if(conn)q->ConnectionClose(conn);
    if(config)q->ConfigurationClose(config);
    if(reg)q->RegistrationClose(reg);
    if(!x.complete||x.size<2||size_t(x.data[0]*256+x.data[1])+2!=x.size)return {};
    return std::string((char*)x.data.data()+2,x.size-2);
}
}
