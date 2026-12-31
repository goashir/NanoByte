#pragma once
#include "document.h"

namespace web {
// Keys borrow the packet or document text only during a single pass.
struct RadioGroup {
    unsigned form;
    std::wstring_view name;
    bool operator==(const RadioGroup&) const=default;
    struct Hash {
        size_t operator()(const RadioGroup& key) const {
            return std::hash<std::wstring_view>{}(key.name)^(size_t(key.form)*2654435761u);
        }
    };
};
template<class T> using RadioGroups=std::unordered_map<RadioGroup,T,RadioGroup::Hash>;

inline size_t firstMissingRadio(const Document& doc,unsigned form){
    struct Group {size_t first;bool required=false,checked=false;};
    RadioGroups<Group> groups;
    const auto end=doc.items.size();
    for(size_t i=0;i<end;++i){
        const auto& item=doc.items[i];
        if(item.formId!=form||item.kind!=Kind::Open||item.control!=Control::Radio)continue;
        auto name=doc.read(item.name);
        if(name.empty())continue;
        auto& group=groups.try_emplace(RadioGroup{form,name},Group{end}).first->second;
        // Disabled members contribute to group validity but cannot take focus.
        group.required|=bool(item.flags&Required);
        group.checked|=bool(item.flags&Checked);
        if(group.first==end&&!(item.flags&Disabled))group.first=i;
    }
    size_t missing=end;
    for(const auto& [key,group]:groups)
        if(group.required&&!group.checked)missing=std::min(missing,group.first);
    return missing;
}
}
