#pragma once
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <utility>
using Identity=std::uint64_t;
enum class EventType { Started, Ready, Stopped, Crashed, Permission, Pressure, Download, Activated, Sleeping };
struct BrowserEvent { EventType type; Identity tab; int value=0; };

// Window-thread dispatch. Each emission sees the subscriptions present at its
// start. A callback may unsubscribe itself or remove another pending listener.
class Events {
    using Handler=std::function<void(BrowserEvent)>;
    struct Subscription {EventType type; std::shared_ptr<Handler> fn;};
    std::map<unsigned long long,Subscription> handlers;
    unsigned long long serial=0;
public:
    using Token=unsigned long long;
    Token subscribe(EventType type,Handler fn){
        handlers.emplace(++serial,Subscription{type,std::make_shared<Handler>(std::move(fn))});
        return serial;
    }
    void unsubscribe(Token token){handlers.erase(token);}
    void clear(){handlers.clear();}
    void emit(BrowserEvent e){
        const auto limit=serial;
        auto it=handlers.begin();
        while(it!=handlers.end()&&it->first<=limit){
            if(it->second.type!=e.type){++it;continue;}
            auto key=it->first;
            auto fn=it->second.fn;
            (*fn)(e);
            it=handlers.upper_bound(key);
        }
    }
};
