#pragma once
#include "document.h"
#include <ranges>

namespace web {
// The snapshot places option records inside the owning select box.
inline auto selectOptionIndices(const Document& doc,size_t index){
    const auto first=index<doc.items.size()?index+1:doc.items.size();
    size_t end=first;
    while(end<doc.items.size()&&doc.items[end].kind!=Kind::Close)++end;
    return std::views::iota(first,end)|std::views::filter([&doc,index](size_t i){
        const auto& option=doc.items[i];
        return option.control==Control::Select&&(option.flags&SelectOption)&&
               option.controlId==doc.items[index].controlId;
    });
}

inline bool selectValueMissing(const Document& doc,size_t index){
    // Disabled selected options count for validity, but are omitted on submit.
    for(auto i:selectOptionIndices(doc,index)){
        const auto flags=doc.items[i].flags;
        if((flags&Checked)&&!(flags&Placeholder))return false;
    }
    return true;
}
}
