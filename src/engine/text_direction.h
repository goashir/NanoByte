#pragma once
#include <windows.h>
#include <algorithm>
#include <iterator>
#include <string_view>

namespace web {
inline bool firstStrongRtl(std::wstring_view text,bool inherited){
    WORD types[128];
    while(!text.empty()){
        int n=int(std::min<size_t>(text.size(),std::size(types)));
        if(!GetStringTypeW(CT_CTYPE2,text.data(),n,types))break;
        for(int i=0;i<n;++i){
            if(types[i]==C2_RIGHTTOLEFT)return true;
            if(types[i]==C2_LEFTTORIGHT)return false;
        }
        text.remove_prefix(n);
    }
    return inherited;
}
}
