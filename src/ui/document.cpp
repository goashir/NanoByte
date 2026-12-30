#include "document_forms.h"
#include "document_layout.h"
#include "document_graphics.h"
#include "../engine/network.h"
#include "../engine/worker.h"
#include <limits>

bool paintDocument(HWND window,HDC dc,RECT dirty,web::Document& doc){
    auto& gfx=web::documentGraphics();
    if(!gfx.init())return false;
    auto& tab=tabs[active];
    float scale=dpi/96.f*tab.zoom/100.f;
    float available=width/scale;
    RECT client;GetClientRect(window,&client);
    int top=header?px(bookmarksBar?128:96):0;
    int start=full?0:top;
    float viewportHeight=std::max(0L,client.bottom-start)/scale;
    auto& layout=doc.layout;
    if(!layout||layout->width!=available||layout->viewportHeight!=viewportHeight||
       layout->scale!=scale||layout->generation!=gfx.generation){
        if(tab.worker)tab.worker->setViewport(scale,available);
        layout.reset();
        auto previous=std::move(doc.previousLayout);
        if(previous&&previous->layout&&previous->layout->generation==gfx.generation&&
           previous->layout->width==available&&previous->layout->viewportHeight==viewportHeight&&
           previous->layout->scale==scale&&previous->layout->sameInput(*previous,doc))
            layout=previous->layout->rebindItems(*previous,doc);
        if(!layout){
            layout=std::make_shared<web::Layout>();
            if(previous&&previous->layout&&previous->layout->generation!=gfx.generation)previous.reset();
            layout->build(doc,available,viewportHeight,scale,previous.get());
        }
    }else doc.previousLayout.reset();
    auto& view=tab.viewport;
    view.limit=std::max(0,int(std::ceil(layout->height*scale))+start-int(client.bottom));
    if(tab.pendingFragmentNavigation&&doc.meta.complete){
        auto fragmentBytes=[](std::wstring_view fragment){
            int size=WideCharToMultiByte(CP_UTF8,0,fragment.data(),int(fragment.size()),nullptr,0,nullptr,nullptr);
            std::string input(std::max(0,size),0);
            if(size)WideCharToMultiByte(CP_UTF8,0,fragment.data(),int(fragment.size()),input.data(),size,nullptr,nullptr);
            std::string decoded;
            decoded.reserve(input.size());
            auto hex=[](char c)->int{
                if(c>='0'&&c<='9')return c-'0';
                if(c>='a'&&c<='f')return c-'a'+10;
                if(c>='A'&&c<='F')return c-'A'+10;
                return -1;
            };
            for(size_t i=0;i<input.size();++i){
                if(input[i]=='%'&&i+2<input.size()){
                    int high=hex(input[i+1]),low=hex(input[i+2]);
                    if(high>=0&&low>=0){decoded.push_back(char((high<<4)|low));i+=2;continue;}
                }
                decoded.push_back(input[i]);
            }
            int wideSize=MultiByteToWideChar(CP_UTF8,0,decoded.data(),int(decoded.size()),nullptr,0);
            std::wstring result(std::max(0,wideSize),0);
            if(wideSize)MultiByteToWideChar(CP_UTF8,0,decoded.data(),int(decoded.size()),result.data(),wideSize);
            return result;
        };
        auto target=fragmentBytes(tab.pendingFragment);
        if(target.empty())view.offset=0;
        else{
            const web::Item* item=nullptr;
            for(const auto& candidate:doc.items){
                if(candidate.elementId.length&&doc.read(candidate.elementId)==target){
                    item=&candidate;
                    break;
                }
                if(!item&&candidate.namedAnchor&&candidate.name.length&&doc.read(candidate.name)==target)
                    item=&candidate;
            }
            if(item){
                float targetTop=std::numeric_limits<float>::infinity();
                for(const auto& box:layout->boxes)if(box.style==item)targetTop=std::min(targetTop,box.y);
                for(const auto& line:layout->lines)for(const auto& run:line.runs)
                    if(run.item==item)targetTop=std::min(targetTop,line.y);
                if(std::isfinite(targetTop))view.offset=std::clamp(int(std::lround(targetTop*scale)),0,view.limit);
            }else if(target.size()==3&&(target[0]==L't'||target[0]==L'T')&&
                     (target[1]==L'o'||target[1]==L'O')&&(target[2]==L'p'||target[2]==L'P')){
                view.offset=0;
            }
        }
        tab.pendingFragmentNavigation=false;
        tab.pendingFragment.clear();
    }
    // On wake, preserve the saved position while a short prefix is visible.
    int offset=std::min(view.limit,view.offset);
    if(doc.meta.complete)view.offset=offset;
    forms::syncEditor(window,tab,*layout);
    layout->prepareImages(doc);
    dirty.top=std::max<LONG>(dirty.top,top);
    if(IsRectEmpty(&dirty))return true;
    POINT origin{};
    SetViewportOrgEx(dc,0,0,&origin);
    RECT area=dirty;
    OffsetRect(&area,origin.x,origin.y);
    auto target=gfx.target.Get();
    auto result=target->BindDC(dc,&area);
    if(SUCCEEDED(result)){
        target->BeginDraw();
        target->SetTransform(D2D1::Matrix3x2F(scale,0,0,scale,-float(dirty.left),float(start-offset-dirty.top)));
        layout->paint(doc,(dirty.top-start+offset)/scale,(dirty.bottom-start+offset)/scale);
        result=target->EndDraw();
    }
    SetViewportOrgEx(dc,origin.x,origin.y,nullptr);
    if(result==HRESULT(D2DERR_RECREATE_TARGET))gfx.target.Reset();
    return SUCCEEDED(result);
}
void invalidateDocumentUpdate(HWND window,web::Document& doc){
    auto previous=doc.previousLayout;
    if(!previous||!previous->layout){
        InvalidateRect(window,nullptr,FALSE);
        return;
    }
    const auto& layout=*previous->layout;
    RECT client{};
    GetClientRect(window,&client);
    const int contentTop=full?0:header?px(bookmarksBar?128:96):0;
    const auto& tab=tabs[active];
    const float factor=(dpi/96.f)*(tab.zoom/100.f);
    const float available=width/factor;
    const float viewportHeight=std::max(0L,client.bottom-contentTop)/factor;
    if(layout.width!=available||layout.viewportHeight!=viewportHeight||layout.scale!=factor||
       layout.generation!=web::documentGraphics().generation||(tab.pendingFragmentNavigation&&doc.meta.complete)){
        InvalidateRect(window,nullptr,FALSE);
        return;
    }
    if(layout.sameInput(*previous,doc)){
        // Hit testing needs a live layout even if no paint is scheduled.
        doc.layout=layout.rebindItems(*previous,doc);
        if(!doc.layout){
            InvalidateRect(window,nullptr,FALSE);
            return;
        }
        doc.previousLayout.reset();
        if(contentTop>0&&client.right>0&&(previous->title!=doc.title||previous->icon!=doc.icon)){
            RECT chrome{0,0,client.right,contentTop};
            InvalidateRect(window,&chrome,FALSE);
        }
        return;
    }
    if(doc.domMutations.empty()){
        InvalidateRect(window,nullptr,FALSE);
        return;
    }
    // A reflow can shrink the page and clamp a scrolled viewport to a new end.
    if(tab.viewport.offset>0){
        InvalidateRect(window,nullptr,FALSE);
        return;
    }
    const float missing=std::numeric_limits<float>::infinity();
    std::vector<float> topByNode(previous->domNodes.size(),missing);
    std::vector<float> tableTopByNode(previous->domNodes.size(),missing);
    auto recordTop=[&](web::DomNodeId id,float y){
        if(id&&id<topByNode.size())topByNode[id]=std::min(topByNode[id],y);
    };
    for(const auto& box:layout.boxes)if(box.style){
        recordTop(box.style->domNodeId,box.y);
        if(box.style->flags&web::Table)
            if(box.style->domNodeId&&box.style->domNodeId<tableTopByNode.size())
                tableTopByNode[box.style->domNodeId]=std::min(tableTopByNode[box.style->domNodeId],box.y);
    }
    for(const auto& line:layout.lines)for(const auto& run:line.runs)
        if(run.item)recordTop(run.item->domNodeId,line.y);
    float first=missing;
    auto consider=[&](web::DomNodeId id){
        float local=missing;
        for(unsigned depth=0;id&&depth<=web::domDepthLimit;++depth){
            if(id<topByNode.size()){
                local=std::min(local,topByNode[id]);
                if(std::isfinite(tableTopByNode[id])){
                    first=std::min(first,tableTopByNode[id]);
                    return;
                }
            }
            auto node=previous->domNode(id);
            if(!node)node=doc.domNode(id);
            if(!node)break;
            id=node->parent;
        }
        if(std::isfinite(local))first=std::min(first,local);
    };
    for(const auto& mutation:doc.domMutations)switch(mutation.kind){
    case web::DomMutationKind::Inserted:consider(mutation.newParent);break;
    case web::DomMutationKind::Removed:consider(mutation.oldParent);break;
    case web::DomMutationKind::Reparented:consider(mutation.oldParent);consider(mutation.newParent);break;
    case web::DomMutationKind::Reordered:consider(mutation.oldParent);break;
    case web::DomMutationKind::TextChanged:
    case web::DomMutationKind::AttributesChanged:
    case web::DomMutationKind::Updated:consider(mutation.node);break;
    }
    if(!std::isfinite(first)){
        InvalidateRect(window,nullptr,FALSE);
        return;
    }
    if(client.right<=0||client.bottom<=contentTop){
        InvalidateRect(window,nullptr,FALSE);
        return;
    }
    const float screenTop=contentTop+first*factor-tab.viewport.offset;
    const int dirtyTop=std::isfinite(screenTop)
        ?int(std::clamp(float(std::floor(screenTop)),float(contentTop),float(client.bottom-1)))
        :int(client.bottom)-1;
    RECT dirty{0,dirtyTop,client.right,client.bottom};
    InvalidateRect(window,&dirty,FALSE);
}
std::vector<unsigned> visibleLazyImages(const web::Document& doc,float offset,float viewport,float scale){
    std::vector<unsigned> result;
    if(!doc.layout||!std::isfinite(offset)||!std::isfinite(viewport)||!std::isfinite(scale)||scale<=0)return result;
    const float preload=800.f*scale;
    const float first=std::max(0.f,(offset-preload)/scale);
    const float last=(offset+std::max(0.f,viewport)+preload)/scale;
    for(const auto& box:doc.layout->boxes){
        const auto& item=*box.style;
        if(!item.lazyImage||!item.image.length||box.y+box.height<first||box.y>last)continue;
        auto index=unsigned(&item-doc.items.data());
        if(std::find(result.begin(),result.end(),index)==result.end())result.push_back(index);
    }
    for(const auto& line:doc.layout->lines){
        if(line.y+line.height<first||line.y>last)continue;
        for(const auto& run:line.runs){
            const auto& item=*run.item;
            if(item.kind!=web::Kind::Image||!item.lazyImage||!item.image.length)continue;
            auto index=unsigned(&item-doc.items.data());
            if(std::find(result.begin(),result.end(),index)==result.end())result.push_back(index);
        }
    }
    return result;
}
