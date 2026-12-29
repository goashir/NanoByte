#pragma once
#include "transport.h"
namespace net {
// Blocking broker API. Each instance owns an isolated, cookie-free connection.
// Call on a worker thread, with one reader and one writer at most.
class WebSocket {
    Handle pool,connection,socket;
    std::atomic<bool> closed=false;
public:
    bool connect(std::wstring url);
    bool send(const std::string& data,bool binary=false);
    bool receive(std::string& data,bool& binary);
    void close();
};
}
