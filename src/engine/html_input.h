#pragma once
#include "document.h"
#include <charconv>
#include <cmath>

namespace web {
// HTML exposes one LF per line break even when the native editor uses CRLF.
inline void normalizeTextarea(std::wstring& text){
    auto first=text.find(L'\r');
    if(first==text.npos)return;
    size_t out=first;
    for(size_t i=first;i<text.size();++i){
        if(text[i]!=L'\r'){text[out++]=text[i];continue;}
        if(i+1<text.size()&&text[i+1]==L'\n')++i;
        text[out++]=L'\n';
    }
    text.resize(out);
}

inline bool htmlNumber(std::string_view value,double& result){
    // from_chars also accepts a trailing decimal point, unlike HTML.
    if(value.empty()||value.front()=='+')return false;
    auto dot=value.find('.');
    if(dot!=value.npos&&(dot+1==value.size()||value[dot+1]<'0'||value[dot+1]>'9'))return false;
    auto end=value.data()+value.size();
    auto parsed=std::from_chars(value.data(),end,result,std::chars_format::general);
    return parsed.ec==std::errc{}&&parsed.ptr==end&&std::isfinite(result);
}

// Keep invalid email tokens for constraint validation, including empty ones.
template<class Char>
void sanitizeSingleLine(std::basic_string<Char>& value,TextType type,bool multiple){
    std::erase_if(value,[](Char c){return c=='\r'||c=='\n';});
    if(type!=TextType::Email&&type!=TextType::Url)return;
    const bool list=type==TextType::Email&&multiple;
    auto space=[](Char c){return c==' '||c=='\t'||c=='\f';};
    size_t written=0,start=0;
    while(start<value.size()){
        size_t end=list?value.find(Char(','),start):value.size();
        if(end==value.npos)end=value.size();
        size_t last=end;
        while(start<last&&space(value[start]))++start;
        while(last>start&&space(value[last-1]))--last;
        while(start<last)value[written++]=value[start++];
        if(end==value.size())break;
        value[written++]=',';
        start=end+1;
    }
    value.resize(written);
}
} // namespace web
