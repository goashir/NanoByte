#pragma once
#include <algorithm>
#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

namespace web {
using DomNodeId=std::uint32_t;
enum class EventPhase { Capture, Target, Bubble };
enum class DomEventType { Click, Input, Change, Toggle };
struct DomEvent {
    const DomEventType type;
    const DomNodeId target;
    DomNodeId currentTarget=0;
    EventPhase phase=EventPhase::Target;
    bool stopped=false,immediate=false,canceled=false;
    void preventDefault(){if(type==DomEventType::Click)canceled=true;}
    void stopPropagation(){stopped=true;}
    void stopImmediatePropagation(){immediate=stopped=true;}
};
class DomListeners {
    struct Listener {
        uint64_t id;
        DomNodeId node;
        DomEventType type;
        std::function<void(DomEvent&)> fn;
        bool capture,once,removed=false;
    };
    uint64_t serial=0;
    std::vector<std::shared_ptr<Listener>> entries;
public:
    uint64_t add(DomNodeId node,DomEventType type,std::function<void(DomEvent&)> fn,
                 bool capture=false,bool once=false){
        entries.push_back(std::make_shared<Listener>(Listener{++serial,node,type,std::move(fn),capture,once}));
        return serial;
    }
    template<class Predicate> void prune(Predicate discard){
        entries.erase(std::remove_if(entries.begin(),entries.end(),[&](auto& l){
            return l->removed=l->removed||discard(l->node,l->id);
        }),entries.end());
    }
    void remove(uint64_t id){prune([=](auto,auto token){return token==id;});}
    bool dispatch(const std::vector<DomNodeId>& path,DomEventType type){
        if(path.empty()||entries.empty())return true;
        DomEvent e{type,path.front()};
        auto invoke=[&](size_t i,bool capture){
            e.currentTarget=path[i];
            e.phase=!i?EventPhase::Target:capture?EventPhase::Capture:EventPhase::Bubble;
            // Keep callbacks alive through removal and nested dispatch.
            const auto snapshot=entries;
            for(auto& l:snapshot){
                if(l->removed||l->node!=path[i]||l->type!=type||l->capture!=capture)continue;
                if(l->once)remove(l->id);
                l->fn(e);
                if(e.immediate)break;
            }
        };
        for(size_t i=path.size();i&&!e.stopped;--i)invoke(i-1,true);
        const size_t count=type==DomEventType::Toggle?1:path.size();
        for(size_t i=0;i<count&&!e.stopped;++i)invoke(i,false);
        return !e.canceled;
    }
};
}
