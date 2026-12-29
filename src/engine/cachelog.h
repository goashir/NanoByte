#pragma once
#include <string>
#include <vector>
namespace net {
struct CacheEvent { std::wstring name,time; };
std::vector<CacheEvent> cacheLog(bool priv);
}
