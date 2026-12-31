#include "document_layout.h"
#include <algorithm>
#include <limits>

namespace web {
namespace {
bool equivalentItem(const Document& oldDoc,const Item& oldItem,
                    const Document& doc,const Item& item){
    constexpr Span Item::* fields[]={
        &Item::directionName,&Item::font,&Item::fontList,&Item::link,&Item::text,&Item::marker,&Item::name,&Item::placeholder,
        &Item::optionValue,&Item::value,&Item::formAction,&Item::elementId,&Item::labelFor,
        &Item::minValue,&Item::maxValue,&Item::stepValue,&Item::image,&Item::imageAlt,
        &Item::backgroundImage,&Item::listStyleImage
    };
    Item normalized=oldItem;
    for(auto field:fields){
        if(oldDoc.read(oldItem.*field)!=doc.read(item.*field))return false;
        normalized.*field=item.*field;
    }
    constexpr Span GridStyle::* gridFields[]={&GridStyle::columns,&GridStyle::rows,&GridStyle::autoColumns,
        &GridStyle::autoRows,&GridStyle::areas,&GridStyle::area,&GridStyle::columnStart,&GridStyle::columnEnd,
        &GridStyle::rowStart,&GridStyle::rowEnd};
    for(auto field:gridFields){
        if(oldDoc.read(oldItem.grid.*field)!=doc.read(item.grid.*field))return false;
        normalized.grid.*field=item.grid.*field;
    }
    return normalized==item;
}

bool paintsBox(const Box& box,const Document& doc){
    const auto& style=*box.style;
    return style.background||style.backgroundKind!=BackgroundKind::Solid||style.backgroundImage.length||
        style.border||style.outline.style!=Outline::Style::None||style.image.length||style.imageAlt.length||style.marker.length||style.markerImage().length||
        style.control!=Control::None||style.summaryElement||style.clipsOverflow()||
        (doc.focusedNode&&doc.focusedNode==style.domNodeId);
}
} // namespace

bool Layout::independentItem(const Item& item){
    return item.position.mode==PositionMode::Static&&item.position.zAuto&&!item.flex.container&&!item.grid.container&&!item.inlineBlock&&!item.wheelScrollY()&&item.control==Control::None&&!(item.flags&(Placeholder|SelectOption))&&
        !item.detailsElement&&!item.summaryElement&&item.kind!=Kind::Image&&
        !item.image.length&&!item.imageAlt.length&&!item.backgroundImage.length&&!item.markerImage().length;
}

bool Layout::matchesSubtree(const Document& previous,const Document& doc,const LayoutBlock& block,
                            size_t index,size_t& comparisons){
    const size_t count=block.endItem-block.firstItem;
    for(size_t i=0;i<count;++i){
        --comparisons;
        const auto& item=doc.items[index+i];
        if(!independentItem(item)||
           (&previous!=&doc&&!equivalentItem(previous,previous.items[block.firstItem+i],doc,item)))
            return false;
    }
    return true;
}

void Layout::appendSubtree(const Document& previous,const Document& doc,const Layout& oldLayout,
                           size_t oldIndex,size_t index,size_t parent,float delta){
    const auto& block=oldLayout.blocks[oldIndex];
    const size_t firstBox=boxes.size(),firstLine=lines.size();
    auto remapItem=[&](const Item* item){
        return &doc.items[index+size_t(item-previous.items.data())-block.firstItem];
    };
    for(size_t i=oldIndex;i<block.endBox;++i){
        auto box=oldLayout.boxes[i];
        box.y+=delta;
        box.style=remapItem(box.style);
        boxes.push_back(box);
        auto child=oldLayout.blocks[i];
        child.parent=i==oldIndex?parent:firstBox+(child.parent-oldIndex);
        child.firstItem=index+(child.firstItem-block.firstItem);
        child.endItem=index+(child.endItem-block.firstItem);
        child.endBox=firstBox+(child.endBox-oldIndex);
        child.firstLine=firstLine+(child.firstLine-block.firstLine);
        child.endLine=firstLine+(child.endLine-block.firstLine);
        child.entryY+=delta;child.exitY+=delta;child.bottom+=delta;
        blocks.push_back(child);
    }
    for(size_t i=block.firstLine;i<block.endLine;++i){
        const auto previousLine=lines.size();
        lines.push_back(oldLayout.lines[i]);
        auto& line=lines.back();
        line.y+=delta;
        if(line.owner!=LayoutBlock::root)line.owner=firstBox+(line.owner-oldIndex);
        for(auto& run:line.runs)run.item=remapItem(run.item);
        if(previousLine&&lines[previousLine-1].y+lines[previousLine-1].height>line.y)orderedLines=false;
    }
    reusedBlocks+=block.endBox-oldIndex;
}

float Layout::damageStart(const Document& previous,const Document& current) const{
    const auto& old=*previous.layout;
    if(!paintPasses.empty()||!old.paintPasses.empty()||boxPaintOrder!=old.boxPaintOrder||linePaintOrder!=old.linePaintOrder||paper!=old.paper||previous.hasSelection||current.hasSelection||
       !previous.findQuery.empty()||!current.findQuery.empty()||
       previous.focusedControl!=current.focusedControl||previous.focusedLink!=current.focusedLink||
       previous.focusedNode!=current.focusedNode||previous.images!=current.images||
       previous.formValues!=current.formValues||previous.formSelections!=current.formSelections)
        return 0;
    if((!overflowClips.empty()||!old.overflowClips.empty())&&
       previous.domNodes!=current.domNodes)return 0;
    float first=std::numeric_limits<float>::infinity();
    for(size_t i=0;i<std::max(boxes.size(),old.boxes.size());++i){
        const Box* a=i<old.boxes.size()?&old.boxes[i]:nullptr;
        const Box* b=i<boxes.size()?&boxes[i]:nullptr;
        if((!a||!paintsBox(*a,previous))&&(!b||!paintsBox(*b,current)))continue;
        if(a&&b&&a->x==b->x&&a->y==b->y&&a->width==b->width&&a->height==b->height&&
           a->expanded==b->expanded&&a->padding==b->padding&&equivalentItem(previous,*a->style,current,*b->style))continue;
        if((a&&a->style->clipsOverflow())||(b&&b->style->clipsOverflow()))return 0;
        if(a)first=std::min(first,a->y);
        if(b)first=std::min(first,b->y);
    }
    for(size_t i=0;i<std::max(lines.size(),old.lines.size());++i){
        const Line* a=i<old.lines.size()?&old.lines[i]:nullptr;
        const Line* b=i<lines.size()?&lines[i]:nullptr;
        if(a&&b&&a->x==b->x&&a->y==b->y&&a->height==b->height&&a->layout.Get()==b->layout.Get()&&
           a->runs.size()==b->runs.size()){
            bool equal=true;
            for(size_t n=0;n<a->runs.size()&&equal;++n)
                equal=equivalentItem(previous,*a->runs[n].item,current,*b->runs[n].item);
            if(equal)continue;
        }
        if(a)first=std::min(first,a->y);
        if(b)first=std::min(first,b->y);
    }
    if(previous.meta.limited||current.meta.limited)
        first=std::min(first,std::min(old.height,height)-42.f);
    return first;
}

bool Layout::sameInput(const Document& a,const Document& b) const{
    if(a.fontRevision!=b.fontRevision)return false;
    if(a.pendingFormReflow||b.pendingFormReflow||(!overflowClips.empty()&&a.domNodes!=b.domNodes)||
       a.text!=b.text||a.items!=b.items||a.formValues!=b.formValues||a.formSelections!=b.formSelections||
       a.meta.limited!=b.meta.limited||a.focusedControl!=b.focusedControl||a.focusedLink!=b.focusedLink||
       a.focusedNode!=b.focusedNode||a.hasSelection!=b.hasSelection||a.selectionAnchor.item!=b.selectionAnchor.item||
       a.selectionAnchor.offset!=b.selectionAnchor.offset||a.selectionFocus.item!=b.selectionFocus.item||
       a.selectionFocus.offset!=b.selectionFocus.offset||a.findQuery!=b.findQuery||a.findActive!=b.findActive||
       a.images.size()!=b.images.size())return false;
    for(const auto& [url,image]:a.images){
        auto other=b.images.find(url);
        if(other==b.images.end()||other->second!=image)return false;
    }
    return true;
}

std::shared_ptr<Layout> Layout::rebindItems(const Document& previous,const Document& current) const{
    if(previous.items.size()!=current.items.size())return {};
    auto copy=std::make_shared<Layout>(*this);
    bool valid=true;
    auto rebind=[&](const Item* item)->const Item*{
        if(!item)return nullptr;
        if(previous.items.empty()){valid=false;return nullptr;}
        const auto begin=reinterpret_cast<std::uintptr_t>(previous.items.data());
        const auto address=reinterpret_cast<std::uintptr_t>(item);
        const auto offset=address-begin;
        const auto bytes=previous.items.size()*sizeof(Item);
        if(address<begin||offset>=bytes||offset%sizeof(Item)){valid=false;return nullptr;}
        const auto index=size_t(offset/sizeof(Item));
        if(index>=current.items.size()){valid=false;return nullptr;}
        return &current.items[index];
    };
    for(auto& box:copy->boxes)box.style=rebind(box.style);
    for(auto& line:copy->lines)for(auto& run:line.runs)run.item=rebind(run.item);
    return valid?copy:std::shared_ptr<Layout>{};
}

} // namespace web
