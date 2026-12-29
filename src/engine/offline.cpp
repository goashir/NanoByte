#include "engine.h"
#include <algorithm>

namespace web {
namespace {
class SimulatedRequest final : public Request {
    Time start;
public:
    explicit SimulatedRequest(Time now): start(now) {}
    float progress(Time now) const override {
        float t=std::min(1.f,float(now>start?now-start:0)/1200.f);
        return .04f+.96f*t*(1.7f-.7f*t);
    }
};
class Offline final : public Engine {
    std::unique_ptr<Request> navigate(std::wstring_view url,bool,Time now) override {
        if(url.empty()||url.starts_with(L"about:")) return {};
        return std::make_unique<SimulatedRequest>(now);
    }
};
}
Engine& offlineEngine(){
    static Offline backend;
    return backend;
}
}
