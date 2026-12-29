#pragma once
#include <string>
#include <mutex>
#include "../storage/lru.h"
namespace net {
enum class DnsMode { System, Https, Quic };
DnsMode dnsMode();
void setDnsMode(DnsMode);
unsigned networkId();
struct Resolver {
    struct Entry {std::string value; unsigned long long until;};
    std::mutex guard;
    LruCache<Entry> cache{16384,2u<<20};
    unsigned version=0;
    DnsMode mode=dnsMode();
    bool resolve(const std::wstring&,unsigned,std::string&);
};
}
