#pragma once
#include <string>
#include <deque>
#include <memory>
#include <cstddef>
#include <vector>
namespace net {
struct CacheEvent { std::wstring name,time; };
struct TabCache { size_t hits=0,misses=0; std::deque<CacheEvent> log; };
TabCache cacheSnapshot(const std::shared_ptr<TabCache>&,bool includeLog=false);
}
