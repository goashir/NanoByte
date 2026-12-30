#include "css_rules.h"
#include "css_values.h"
#include <algorithm>
#include <charconv>

namespace web::markup {
namespace {
constexpr Name insetNames[]={"top","right","bottom","left","inset","inset-block","inset-inline",
    "inset-block-start","inset-block-end","inset-inline-start","inset-inline-end"};
}

bool isPositionProperty(Name key){
    return key=="position"||key=="z-index"||std::find(std::begin(insetNames),std::end(insetNames),key)!=std::end(insetNames);
}

bool applyPositionProperty(Item& item,const Item& parent,Name key,Name value){
    auto& style=item.position;
    const bool inherit=value=="inherit";
    const bool reset=inherit||value=="unset"||value=="revert"||value=="initial";
    const PositionStyle initial;
    const auto& fallback=inherit?parent.position:initial;
    if(key=="position"){
        if(reset)style.mode=fallback.mode;
        else if(value=="static")style.mode=PositionMode::Static;
        else if(value=="relative")style.mode=PositionMode::Relative;
        else if(value=="absolute")style.mode=PositionMode::Absolute;
        else if(value=="fixed")style.mode=PositionMode::Fixed;
        else if(value=="sticky")style.mode=PositionMode::Sticky;
        else return false;
        return true;
    }
    if(key=="z-index"){
        if(reset||value=="auto"){
            style.z=fallback.z;
            style.zAuto=fallback.zAuto;
            return true;
        }
        if(value.starts_with('+'))value.remove_prefix(1);
        if(value.empty())return false;
        int index=0;
        auto [end,error]=std::from_chars(value.data(),value.data()+value.size(),index);
        if(error!=std::errc{}||end!=value.data()+value.size())return false;
        style.z=std::clamp(index,-1000000,1000000);
        style.zAuto=false;
        return true;
    }
    auto found=std::find(std::begin(insetNames),std::end(insetNames),key);
    if(found==std::end(insetNames))return false;
    const size_t property=size_t(found-std::begin(insetNames));
    const size_t inlineStart=item.flags&Rtl?1:3,inlineEnd=4-inlineStart;
    const std::array<size_t,11> sides{0,1,2,3,0,0,inlineStart,0,2,inlineStart,inlineEnd};
    const size_t limit=property==4?4:property==5||property==6?2:1;
    std::array<BoxLength,4> lengths{};
    size_t count=0;
    if(!reset){
        while(!value.empty()){
            if(count==limit)return false;
            const auto end=value.find_first_of(" \t\r\n");
            const auto part=value.substr(0,end);
            if(part=="none"||part=="inherit"||part=="initial"||part=="unset"||part=="revert")return false;
            auto length=boxLength(part,item.size,true);
            if(!length)return false;
            lengths[count++]=*length;
            value=end==value.npos?Name{}:trim(value.substr(end));
        }
        if(!count)return false;
    }
    auto put=[&](size_t side,size_t source){style.inset[side]=reset?fallback.inset[side]:lengths[source];};
    if(property==4){
        put(0,0);put(1,count>1?1:0);put(2,count>2?2:0);put(3,count>3?3:count>1?1:0);
    }else if(property==5||property==6){
        put(sides[property],0);put(property==5?2:inlineEnd,count>1?1:0);
    }else put(sides[property],0);
    return true;
}
} // namespace web::markup
