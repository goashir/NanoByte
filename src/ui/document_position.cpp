#include "document_layout.h"
#include <algorithm>
#include <cmath>
#include <limits>

namespace web {
std::optional<float> positionInset(BoxLength length,float basis,float viewportWidth,float viewportHeight){
    float value=length.value;
    switch(length.unit){
    case SizeUnit::Auto:return {};
    case SizeUnit::Pixels:break;
    case SizeUnit::Percent:if(basis<0)return {};value*=basis*.01f;break;
    case SizeUnit::ViewWidth:value*=viewportWidth*.01f;break;
    case SizeUnit::ViewHeight:value*=viewportHeight*.01f;break;
    case SizeUnit::Calculated:
        if(basis<0&&length.percent!=0)return {};
        value+=(length.percent*std::max(0.f,basis)+length.vw*viewportWidth+length.vh*viewportHeight)*.01f;
        break;
    }
    return std::clamp(value,-8192.f,8192.f);
}

void Layout::finishPositioning(float flowBottom){
    using Block=LayoutBlock;
    std::unordered_map<DomNodeId,unsigned> occurrences;
    std::vector<float> bottoms(boxes.size());
    for(size_t i=0;i<boxes.size();++i){
        auto id=boxes[i].style->domNodeId;
        if(id)blocks[i].identity=(std::uint64_t(id)<<32)|++occurrences[id];
        bottoms[i]=boxes[i].y+boxes[i].height;
    }
    for(const auto& line:lines)if(line.owner!=Block::root)
        bottoms[line.owner]=std::max(bottoms[line.owner],line.y+line.height);
    for(size_t i=boxes.size();i-->0;){
        const auto& box=boxes[i];
        const float edge=box.y+box.height-box.style->border;
        if(box.style->overflowWheel&&bottoms[i]>edge+.5f)
            scrollContainers.push_back({i,bottoms[i]-edge});
        const auto parent=blocks[i].parent;
        if(parent!=Block::root&&box.style->position.mode!=PositionMode::Fixed)
            bottoms[parent]=std::max(bottoms[parent],box.style->overflowClip?box.y+box.height:bottoms[i]);
    }
    if(!scrollContainers.empty())containerOffsets.resize(boxes.size());
    const bool hasPosition=!scrollContainers.empty()||std::any_of(boxes.begin(),boxes.end(),[](const Box& box){
        return box.style->position.mode!=PositionMode::Static;
    });
    if(hasPosition){
        positioned.resize(boxes.size());
        for(size_t i=0;i<boxes.size();++i){
            auto& entry=positioned[i];
            const auto& box=boxes[i];
            const auto parent=blocks[i].parent;
            entry.origin={box.x,box.y};
            if(parent!=Block::root){
                const auto& owner=positioned[parent];
                entry.containing=boxes[parent].style->position.mode==PositionMode::Static?owner.containing:parent;
                entry.fixed=owner.fixed;
                entry.clipped=owner.clipped||boxes[parent].style->overflowClip;
                entry.localScroll=owner.localScroll||boxes[parent].style->overflowScrollContainer;
            }
            const auto& style=box.style->position;
            if(style.mode==PositionMode::Fixed){
                entry.fixed=true;
                entry.clipped=false;
                entry.localScroll=false;
                if(box.style->domNodeId)fixedNodes.emplace(box.style->domNodeId,i);
            }
            scrollPositioned|=style.mode==PositionMode::Fixed||
                (style.mode==PositionMode::Sticky&&!entry.localScroll&&
                 std::any_of(style.inset.begin(),style.inset.end(),[](BoxLength in){return in.unit!=SizeUnit::Auto;}));
        }
        lineOrigins.reserve(lines.size());
        for(const auto& line:lines)lineOrigins.push_back({line.x,line.y});
        syncPosition(0);
        height=std::max(0.f,flowBottom);
        for(size_t i=0;i<boxes.size();++i){
            const auto& box=boxes[i];
            const auto& entry=positioned[i];
            if(entry.fixed||entry.clipped)continue;
            const float top=box.style->position.mode==PositionMode::Sticky?entry.origin.y:box.y;
            height=std::max(height,top+box.height);
        }
        for(size_t i=0;i<lines.size();++i){
            const auto& line=lines[i];
            if(line.owner==Block::root||(!positioned[line.owner].fixed&&!positioned[line.owner].clipped))
                height=std::max(height,line.y+line.height);
        }
    }
    buildPaintPasses();
}

void Layout::syncPosition(float scrollY){
    using Block=LayoutBlock;
    if(positioned.empty())return;
    // Static geometry needs only the initial placement.
    if(positionScroll==scrollY||(positionScroll>=0&&!scrollPositioned))return;
    positionScroll=scrollY;
    for(size_t i=0;i<boxes.size();++i){
        auto& entry=positioned[i];
        auto& box=boxes[i];
        const auto& style=box.style->position;
        const auto parent=blocks[i].parent;
        entry.shift=parent==Block::root?FragmentOrigin{}:positioned[parent].shift;
        if(parent!=Block::root&&!containerOffsets.empty())entry.shift.y-=containerOffsets[parent];
        box.x=entry.origin.x+entry.shift.x;
        box.y=entry.origin.y+entry.shift.y;
        if(style.mode==PositionMode::Static)continue;
        const bool fixed=style.mode==PositionMode::Fixed;
        const bool detached=style.outOfFlow();
        const auto reference=fixed?Block::root:detached?entry.containing:parent;
        const Box* area=reference==Block::root?nullptr:&boxes[reference];
        const float border=area?float(area->style->border):0;
        const float insetX=area&&!detached?area->padding[3]:0;
        const float insetY=area&&!detached?area->padding[0]:0;
        const float cbLeft=area?area->x+border+insetX:0;
        const float cbTop=area?area->y+border+insetY:fixed?scrollY:0;
        const float cbWidth=area?std::max(0.f,area->width-2*border-
            (!detached?area->padding[1]+area->padding[3]:0)):width;
        const float cbHeight=area?std::max(0.f,area->height-2*border-
            (!detached?area->padding[0]+area->padding[2]:0)):viewportHeight;
        const bool sticky=style.mode==PositionMode::Sticky;
        auto resolve=[&](size_t side){return positionInset(style.inset[side],
            side%2?(sticky?width:cbWidth):(sticky?viewportHeight:cbHeight),width,viewportHeight);};
        const auto top=resolve(0),right=resolve(1),bottom=resolve(2),left=resolve(3);
        const bool rtl=area?bool(area->style->flags&Rtl):bool(box.style->flags&Rtl);
        if(detached){
            // An auto-height containing block may only have its final size after layout.
            if(top&&bottom&&!box.style->image.length&&!box.style->imageAlt.length&&
               box.style->height.unit==SizeUnit::Auto){
                const float edges=2*box.style->border+box.padding[0]+box.padding[2];
                const auto bound=[&](BoxLength length,float fallback){
                    auto value=positionInset(length,cbHeight,width,viewportHeight);
                    if(!value)return fallback;
                    return std::max(edges,*value+(box.style->flags&BorderBox?0:edges));
                };
                const float minHeight=bound(box.style->minHeight,edges);
                const float maxHeight=std::max(minHeight,bound(box.style->maxHeight,1e9f));
                box.height=std::clamp(cbHeight-*top-*bottom-box.margin[0]-box.margin[2],minHeight,maxHeight);
            }
            if(fixed){
                box.x=entry.origin.x;
                box.y=entry.origin.y+scrollY;
            }
            if(left&&right&&box.width+box.margin[1]+box.margin[3]<cbWidth-*left-*right){
                const bool autoLeft=box.style->flags&AutoLeft,autoRight=box.style->flags&AutoRight;
                const float space=cbWidth-*left-*right-box.width-box.margin[1]-box.margin[3];
                if(autoLeft||autoRight)box.x=cbLeft+*left+box.margin[3]+(autoLeft?space*(autoRight?.5f:1.f):0);
                else if(rtl)box.x=cbLeft+cbWidth-*right-box.width-box.margin[1];
                else box.x=cbLeft+*left+box.margin[3];
            }else if(left&&(!right||!rtl))box.x=cbLeft+*left+box.margin[3];
            else if(right)box.x=cbLeft+cbWidth-*right-box.width-box.margin[1];
            if(top)box.y=cbTop+*top+box.margin[0];
            else if(bottom)box.y=cbTop+cbHeight-*bottom-box.height-box.margin[2];
            if(top&&bottom&&box.style->margin[0].unit==SizeUnit::Auto){
                float extra=std::max(0.f,cbHeight-*top-*bottom-box.height-box.margin[2]);
                box.y+=extra*(box.style->margin[2].unit==SizeUnit::Auto?.5f:1.f);
            }
        }else if(sticky&&!entry.localScroll){
            auto stick=[](float origin,float extent,float viewStart,float viewSize,float start,float end,
                          bool hasStart,bool hasEnd,float areaStart,float areaSize){
                if(!hasStart&&!hasEnd)return origin;
                const float minView=viewStart+start;
                const float maxView=viewStart+viewSize-end-extent;
                float target=origin;
                if(hasStart)target=std::max(target,minView);
                if(hasEnd)target=std::min(target,hasStart?std::max(minView,maxView):maxView);
                const float areaEnd=std::max(areaStart,areaStart+areaSize-extent);
                return std::clamp(target,std::min(origin,areaStart),std::max(origin,areaEnd));
            };
            const float limitY=area?cbHeight:std::max(height,viewportHeight);
            box.x=stick(box.x,box.width,0,width,left.value_or(0),right.value_or(0),bool(left),bool(right),cbLeft,cbWidth);
            box.y=stick(box.y,box.height,scrollY,viewportHeight,top.value_or(0),bottom.value_or(0),
                bool(top),bool(bottom),area?cbTop+box.margin[0]:cbTop,limitY-box.margin[0]-box.margin[2]);
        }else if(style.mode==PositionMode::Relative){
            box.x+=left&&(!right||!rtl)?*left:-right.value_or(0);
            box.y+=top?*top:-bottom.value_or(0);
        }
        entry.shift={box.x-entry.origin.x,box.y-entry.origin.y};
    }
    orderedLines=true;
    float last=-std::numeric_limits<float>::infinity();
    for(size_t i=0;i<lines.size();++i){
        auto& line=lines[i];
        auto shift=line.owner==Block::root?FragmentOrigin{}:positioned[line.owner].shift;
        if(line.owner!=Block::root&&!containerOffsets.empty())shift.y-=containerOffsets[line.owner];
        line.x=lineOrigins[i].x+shift.x;
        line.y=lineOrigins[i].y+shift.y;
        if(last>line.y)orderedLines=false;
        last=line.y+line.height;
    }
    indexOverflowClips();
}
bool Layout::scrollContainerAt(const Document& doc,float x,float y,float delta){
    for(auto& scroll:scrollContainers){
        const auto& box=boxes[scroll.box];
        if(x<box.x||x>=box.x+box.width||y<box.y||y>=box.y+box.height||
           !pointVisible(doc,box.style->domNodeId,x,y,true))continue;
        const float next=std::clamp(scroll.offset+delta,0.f,scroll.limit);
        if(next==scroll.offset)continue;
        scroll.offset=containerOffsets[scroll.box]=next;
        const float pageScroll=std::max(0.f,positionScroll);
        positionScroll=-1;
        syncPosition(pageScroll);
        return true;
    }
    return false;
}

void Layout::inheritScroll(const Layout& previous){
    if(scrollContainers.empty()||previous.scrollContainers.empty())return;
    std::unordered_map<std::uint64_t,float> saved;
    for(const auto& scroll:previous.scrollContainers)
        if(auto id=previous.blocks[scroll.box].identity;id&&scroll.offset>0)saved.emplace(id,scroll.offset);
    if(saved.empty())return;
    for(auto& scroll:scrollContainers)
        if(auto found=saved.find(blocks[scroll.box].identity);found!=saved.end())
            containerOffsets[scroll.box]=scroll.offset=std::min(found->second,scroll.limit);
    positionScroll=-1;
    syncPosition(0);
}
} // namespace web
