#pragma once
#include "engine/engine.h"
#include "engine/worker.h"
namespace net { struct Page; }
#include <string>
#include <vector>

// Runtime-only work follows a moved tab. Duplicates and restored tabs start idle.
struct Loading {
    std::shared_ptr<web::Worker> request;
    float fraction=0;
    web::Time started=0;
    Loading()=default;
    Loading(Loading&&)=default;
    Loading& operator=(Loading&&)=default;
    Loading(const Loading&) {}
    Loading& operator=(const Loading&){ request.reset(); fraction=0; return *this; }
    explicit operator bool() const { return bool(request); }
};
struct PermissionDecision {
    int kind;
    int answer=0; // 0 pending, 1 yes, 2 no
};
using Identity=std::uint64_t;
Identity newIdentity();
struct WorkerSlot : std::shared_ptr<web::Worker> {
    using Base=std::shared_ptr<web::Worker>;
    using Base::operator=;
    WorkerSlot()=default;
    WorkerSlot(WorkerSlot&&)=default;
    WorkerSlot& operator=(WorkerSlot&&)=default;
    WorkerSlot(const WorkerSlot&) : Base() {}
    WorkerSlot& operator=(const WorkerSlot&){reset();return *this;}
};
struct Tab {
    Identity uid=newIdentity();
    bool crashed=false,received=false;
    WorkerSlot worker;
    std::shared_ptr<net::Page> response;
    std::vector<PermissionDecision> permissions;
    std::wstring address;
    bool showSound=false, muted=false, privateMode=false, googleSearch=false;
    int zoom=100;
    bool selected=false;
    int color=0;
    std::wstring group,location;
    std::vector<std::wstring> back,forward;
    Loading load;
    bool pinned=false,sleeping=false,collapsed=false;
    unsigned long long used=0,cpuTicks=0;
    std::vector<unsigned> preview;
    bool sameGroup(const Tab& other) const {
        return !group.empty()&&group==other.group&&privateMode==other.privateMode;
    }
};
enum class EventType { Started, Ready, Stopped, Crashed, Permission, Pressure, Download };
struct BrowserEvent { EventType type; Identity tab; int value=0; };
struct WindowState {
    Identity uid=newIdentity();
    std::vector<Tab> open=std::vector<Tab>(1), recent;
    int current=0;
    bool ticking=false;
    using Observer=void(*)(BrowserEvent);
    std::vector<Observer> observers;
    void emit(BrowserEvent e) const { for(auto observer:observers) observer(e); }
};
WindowState& browser();
// Temporary aliases for UI code as ownership moves to WindowState.
inline auto& tabs=browser().open;
inline auto& closed=browser().recent;
inline auto& active=browser().current;
inline int count(){ return int(tabs.size()); }
