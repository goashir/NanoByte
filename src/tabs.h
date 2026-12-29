#pragma once
#include "engine/engine.h"
#include <string>
#include <vector>

// Runtime-only work follows a moved tab. Duplicates and restored tabs start idle.
struct Loading {
    std::unique_ptr<web::Request> request;
    float fraction=0;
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
struct Tab {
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
extern std::vector<Tab> tabs, closed;
extern int active;
inline int count(){ return int(tabs.size()); }
