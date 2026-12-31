#include "document_layout.h"
#include <algorithm>
#include <numeric>

namespace web {
void Layout::indexCollapsedTables(){
    if(std::none_of(boxes.begin(),boxes.end(),[](const Box& box){
        return (box.style->flags&Table)&&box.style->collapseTableBorders;
    }))return;
    constexpr auto none=LayoutBlock::root;
    std::vector<size_t> owner(boxes.size(),none);
    collapsedCellBorders.resize(boxes.size());
    for(size_t i=0;i<boxes.size();++i){
        const auto& item=*boxes[i].style;
        const auto parent=blocks[i].parent;
        if(item.flags&Table){
            if(item.collapseTableBorders){
                owner[i]=collapsedTables.size();
                collapsedTables.push_back({i,{}});
            }
            continue;
        }
        if(parent==none||item.opacity<1||item.position.mode!=PositionMode::Static||!item.position.zAuto)continue;
        owner[i]=owner[parent];
        if(owner[i]==none||!(item.flags&TableCell)||!(boxes[parent].style->flags&TableRow))continue;
        collapsedCellBorders[i]=true;
        if(item.border>0)collapsedTables[owner[i]].cells.push_back(i);
    }
}

void Layout::buildPaintPasses(){
    if(std::none_of(boxes.begin(),boxes.end(),[](const Box& box){
        const auto& style=box.style->position;
        return style.mode!=PositionMode::Static||!style.zAuto||box.style->opacity<1;
    }))return;
    using Block=LayoutBlock;
    struct Layer {
        size_t root=Block::root;
        size_t rank=0;
        int z=0;
        PaintPass normal;
        std::vector<size_t> children;
        std::vector<size_t> scrollbars,tableBorders;
    };
    std::vector<Layer> layers(1);
    std::vector<size_t> owners(boxes.size()),contexts(boxes.size()),rank(boxes.size());
    std::iota(rank.begin(),rank.end(),0);
    for(size_t i=0;i<boxPaintOrder.size();++i)rank[boxPaintOrder[i]]=i;
    for(size_t i=0;i<boxes.size();++i){
        const auto parent=blocks[i].parent;
        const auto inherited=parent==Block::root?0:owners[parent];
        const auto context=parent==Block::root?0:contexts[parent];
        const auto& style=boxes[i].style->position;
        const bool positionedBox=style.mode!=PositionMode::Static;
        const bool flexItem=parent!=Block::root&&(boxes[parent].style->flex.container||boxes[parent].style->grid.container);
        const bool explicitZ=!style.zAuto&&(positionedBox||flexItem);
        const bool ownContext=boxes[i].style->opacity<1||explicitZ||style.mode==PositionMode::Fixed||style.mode==PositionMode::Sticky;
        if(!positionedBox&&!ownContext){
            owners[i]=inherited;
            contexts[i]=context;
            continue;
        }
        const size_t id=layers.size();
        layers.push_back({i,rank[i],explicitZ?style.z:0,{},{},{},{}});
        layers[context].children.push_back(id);
        owners[i]=id;
        contexts[i]=ownContext?id:context;
    }
    if(layers.size()==1)return;
    for(size_t order=0;order<boxes.size();++order){
        auto index=boxPaintOrder.empty()?order:boxPaintOrder[order];
        auto& layer=layers[owners[index]];
        if(layer.root!=index)layer.normal.boxes.push_back(index);
    }
    for(size_t order=0;order<lines.size();++order){
        auto index=linePaintOrder.empty()?order:linePaintOrder[order];
        const auto owner=lines[index].owner;
        layers[owner==Block::root?0:owners[owner]].normal.lines.push_back(index);
    }
    for(size_t i=0;i<collapsedTables.size();++i){
        const auto& table=collapsedTables[i];
        if(!table.cells.empty())layers[owners[table.box]].tableBorders.push_back(i);
    }
    for(size_t i=scrollContainers.size();i-->0;)layers[owners[scrollContainers[i].box]].scrollbars.push_back(i);
    for(auto& layer:layers)std::stable_sort(layer.children.begin(),layer.children.end(),[&](size_t a,size_t b){
        const auto& x=layers[a];const auto& y=layers[b];
        return x.z!=y.z?x.z<y.z:x.rank<y.rank;
    });
    auto emit=[&](auto&& self,size_t id)->void{
        auto& layer=layers[id];
        const float opacity=layer.root==Block::root?1:boxes[layer.root].style->opacity;
        if(opacity<1)paintPasses.push_back({{},{},PaintPass::Kind::PushOpacity,opacity});
        if(layer.root!=Block::root)paintPasses.push_back({{layer.root},{}});
        auto child=layer.children.begin();
        for(;child!=layer.children.end()&&layers[*child].z<0;++child)self(self,*child);
        if(!layer.normal.boxes.empty()||!layer.normal.lines.empty())paintPasses.push_back(std::move(layer.normal));
        if(!layer.tableBorders.empty())
            paintPasses.push_back({std::move(layer.tableBorders),{},PaintPass::Kind::TableBorders});
        for(;child!=layer.children.end();++child)self(self,*child);
        if(!layer.scrollbars.empty())
            paintPasses.push_back({std::move(layer.scrollbars),{},PaintPass::Kind::Scrollbars});
        if(opacity<1)paintPasses.push_back({{},{},PaintPass::Kind::PopOpacity});
    };
    emit(emit,0);
}

const Item* Layout::topHit(const Document& doc,float x,float y,bool unstacked) const{
    auto hitLine=[&](size_t index)->const Item*{
        const auto& line=lines[index];
        if(y<line.y||y>=line.y+line.height)return nullptr;
        BOOL trailing=FALSE,inside=FALSE;
        DWRITE_HIT_TEST_METRICS hit{};
        if(FAILED(line.layout->HitTestPoint(x-line.x,y-line.y,&trailing,&inside,&hit))||!inside)return nullptr;
        for(const auto& run:line.runs){
            const auto& item=*run.item;
            if(!item.pointerTarget()||run.inlineEndBox||hit.textPosition<run.range.startPosition||
               hit.textPosition-run.range.startPosition>=run.range.length||
               !pointVisible(doc,item.domNodeId?item.domNodeId:item.parentDomNodeId,x,y,true))continue;
            if(run.object()){
                const auto bounds=line.objectBounds(run);
                if(!bounds||x<bounds->left+run.margin[3]||x>=bounds->right-run.margin[1]||
                   y<bounds->top+run.margin[0]||y>=bounds->bottom-run.margin[2])continue;
            }
            return &item;
        }
        return nullptr;
    };
    auto hitBox=[&](size_t index)->const Item*{
        const auto& box=boxes[index];
        const auto& style=*box.style;
        if(style.pointerTarget()&&x>=box.x&&x<box.x+box.width&&y>=box.y&&y<box.y+box.height&&
           pointVisible(doc,style.domNodeId?style.domNodeId:style.parentDomNodeId,x,y,!style.domNodeId))return &style;
        return nullptr;
    };
    if(paintPasses.empty()&&unstacked){
        if(orderedLines&&linePaintOrder.empty()){
            const auto line=std::upper_bound(lines.begin(),lines.end(),y,[](float at,const Line& candidate){return at<candidate.y;});
            if(line!=lines.begin())
                if(auto item=hitLine(size_t(line-lines.begin()-1)))return item;
        }else for(size_t i=lines.size();i-->0;)
            if(auto item=hitLine(linePaintOrder.empty()?i:linePaintOrder[i]))return item;
        for(size_t i=boxes.size();i-->0;)
            if(auto item=hitBox(boxPaintOrder.empty()?i:boxPaintOrder[i]))return item;
    }
    for(auto pass=paintPasses.rbegin();pass!=paintPasses.rend();++pass){
        if(pass->kind!=PaintPass::Kind::Draw)continue;
        for(auto i=pass->lines.rbegin();i!=pass->lines.rend();++i)
            if(auto item=hitLine(*i))return item;
        for(auto i=pass->boxes.rbegin();i!=pass->boxes.rend();++i)
            if(auto item=hitBox(*i))return item;
    }
    return nullptr;
}

bool Layout::acceptsHit(const Document& doc,const Item* hit,const Item& candidate) const{
    if(paintPasses.empty())return true;
    if(!hit)return false;
    if(hit==&candidate)return true;
    if(!candidate.domNodeId)return false;
    auto id=hit->domNodeId?hit->domNodeId:hit->parentDomNodeId;
    for(unsigned depth=0;id&&depth<=domDepthLimit;++depth){
        if(id==candidate.domNodeId)return true;
        const auto node=doc.domNode(id);
        if(!node)break;
        id=node->parent;
    }
    return false;
}
} // namespace web
