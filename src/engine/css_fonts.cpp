#include "markup.h"
#include "css_grid.h"
#include "css_values.h"
#include <algorithm>
#include <charconv>
#include <optional>

namespace web::markup {
namespace {
Name unquote(Name value){
    value=trim(value);
    if(value.size()>=2&&(value.front()=='"'||value.front()=='\'')&&value.back()==value.front()){
        value.remove_prefix(1);value.remove_suffix(1);
    }
    return value;
}
std::optional<FontRange> unicodeRange(Name value){
    auto folded=lower(trim(value));
    value=folded;
    if(!value.starts_with("u+"))return {};
    value.remove_prefix(2);
    auto hex=[](Name digits)->std::optional<std::uint32_t>{
        if(digits.empty()||digits.size()>6)return {};
        std::uint32_t number=0;
        auto [end,error]=std::from_chars(digits.data(),digits.data()+digits.size(),number,16);
        if(error!=std::errc{}||end!=digits.data()+digits.size())return {};
        return number;
    };
    const auto wild=value.find('?');
    std::optional<std::uint32_t> first,last;
    if(wild!=value.npos){
        if(value.size()>6||value.find_first_not_of('?',wild)!=value.npos)return {};
        std::string low(value.substr(0,wild)),high=low;
        low.append(value.size()-wild,'0');high.append(value.size()-wild,'f');
        first=hex(low);last=hex(high);
    }else{
        auto dash=value.find('-');
        first=hex(value.substr(0,dash));
        last=dash==value.npos?first:hex(value.substr(dash+1));
    }
    if(!first||!last||*first>*last||*first>0x10ffff)return {};
    return FontRange{*first,std::min<std::uint32_t>(*last,0x10ffff)};
}
template<class Parse> bool setRange(Name value,unsigned& minimum,unsigned& maximum,Parse parse){
    const auto parts=cssComponents(value);
    if(parts.empty()||parts.size()>2)return false;
    auto low=parse(parts.front()),high=parse(parts.back());
    if(!low||!high||*low>*high)return false;
    minimum=*low;maximum=*high;
    return true;
}

std::optional<std::string> declarations(Name source,size_t end){
    if(end>=source.size())return {};
    const auto brace=source.find('{',end);
    if(brace==source.npos||brace-end>256)return {};
    char quote=0;
    std::string result;
    for(size_t i=brace+1;i<source.size()&&result.size()<8192;++i){
        const char c=source[i];
        if(quote){
            result+=c;
            if(c=='\\'&&i+1<source.size())result+=source[++i];
            else if(c==quote)quote=0;
        }else if(c=='"'||c=='\''){quote=c;result+=c;}
        else if(c=='/'&&i+1<source.size()&&source[i+1]=='*'){
            auto close=source.find("*/",i+2);
            if(close==source.npos)return {};
            i=close+1;result+=' ';
        }else if(c=='}')return result;
        else if(c=='{')return {};
        else result+=c;
    }
    return {};
}

std::optional<FontContainer> formatHint(Name value){
    auto folded=lower(unquote(value));
    if(folded=="woff")return FontContainer::Woff;
    if(folded=="woff2")return FontContainer::Woff2;
    if(folded=="truetype"||folded=="opentype")return FontContainer::OpenType;
    return {};
}
}

void indexFontFace(Writer& writer,Name source,size_t preludeEnd,const std::wstring* base){
    if(writer.out.meta.fontCount>=fontFaceLimit||!writer.resolveUrl)return;
    auto raw=declarations(source,preludeEnd);
    if(!raw)return;
    FontFaceRule rule;
    Name family,src;
    for(auto declaration:cssComponents(*raw,';')){
        auto colon=declaration.find(':');
        if(colon==declaration.npos)continue;
        const auto key=lower(trim(declaration.substr(0,colon)));
        auto actual=trim(declaration.substr(colon+1));
        const auto normalized=lower(actual);
        if(key=="font-family")family=unquote(actual);
        else if(key=="src")src=actual;
        else if(key=="font-weight")
            setRange(normalized,rule.minWeight,rule.maxWeight,fontWeightValue);
        else if(key=="font-stretch")
            setRange(normalized,rule.minStretch,rule.maxStretch,fontStretchValue);
        else if(key=="font-style"){
            if(normalized=="normal")rule.style=FontStyle::Normal;
            else if(normalized=="italic")rule.style=FontStyle::Italic;
            else if(normalized.starts_with("oblique"))rule.style=FontStyle::Oblique;
        }else if(key=="font-display"){
            if(normalized=="swap")rule.display=FontDisplay::Swap;
            else if(normalized=="block")rule.display=FontDisplay::Block;
            else if(normalized=="fallback")rule.display=FontDisplay::Fallback;
            else if(normalized=="optional")rule.display=FontDisplay::Optional;
            else if(normalized=="auto")rule.display=FontDisplay::Auto;
        }else if(key=="unicode-range"){
            const auto list=cssComponents(normalized,',');
            if(list.empty()||list.size()>fontRangeLimit)continue;
            std::array<FontRange,fontRangeLimit> ranges{};
            unsigned count=0;
            for(auto range:list){
                auto parsed=unicodeRange(range);
                if(!parsed)break;
                ranges[count++]=*parsed;
            }
            if(count==list.size()){rule.rangeCount=count;rule.ranges=ranges;}
        }
    }
    if(family.empty()||family.size()>128||src.empty())return;
    for(auto entry:cssComponents(src,',')){
        if(rule.sourceCount==fontSourceLimit)break;
        const auto parts=cssComponents(entry);
        if(parts.empty()||parts.size()>2)continue;
        auto location=parts[0];
        if(!lower(location).starts_with("url(")||!location.ends_with(')'))continue;
        FontContainer format=FontContainer::Any;
        if(parts.size()==2){
            auto hint=parts[1];
            if(!lower(hint).starts_with("format(")||!hint.ends_with(')'))continue;
            auto parsed=formatHint(hint.substr(7,hint.size()-8));
            if(!parsed)continue;
            format=*parsed;
        }
        auto url=writer.resolveUrl(unquote(location.substr(4,location.size()-5)),
            base?std::wstring_view(*base):std::wstring_view{});
        if(url.empty()||url.size()>4096)continue;
        if(auto stored=writer.putUrl(url);stored.length)rule.sources[rule.sourceCount++]={stored,format};
    }
    if(!rule.sourceCount)return;
    rule.family=writer.put(wide(family));
    if(rule.family.length)writer.out.fonts[writer.out.meta.fontCount++]=rule;
}
} // namespace web::markup
