#pragma once
#include <cstdint>
#include <memory>
#include <string_view>
#include <string>
#include "document.h"

namespace web {
class Worker {
public:
    virtual ~Worker()=default;
    virtual bool alive() const=0;
    virtual unsigned progress() const=0;
    virtual std::uint64_t requested() const=0;
    virtual void answer(int kind,bool allow)=0;
    virtual bool granted(int kind) const=0;
    virtual void background(bool enabled)=0;
    virtual void setViewport(float density,float viewportWidth,float viewportHeight)=0;
    // The network producer publishes a growing prefix. Only the UI collects.
    virtual bool submit(std::string_view,std::wstring_view url,std::wstring_view mime,bool final)=0;
    virtual bool collect(Document&)=0;
    virtual void submitStyles(const Sheets&)=0;
    virtual bool submitIcon(std::string_view)=0;
    virtual bool collectIcon(std::vector<std::uint32_t>&)=0;
    virtual unsigned cpuLimit() const=0;
    virtual unsigned pid() const=0;
    virtual size_t committed() const=0;
};
std::shared_ptr<Worker> launch(std::uint64_t tab,std::wstring_view url,bool network,float density=1.f,float viewportWidth=1280.f,float viewportHeight=720.f);
int runWorker(const wchar_t* args);
}
