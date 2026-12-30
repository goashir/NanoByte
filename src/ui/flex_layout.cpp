#include "flex_layout.h"
#include <algorithm>
#include <cmath>
#include <numeric>

namespace web {
namespace {
struct Distribution {float before=0,between=0;};

Distribution distribute(FlexAlign align,float extra,size_t count){
    if(align==FlexAlign::End)return {extra,0};
    if(align==FlexAlign::Center)return {extra*.5f,0};
    if(extra<0&&(align==FlexAlign::Around||align==FlexAlign::Evenly))return {extra*.5f,0};
    if(extra<=0||!count)return {};
    if(align==FlexAlign::Between&&count>1)return {0,extra/float(count-1)};
    if(align==FlexAlign::Around)return {extra/(2*float(count)),extra/float(count)};
    if(align==FlexAlign::Evenly){float gap=extra/float(count+1);return {gap,gap};}
    return {};
}

void sizeLine(FlexLine& line,std::vector<FlexSlot>& slots,float available,float gap){
    const size_t count=line.slots.size();
    const float gaps=count>1?gap*float(count-1):0;
    float hypothetical=gaps;
    for(auto index:line.slots){
        auto& slot=slots[index];
        slot.main=std::clamp(slot.base,slot.minimum,slot.maximum);
        hypothetical+=slot.main+slot.mainMargin.before+slot.mainMargin.after;
    }
    if(available<0){line.mainUsed=hypothetical;return;}
    const bool grow=hypothetical<available;
    std::vector<bool> frozen(count);
    std::vector<float> violations(count);
    size_t remaining=count;
    auto freeze=[&](size_t i){frozen[i]=true;--remaining;};
    float initialFree=available-gaps;
    for(size_t i=0;i<count;++i){
        auto& slot=slots[line.slots[i]];
        const float factor=grow?slot.grow:slot.shrink;
        if(!factor||(grow?slot.base>slot.main:slot.base<slot.main))freeze(i);
        initialFree-=(frozen[i]?slot.main:slot.base)+slot.mainMargin.before+slot.mainMargin.after;
    }

    // A clamped item's violation determines which items freeze this round.
    // The iteration budget bounds pathological long lines of adversarial items.
    for(unsigned iteration=0;remaining&&iteration<64;++iteration){
        float free=available-gaps,factors=0,weights=0;
        for(size_t i=0;i<count;++i){
            const auto& slot=slots[line.slots[i]];
            free-=(frozen[i]?slot.main:slot.base)+slot.mainMargin.before+slot.mainMargin.after;
            if(!frozen[i]){
                factors+=grow?slot.grow:slot.shrink;
                weights+=grow?slot.grow:slot.shrink*std::max(0.f,slot.base);
            }
        }
        if(factors<1&&std::abs(initialFree*factors)<std::abs(free))free=initialFree*factors;
        float totalViolation=0;
        for(size_t i=0;i<count;++i)if(!frozen[i]){
            auto& slot=slots[line.slots[i]];
            const float weight=grow?slot.grow:slot.shrink*std::max(0.f,slot.base);
            // Do not distribute free space in the opposite direction.
            const float change=weights>0&&(grow?free>0:free<0)?free*weight/weights:0;
            const float proposed=slot.base+change;
            slot.main=std::clamp(proposed,slot.minimum,slot.maximum);
            violations[i]=slot.main-proposed;
            totalViolation+=violations[i];
        }
        const auto before=remaining;
        for(size_t i=0;i<count;++i)if(!frozen[i]&&
           (std::abs(totalViolation)<.001f||(totalViolation>0?violations[i]>0:violations[i]<0)))freeze(i);
        if(remaining==before)break;
    }
    line.mainUsed=gaps;
    for(auto index:line.slots){
        const auto& slot=slots[index];
        line.mainUsed+=slot.main+slot.mainMargin.before+slot.mainMargin.after;
    }
}
}

FlexSlot* FlexLayout::find(size_t first){
    auto slot=std::lower_bound(slots.begin(),slots.end(),first,[](const FlexSlot& value,size_t index){
        return value.first<index;
    });
    return slot!=slots.end()&&slot->first==first?&*slot:nullptr;
}

void FlexLayout::resolveMain(){
    lines.clear();
    std::vector<size_t> visual(slots.size());
    std::iota(visual.begin(),visual.end(),size_t(0));
    std::stable_sort(visual.begin(),visual.end(),[&](size_t a,size_t b){return slots[a].order<slots[b].order;});
    for(auto index:visual){
        auto& slot=slots[index];
        float outer=std::clamp(slot.base,slot.minimum,slot.maximum)+slot.mainMargin.before+slot.mainMargin.after;
        if(lines.empty()||(wrap&&mainSize>=0&&!lines.back().slots.empty()&&
           lines.back().mainUsed+mainGap+outer>mainSize+.001f))lines.emplace_back();
        auto& line=lines.back();
        if(!line.slots.empty())line.mainUsed+=mainGap;
        line.mainUsed+=outer;
        line.slots.push_back(index);
    }
    for(auto& line:lines){
        sizeLine(line,slots,mainSize,mainGap);
        const float span=mainSize<0?line.mainUsed:mainSize;
        const float extra=span-line.mainUsed;
        unsigned autoMargins=0;
        for(auto index:line.slots)autoMargins+=slots[index].mainMargin.autoBefore+slots[index].mainMargin.autoAfter;
        const float autoSpace=autoMargins?std::max(0.f,extra)/float(autoMargins):0;
        const auto spacing=distribute(justify,autoSpace>0?0:extra,line.slots.size());
        float cursor=spacing.before;
        for(auto index:line.slots){
            auto& slot=slots[index];
            cursor+=slot.mainMargin.before+(slot.mainMargin.autoBefore?autoSpace:0);
            slot.mainPosition=reverseMain?span-cursor-slot.main:cursor;
            cursor+=slot.main+slot.mainMargin.after+(slot.mainMargin.autoAfter?autoSpace:0)+mainGap+spacing.between;
        }
    }
}

void FlexLayout::resolveCross(){
    float occupied=lines.size()>1?crossGap*float(lines.size()-1):0;
    for(auto& line:lines){
        line.cross=line.ascent=0;
        float descent=0;
        for(auto index:line.slots){
            const auto& slot=slots[index];
            line.cross=std::max(line.cross,slot.cross+slot.crossMargin.before+slot.crossMargin.after);
            if(!column&&slot.align==FlexAlign::Baseline&&!slot.crossMargin.autoBefore&&!slot.crossMargin.autoAfter){
                line.ascent=std::max(line.ascent,slot.baseline+slot.crossMargin.before);
                descent=std::max(descent,slot.cross-slot.baseline+slot.crossMargin.after);
            }
        }
        line.cross=std::max(line.cross,line.ascent+descent);
        occupied+=line.cross;
    }
    const float span=crossSize<0?std::clamp(occupied,crossMin,crossMax):crossSize;
    float extra=span-occupied;
    if(!wrap&&lines.size()==1&&crossSize>=0){
        lines.front().cross=span;
        extra=0;
    }
    const bool stretch=alignContent==FlexAlign::Stretch&&extra>0&&!lines.empty();
    const float perLine=stretch?extra/float(lines.size()):0;
    const auto spacing=distribute(alignContent,stretch?0:extra,lines.size());
    float cursor=spacing.before;
    for(auto& line:lines){
        line.cross+=perLine;
        for(auto index:line.slots){
            auto& slot=slots[index];
            const auto& margin=slot.crossMargin;
            if(slot.align==FlexAlign::Stretch&&slot.autoCross&&!margin.autoBefore&&!margin.autoAfter)
                slot.cross=std::clamp(line.cross-margin.before-margin.after,slot.minCross,slot.maxCross);
            const float room=line.cross-slot.cross-margin.before-margin.after;
            float offset=margin.before;
            if(margin.autoBefore||margin.autoAfter){
                if(margin.autoBefore&&room>0)offset+=room*(margin.autoAfter?.5f:1.f);
            }else if(slot.align==FlexAlign::Baseline&&!column&&!reverseCross)offset=line.ascent-slot.baseline;
            else offset+=distribute(slot.align,room,1).before;
            slot.crossPosition=reverseCross?span-cursor-offset-slot.cross:cursor+offset;
        }
        cursor+=line.cross+crossGap+spacing.between;
    }
    crossSize=span;
}
} // namespace web
