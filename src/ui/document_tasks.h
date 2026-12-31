#pragma once
#include "../engine/document.h"
#include <windows.h>

namespace document_tasks {
inline constexpr UINT wake=WM_APP+48;
inline constexpr wchar_t key[]=L"NanoByte.DocumentTasks";
struct Toggle {
    std::weak_ptr<web::DomListeners> owner;
    web::DomNodeId node;
};
using Queue=std::vector<Toggle>;
inline void clear(HWND window){
    delete static_cast<Queue*>(RemovePropW(window,key));
}
inline void toggle(HWND window,const web::Document& doc,web::DomNodeId node){
    if(!doc.listeners)return;
    auto tasks=static_cast<Queue*>(GetPropW(window,key));
    if(!tasks){
        tasks=new Queue;
        if(!SetPropW(window,key,tasks)){delete tasks;return;}
        if(!PostMessageW(window,wake,0,0)){clear(window);return;}
    }
    for(auto& task:*tasks)if(task.node==node&&task.owner.lock()==doc.listeners)return;
    tasks->push_back({doc.listeners,node});
}
template<class Tabs> void drain(HWND window,const Tabs& tabs){
    // Detach first so handlers can safely queue work for the next turn.
    std::unique_ptr<Queue> tasks(static_cast<Queue*>(RemovePropW(window,key)));
    if(!tasks)return;
    for(auto& task:*tasks){
        auto owner=task.owner.lock();
        if(!owner)continue;
        std::shared_ptr<web::Document> target;
        for(auto& tab:tabs){
            if(!tab.response)continue;
            auto doc=tab.response->document;
            if(doc&&doc->listeners==owner){target=doc;break;}
        }
        if(target&&target->domNode(task.node))target->dispatch(task.node,web::DomEventType::Toggle);
    }
}
}
