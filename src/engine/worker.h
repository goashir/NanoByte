#pragma once
#include <cstdint>
#include <memory>
#include <string_view>
#include <string>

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
    // A worker processes one bounded UTF-8 response per navigation.
    virtual bool submit(std::string_view)=0;
    virtual bool collect(std::wstring&)=0;
    virtual unsigned cpuLimit() const=0;
    virtual unsigned pid() const=0;
    virtual size_t committed() const=0;
};
std::shared_ptr<Worker> launch(std::uint64_t tab,std::wstring_view url,bool network);
int runWorker(const wchar_t* args);
}