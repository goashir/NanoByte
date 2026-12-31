#pragma once
#include "engine/engine.h"
#include "events.h"
#include "storage/sites.h"
#include <set>
namespace downloads {struct Manager;}
namespace session {struct Writer;}
#include "engine/worker.h"
namespace net { struct Page; struct TabCache; }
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
struct TabCacheSlot : std::shared_ptr<net::TabCache> {
    using Base=std::shared_ptr<net::TabCache>;
    using Base::operator=;
    TabCacheSlot()=default;
    TabCacheSlot(TabCacheSlot&&)=default;
    TabCacheSlot& operator=(TabCacheSlot&&)=default;
    TabCacheSlot(const TabCacheSlot&) : Base() {}
    TabCacheSlot& operator=(const TabCacheSlot&){reset();return *this;}
};
struct Tab {
    Identity uid=newIdentity();
    struct {
        int offset=0,limit=0;
        int wheelRemainder=0;
        int scrollFrom=0,scrollTarget=0,scrollFrame=0;
        unsigned long long scrollStarted=0;
        int measuredWidth=0,measuredDpi=0,textHeight=0;
        struct Block { int top,first; };
        std::vector<Block> blocks;
    } viewport;
    bool crashed=false,received=false;
    WorkerSlot worker;
    std::shared_ptr<net::Page> response;
    TabCacheSlot cache;
    std::vector<PermissionDecision> permissions;
    std::wstring address;
    bool pendingFragmentNavigation=false;
    std::wstring pendingFragment;
    bool showSound=false, muted=false, privateMode=false, googleSearch=false;
    int zoom=100;
    bool selected=false;
    int color=0;
    std::wstring group,location;
    std::vector<std::wstring> back,forward;
    std::wstring requestMethod=L"GET";
    std::string requestBody;
    web::FormEncoding requestEncoding=web::FormEncoding::Url;
    Loading load;
    bool pinned=false,sleeping=false,collapsed=false;
    unsigned long long used=0,cpuTicks=0,backgroundSince=0;
    std::vector<unsigned> preview;
    bool sameGroup(const Tab& other) const {
        return !group.empty()&&group==other.group&&privateMode==other.privateMode;
    }
};
struct WindowState {
    Identity uid=newIdentity();
    std::vector<Tab> open=std::vector<Tab>(1), recent;
    int current=0;
    bool ticking=false;
    int timerPeriod=0;
    unsigned long long activity=0;
    bool closing=false;
    Events events;
    std::shared_ptr<downloads::Manager> transfers;
    std::shared_ptr<session::Writer> writer;
    HistoryStore history;
    std::wstring profile=L"Default";
    std::set<std::wstring> bookmarks,privateMarks;
};
WindowState& browser();
// Temporary aliases for UI code as ownership moves to WindowState.
inline auto& tabs=browser().open;
inline auto& closed=browser().recent;
inline auto& active=browser().current;
inline int count(){ return int(tabs.size()); }
