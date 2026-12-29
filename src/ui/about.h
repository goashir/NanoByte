#pragma once
#include "../shell.h"

constexpr LPCWSTR pages[]={L"home",L"newtab",L"settings",L"downloads",L"history",L"bookmarks",L"extensions",L"performance",L"profiles",L"sessionrestore",L"customize",L"permissions"};
constexpr LPCWSTR pageNames[]={L"Home",L"New Tab",L"Settings",L"Downloads",L"History",L"Bookmarks",L"Extensions",L"Performance",L"Profiles",L"Session restore",L"Customize toolbar",L"Site permissions"};
constexpr LPCWSTR pageIcons[]={L"\uE80F",L"\uE710",L"\uE713",L"\uE896",L"\uE81C",L"\uE735",L"\uE74C",L"\uE9D9",L"\uE77B",L"\uE777",L"\uE9E9",L"\uEA18"};
constexpr LPCWSTR descriptions[]={
    L"Your library, tools and preferences in one place.",
    L"Search or jump straight to a browser page.",
    L"Manage search, appearance and your workspace.",
    L"Browse the files in your Downloads folder.",
    L"Find a previously visited address.",
    L"Revisit your saved pages.",
    L"Manage built-in browser tools.",
    L"Resource usage for this browser window.",
    L"Keep different workspaces separate.",
    L"Recover a window or reopen a recently closed tab.",
    L"Drag tools here or on the toolbar to reorder them.",
    L"Preview access requests without granting real device access."
};
static_assert(std::size(pages)==std::size(pageNames)&&std::size(pages)==std::size(pageIcons)&&std::size(pages)==std::size(descriptions));
inline int aboutIndex(std::wstring_view url){
    if(!url.starts_with(L"about:")) return -1;
    for(int i=0;i<int(std::size(pages));++i) if(url.substr(6)==pages[i]) return i;
    return -1;
}
