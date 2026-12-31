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
    const bool horizontal=std::any_of(boxes.begin(),boxes.end(),[](const Box& box){
        return box.style->overflowX>=OverflowMode::Auto;
    });
    struct HorizontalExtent {float left,right;};
    std::vector<HorizontalExtent> horizontalExtents(horizontal?boxes.size():0);
    for(size_t i=0;i<boxes.size();++i){
        auto id=boxes[i].style->domNodeId;
        if(id)blocks[i].identity=(std::uint64_t(id)<<32)|++occurrences[id];
        bottoms[i]=boxes[i].y+boxes[i].height-boxes[i].style->border;
        if(horizontal){
            const auto& box=boxes[i];
            const float border=float(box.style->border);
            horizontalExtents[i]={box.x+border,box.x+box.width-border};
        }
    }
    for(const auto& line:lines)if(line.owner!=Block::root){
        bottoms[line.owner]=std::max(bottoms[line.owner],line.y+line.height);
        if(horizontal){
            DWRITE_TEXT_METRICS metrics{};
            if(SUCCEEDED(line.layout->GetMetrics(&metrics))){
                auto& extent=horizontalExtents[line.owner];
                extent.left=std::min(extent.left,line.x+metrics.left);
                extent.right=std::max(extent.right,line.x+metrics.left+metrics.widthIncludingTrailingWhitespace);
            }
        }
    }
    for(size_t i=boxes.size();i-->0;){
        const auto& box=boxes[i];
        const float edge=box.y+box.height-box.style->border;
        const float maxY=box.style->scrollContainerY()?std::max(0.f,bottoms[i]-edge):0.f;
        float minX=0,maxX=0;
        if(horizontal&&box.style->overflowX>=OverflowMode::Auto){
            const auto& extent=horizontalExtents[i];
            const float border=float(box.style->border);
            if(box.style->flags&Rtl)minX=std::min(0.f,extent.left-(box.x+border));
            else maxX=std::max(0.f,extent.right-(box.x+box.width-border));
        }
        const bool containsX=box.style->overflowX>=OverflowMode::Hidden&&box.style->overscrollX!=OverscrollBehavior::Auto;
        const bool containsY=box.style->scrollContainerY()&&box.style->overscrollY!=OverscrollBehavior::Auto;
        if(minX<-.5f||maxX>.5f||maxY>.5f||containsX||containsY||
           box.style->overflowX==OverflowMode::Scroll||box.style->overflowY==OverflowMode::Scroll)
            scrollContainers.push_back({i,minX,maxX,maxY,{}});
        const auto parent=blocks[i].parent;
        if(parent!=Block::root&&box.style->position.mode!=PositionMode::Fixed){
            bottoms[parent]=std::max(bottoms[parent],box.style->clipsY()?box.y+box.height:std::max(box.y+box.height,bottoms[i]));
            if(horizontal){
                auto& outer=horizontalExtents[parent];
                const auto& inner=horizontalExtents[i];
                outer.left=std::min(outer.left,box.style->clipsX()?box.x:std::min(box.x,inner.left));
                const float right=box.x+box.width;
                outer.right=std::max(outer.right,box.style->clipsX()?right:std::max(right,inner.right));
            }
        }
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
                entry.clipped=owner.clipped||boxes[parent].style->clipsY();
                entry.localScroll=owner.localScroll||boxes[parent].style->scrollContainerY();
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
    indexCollapsedTables();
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
        if(parent!=Block::root&&!containerOffsets.empty()){
            entry.shift.x-=containerOffsets[parent].x;
            entry.shift.y-=containerOffsets[parent].y;
        }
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
        if(line.owner!=Block::root&&!containerOffsets.empty()){
            shift.x-=containerOffsets[line.owner].x;
            shift.y-=containerOffsets[line.owner].y;
        }
        line.x=lineOrigins[i].x+shift.x;
        line.y=lineOrigins[i].y+shift.y;
        if(last>line.y)orderedLines=false;
        last=line.y+line.height;
    }
    indexOverflowClips();
}
std::optional<Layout::ScrollbarGeometry> Layout::scrollbarGeometry(const ScrollContainer& scroll,bool horizontal) const{
    const auto& box=boxes[scroll.box];
    const auto& style=*box.style;
    if(!style.visible||style.scrollbarWidth==ScrollbarWidth::None)return {};
    const float horizontalRange=scroll.maxX-scroll.minX;
    const bool showX=horizontalRange>.5f||style.overflowX==OverflowMode::Scroll;
    const bool showY=style.wheelScrollY()&&(scroll.maxY>.5f||style.overflowY==OverflowMode::Scroll);
    if(horizontal?!showX:!showY)return {};
    const float thickness=style.scrollbarWidth==ScrollbarWidth::Thin?5.f:9.f;
    const float border=float(style.border);
    const auto area=D2D1::RectF(box.x+border,box.y+border,box.x+box.width-border,box.y+box.height-border);
    const bool rtl=style.flags&Rtl;
    D2D1_RECT_F track{};
    if(horizontal){
        if(area.bottom-area.top<thickness)return {};
        track=D2D1::RectF(area.left+(showY&&rtl?thickness:0.f),area.bottom-thickness,
                          area.right-(showY&&!rtl?thickness:0.f),area.bottom);
    }else{
        if(area.right-area.left<thickness)return {};
        const float left=rtl?area.left:area.right-thickness;
        track=D2D1::RectF(left,area.top,left+thickness,area.bottom-(showX?thickness:0.f));
    }
    return makeScrollbar(track,horizontal,horizontal?horizontalRange:scroll.maxY,
                         horizontal?scroll.offset.x-scroll.minX:scroll.offset.y);
}

std::optional<Layout::ScrollbarGeometry> Layout::makeScrollbar(D2D1_RECT_F track,bool horizontal,float range,float offset){
    const float length=horizontal?track.right-track.left:track.bottom-track.top;
    if(length<=0)return {};
    const float thumbLength=std::clamp(length*length/(length+range),std::min(16.f,length),length);
    const float travel=length-thumbLength;
    const float start=range>0?travel*std::clamp(offset/range,0.f,1.f):0.f;
    const auto thumb=horizontal?D2D1::RectF(track.left+start,track.top+1,track.left+start+thumbLength,track.bottom-1):
        D2D1::RectF(track.left+1,track.top+start,track.right-1,track.top+start+thumbLength);
    return ScrollbarGeometry{track,thumb,travel};
}

std::optional<Layout::ViewportScrollbar> Layout::viewportScrollbar(const Document& doc,float offset) const{
    const float range=std::max(0.f,height-viewportHeight);
    if(range<=.5f)return {};
    const auto* root=doc.rootElement();
    if(root&&root->scrollbarWidth==ScrollbarWidth::None)return {};
    const float thickness=root&&root->scrollbarWidth==ScrollbarWidth::Thin?5.f:9.f;
    if(width<thickness)return {};
    const float left=root&&(root->flags&Rtl)?0.f:width-thickness;
    const auto bar=makeScrollbar(D2D1::RectF(left,offset,left+thickness,offset+viewportHeight),false,range,offset);
    if(!bar)return {};
    const bool custom=root&&root->customScrollbarColors;
    return ViewportScrollbar{*bar,custom?root->scrollbarTrack:0x305b5964u,custom?root->scrollbarThumb:0xb0807b8bu};
}

std::optional<Layout::ScrollbarDrag> Layout::scrollbarAt(const Document& doc,float x,float y) const{
    const auto hit=topHit(doc,x,y);
    auto test=[&](size_t index)->std::optional<ScrollbarDrag>{
        const auto& scroll=scrollContainers[index];
        const auto& item=*boxes[scroll.box].style;
        if(!item.pointerTarget()||!acceptsHit(doc,hit,item)||
           !pointVisible(doc,item.domNodeId,x,y,false))return {};
        for(bool horizontal:{true,false}){
            const auto bar=scrollbarGeometry(scroll,horizontal);
            if(!bar||bar->travel<=0||x<bar->track.left||x>=bar->track.right||
               y<bar->track.top||y>=bar->track.bottom)continue;
            const float cursor=horizontal?x:y;
            const float first=horizontal?bar->thumb.left:bar->thumb.top;
            const float last=horizontal?bar->thumb.right:bar->thumb.bottom;
            const float anchor=cursor>=first&&cursor<last?cursor-first:(last-first)*.5f;
            return ScrollbarDrag{index,horizontal,anchor};
        }
        return {};
    };
    if(paintPasses.empty()){
        for(size_t i=0;i<scrollContainers.size();++i)
            if(auto drag=test(i))return drag;
    }else{
        for(auto pass=paintPasses.rbegin();pass!=paintPasses.rend();++pass){
            if(pass->kind!=PaintPass::Kind::Scrollbars)continue;
            for(auto index=pass->boxes.rbegin();index!=pass->boxes.rend();++index)
                if(auto drag=test(*index))return drag;
        }
    }
    return {};
}

bool Layout::setContainerOffset(ScrollContainer& scroll,bool horizontal,float offset){
    float& axis=horizontal?scroll.offset.x:scroll.offset.y;
    const float next=horizontal?std::clamp(offset,scroll.minX,scroll.maxX):std::clamp(offset,0.f,scroll.maxY);
    if(next==axis)return false;
    axis=next;
    containerOffsets[scroll.box]=scroll.offset;
    const float pageScroll=std::max(0.f,positionScroll);
    positionScroll=-1;
    syncPosition(pageScroll);
    return true;
}

bool Layout::dragScrollbar(const ScrollbarDrag& drag,float x,float y){
    if(drag.container>=scrollContainers.size())return false;
    auto& scroll=scrollContainers[drag.container];
    const auto bar=scrollbarGeometry(scroll,drag.horizontal);
    if(!bar||bar->travel<=0)return false;
    const float fraction=std::clamp(((drag.horizontal?x-bar->track.left:y-bar->track.top)-drag.anchor)/bar->travel,0.f,1.f);
    const float offset=drag.horizontal?std::lerp(scroll.minX,scroll.maxX,fraction):fraction*scroll.maxY;
    return setContainerOffset(scroll,drag.horizontal,offset);
}

Layout::WheelResult Layout::scrollContainerAt(const Document& doc,float x,float y,float delta,bool horizontal){
    if(delta==0)return WheelResult::Unhandled;
    bool started=false;
    auto ancestor=LayoutBlock::root;
    for(auto& scroll:scrollContainers){
        if(started){
            while(ancestor!=LayoutBlock::root&&ancestor>scroll.box)ancestor=blocks[ancestor].parent;
            if(ancestor==LayoutBlock::root)break;
            if(ancestor!=scroll.box)continue;
        }
        const auto& box=boxes[scroll.box];
        if(x<box.x||x>=box.x+box.width||y<box.y||y>=box.y+box.height||
           !pointVisible(doc,box.style->domNodeId,x,y,true))continue;
        const auto& style=*box.style;
        const auto overflow=horizontal?style.overflowX:style.overflowY;
        const auto behavior=horizontal?style.overscrollX:style.overscrollY;
        if(overflow<OverflowMode::Hidden)continue;
        started=true;
        ancestor=blocks[scroll.box].parent;
        const float offset=(horizontal?scroll.offset.x:scroll.offset.y)+delta;
        if(overflow>=OverflowMode::Auto&&setContainerOffset(scroll,horizontal,offset))return WheelResult::Scrolled;
        if(behavior!=OverscrollBehavior::Auto)return WheelResult::Contained;
    }
    return WheelResult::Unhandled;
}

std::optional<float> Layout::scrollToFragment(const Document& doc,const Item& item){
    using Block=LayoutBlock;
    syncPosition(0);
    const Box* destinationBox=nullptr;
    const Line* destinationLine=nullptr;
    float lineOffset=0;
    float earliest=std::numeric_limits<float>::infinity();
    size_t ancestor=Block::root;
    for(size_t i=0;i<boxes.size();++i){
        if(boxes[i].style!=&item||boxes[i].y>=earliest)continue;
        destinationBox=&boxes[i];
        earliest=destinationBox->y;
        ancestor=blocks[i].parent;
    }
    if(!destinationBox){
        for(const auto& line:lines)for(const auto& run:line.runs){
            if(run.item!=&item)continue;
            DWRITE_HIT_TEST_METRICS metrics{};
            FLOAT x=0,y=0;
            if(FAILED(line.layout->HitTestTextPosition(run.range.startPosition,FALSE,&x,&y,&metrics)))continue;
            if(line.y+y>=earliest)continue;
            destinationLine=&line;
            lineOffset=y;
            earliest=line.y+y;
            ancestor=line.owner;
        }
    }
    if(!destinationBox&&!destinationLine)return {};
    const auto destinationTop=[&]{return destinationBox?destinationBox->y:destinationLine->y+lineOffset;};
    const auto resolveSpacing=[&](BoxLength spacing,float basis){
        return positionInset(spacing,basis,width,viewportHeight).value_or(0.f);
    };
    const float margin=resolveSpacing(item.scrollMarginTop,viewportHeight);
    const auto owner=destinationBox?size_t(destinationBox-boxes.data()):destinationLine->owner;
    if(owner!=Block::root&&!positioned.empty()&&positioned[owner].fixed)return {};
    for(unsigned depth=0;ancestor!=Block::root&&depth<=domDepthLimit;++depth){
        const auto container=std::lower_bound(scrollContainers.begin(),scrollContainers.end(),ancestor,
            [](const ScrollContainer& scroll,size_t index){return scroll.box>index;});
        if(container!=scrollContainers.end()&&container->box==ancestor&&container->maxY>0){
            const auto& box=boxes[ancestor];
            const float edge=box.style->border;
            const float padding=std::max(0.f,resolveSpacing(box.style->scrollPaddingTop,std::max(0.f,box.height-2*edge)));
            const float target=destinationTop()-box.y-edge-padding-margin;
            setContainerOffset(*container,false,container->offset.y+target);
        }
        ancestor=blocks[ancestor].parent;
    }
    float top=destinationTop();
    if(const auto clip=clipBounds(doc,item.domNodeId,false))
        top=std::clamp(top,clip->top,clip->bottom);
    const auto* root=doc.rootElement();
    const float padding=root?std::max(0.f,resolveSpacing(root->scrollPaddingTop,viewportHeight)):0.f;
    return top-padding-margin;
}

void Layout::inheritScroll(const Layout& previous){
    if(scrollContainers.empty()||previous.scrollContainers.empty())return;
    std::unordered_map<std::uint64_t,FragmentOrigin> saved;
    for(const auto& scroll:previous.scrollContainers)
        if(auto id=previous.blocks[scroll.box].identity;id&&(scroll.offset.x!=0||scroll.offset.y!=0))saved.emplace(id,scroll.offset);
    if(saved.empty())return;
    for(auto& scroll:scrollContainers)
        if(auto found=saved.find(blocks[scroll.box].identity);found!=saved.end())
            containerOffsets[scroll.box]=scroll.offset={
                std::clamp(found->second.x,scroll.minX,scroll.maxX),
                std::clamp(found->second.y,0.f,scroll.maxY)};
    positionScroll=-1;
    syncPosition(0);
}
} // namespace web
