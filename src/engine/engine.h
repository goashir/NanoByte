#pragma once
#include <cstdint>
#include <memory>
#include <string_view>

namespace web {
using Time = std::uint64_t; // monotonic milliseconds

// A request belongs to one tab. Destruction cancels pending work. Poll must
// never block the UI thread. A backend must copy any URL it needs later.
class Request {
public:
    virtual ~Request()=default;
    virtual float progress(Time now) const=0; // 0..1, terminal at 1
};

class Engine {
public:
    virtual ~Engine()=default;
    virtual std::unique_ptr<Request> navigate(std::wstring_view url,bool isPrivate,Time now)=0;
};

Engine& offlineEngine();
}
