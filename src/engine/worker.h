#pragma once
#include <cstdint>
#include <memory>
#include <string_view>

namespace web {
class Worker {
public:
    virtual ~Worker()=default;
    virtual bool alive() const=0;
    virtual unsigned progress() const=0;
    virtual std::uint64_t requested() const=0;
    virtual void answer(int kind,bool allow)=0;
    virtual bool granted(int kind) const=0;
    virtual unsigned pid() const=0;
    virtual size_t committed() const=0;
};
std::shared_ptr<Worker> launch(std::uint64_t tab,std::wstring_view url);
int runWorker(const wchar_t* args);
}