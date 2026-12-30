#include "css_rules.h"
#include "css_values.h"
#include <algorithm>
#include <charconv>
#include <cmath>

namespace web::markup {
namespace {
template<class T> std::optional<T> number(Name value){
    if(value.starts_with('+'))value.remove_prefix(1);
    if(value.empty())return {};
    T result{};
    auto [end,error]=std::from_chars(value.data(),value.data()+value.size(),result);
    if(error!=std::errc{}||end!=value.data()+value.size()||!std::isfinite(result))return {};
    return result;
}
std::optional<FlexDirection> direction(Name value){
    if(value=="row")return FlexDirection::Row;
    if(value=="row-reverse")return FlexDirection::RowReverse;
    if(value=="column")return FlexDirection::Column;
    if(value=="column-reverse")return FlexDirection::ColumnReverse;
    return {};
}
std::optional<FlexWrap> wrapping(Name value){
    if(value=="nowrap")return FlexWrap::NoWrap;
    if(value=="wrap")return FlexWrap::Wrap;
    if(value=="wrap-reverse")return FlexWrap::WrapReverse;
    return {};
}
std::optional<FlexAlign> alignment(Name value){
    if(value=="auto")return FlexAlign::Auto;
    if(value=="start"||value=="self-start"||value=="flex-start"||value=="left")return FlexAlign::Start;
    if(value=="end"||value=="self-end"||value=="flex-end"||value=="right")return FlexAlign::End;
    if(value=="center")return FlexAlign::Center;
    if(value=="stretch"||value=="normal")return FlexAlign::Stretch;
    if(value=="space-between")return FlexAlign::Between;
    if(value=="space-around")return FlexAlign::Around;
    if(value=="space-evenly")return FlexAlign::Evenly;
    if(value=="baseline"||value=="first baseline")return FlexAlign::Baseline;
    return {};
}
size_t words(Name value,std::array<Name,3>& tokens){
    size_t count=0;
    while(!value.empty()){
        if(count==tokens.size())return 0;
        auto end=value.find_first_of(" \t\r\n");
        tokens[count++]=value.substr(0,end);
        value=end==value.npos?Name{}:trim(value.substr(end));
    }
    return count;
}
std::optional<BoxLength> basis(Name value,int size){
    if(value=="content")return BoxLength{};
    if(value=="none")return {};
    return boxLength(value,size);
}
std::optional<BoxLength> gap(Name value,int size){
    if(value=="normal")return BoxLength{0};
    auto parsed=boxLength(value,size);
    return parsed&&parsed->unit!=SizeUnit::Auto?parsed:std::nullopt;
}
}

bool isFlexProperty(Name key){
    constexpr Name properties[]={"flex","flex-basis","flex-grow","flex-shrink","flex-flow","flex-direction",
        "flex-wrap","order","align-self","align-items","align-content","justify-content","gap","row-gap","column-gap"};
    return std::find(std::begin(properties),std::end(properties),key)!=std::end(properties);
}

bool applyFlexProperty(Item& item,const Item& parent,Name key,Name value){
    auto& flex=item.flex;
    const auto initial=FlexStyle{};
    const auto& source=value=="inherit"?parent.flex:initial;
    const bool reset=value=="inherit"||value=="initial"||value=="unset"||value=="revert";
    auto assign=[&]<class T>(T FlexStyle::*member,std::optional<T> parsed){
        if(reset){flex.*member=source.*member;return true;}
        if(!parsed)return false;
        flex.*member=*parsed;
        return true;
    };
    if(key=="flex-direction")return assign(&FlexStyle::direction,direction(value));
    if(key=="flex-wrap")return assign(&FlexStyle::wrap,wrapping(value));
    if(key=="flex-basis"){
        if(!assign(&FlexStyle::basis,basis(value,item.size)))return false;
        flex.basisContent=reset?source.basisContent:value=="content";
        return true;
    }
    if(key=="row-gap")return assign(&FlexStyle::rowGap,gap(value,item.size));
    if(key=="column-gap")return assign(&FlexStyle::colGap,gap(value,item.size));
    if(key=="order")return assign(&FlexStyle::order,number<int>(value));
    if(key=="flex-grow"||key=="flex-shrink"){
        auto factor=number<float>(value);
        if(factor&&*factor<0)factor.reset();
        return assign(key=="flex-grow"?&FlexStyle::grow:&FlexStyle::shrink,factor);
    }
    if(key=="align-items"||key=="align-self"||key=="align-content"||key=="justify-content"){
        auto member=key=="align-items"?&FlexStyle::items:key=="align-self"?&FlexStyle::self:
            key=="align-content"?&FlexStyle::content:&FlexStyle::justify;
        auto align=alignment(value);
        if(align){
            bool distribution=*align==FlexAlign::Between||*align==FlexAlign::Around||*align==FlexAlign::Evenly;
            if((distribution&&(key=="align-items"||key=="align-self"))||
               (*align==FlexAlign::Auto&&key!="align-self")||
               (*align==FlexAlign::Baseline&&key=="justify-content"))align.reset();
        }
        return assign(member,align);
    }
    std::array<Name,3> tokens{};
    const auto count=words(value,tokens);
    if(key=="gap"){
        auto row=gap(tokens[0],item.size),col=count==1?row:gap(tokens[1],item.size);
        if(!reset&&(!count||count>2||!row||!col))return false;
        flex.rowGap=reset?source.rowGap:*row;
        flex.colGap=reset?source.colGap:*col;
        return true;
    }
    if(key=="flex-flow"){
        auto dir=initial.direction;
        auto wrap=initial.wrap;
        if(!reset){
            if(!count||count>2)return false;
            bool hasDirection=false,hasWrap=false;
            for(size_t i=0;i<count;++i){
                if(auto parsed=direction(tokens[i]);parsed&&!hasDirection){dir=*parsed;hasDirection=true;}
                else if(auto parsed=wrapping(tokens[i]);parsed&&!hasWrap){wrap=*parsed;hasWrap=true;}
                else return false;
            }
        }
        flex.direction=reset?source.direction:dir;
        flex.wrap=reset?source.wrap:wrap;
        return true;
    }
    if(key!="flex")return false;
    if(reset||value=="none"||value=="auto"){
        flex.grow=reset?source.grow:value=="auto"?1.f:0.f;
        flex.shrink=reset?source.shrink:value=="none"?0.f:1.f;
        flex.basis=reset?source.basis:BoxLength{};
        flex.basisContent=reset&&source.basisContent;
        return true;
    }
    if(!count)return false;
    float factors[]={1,1};
    size_t factorCount=0;
    BoxLength size{0.f,SizeUnit::Percent};
    bool hasBasis=false,contentBasis=false;
    for(size_t i=0;i<count;++i){
        auto factor=number<float>(tokens[i]);
        if(factor&&*factor>=0&&factorCount<2&&!hasBasis)factors[factorCount++]=*factor;
        else if(auto parsed=basis(tokens[i],item.size);parsed&&!hasBasis){size=*parsed;hasBasis=true;contentBasis=tokens[i]=="content";}
        else return false;
    }
    flex.grow=factors[0];
    flex.shrink=factors[1];
    flex.basis=size;
    flex.basisContent=contentBasis;
    return true;
}
} // namespace web::markup
