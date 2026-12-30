#pragma once
#include <string>
#include <string_view>

namespace web::markup {
using Name=std::string_view;
std::wstring wide(Name);
std::string lower(Name);
std::string utf8(std::wstring_view);

inline Name trim(Name s){
    auto first=s.find_first_not_of(" \t\r\n\f");
    if(first==s.npos)return {};
    return s.substr(first,s.find_last_not_of(" \t\r\n\f")-first+1);
}
}
