#include "document_forms.h"
#include "document_layout.h"
#include "document_graphics.h"
#include "../engine/network.h"
#include "../engine/worker.h"
#include <limits>
#include <chrono>

namespace {
bool compatible(const web::Layout& layout,float available,float viewportHeight,float scale){
    return layout.width==available&&layout.viewportHeight==viewportHeight&&layout.scale==scale&&
        layout.generation==web::documentGraphics().generation;
}

bool reflow(web::Document& doc,float available,float viewportHeight,float scale){
    const auto started=std::chrono::steady_clock::now();
    auto measured=[&]{
        doc.layoutMicros=std::chrono::duration_cast<std::chrono::microseconds>(
            std::chrono::steady_clock::now()-started).count();
        doc.renderDirty&=~(web::StyleDirty|web::LayoutDirty);
        doc.renderDirty|=web::PaintDirty;
    };
    auto previous=std::move(doc.previousLayout);
    auto local=std::move(doc.staleLayout);
    if(previous&&(!previous->layout||previous->layout->generation!=web::documentGraphics().generation))
        previous.reset();
    if(!local&&previous&&compatible(*previous->layout,available,viewportHeight,scale)&&
       previous->layout->sameInput(*previous,doc)){
        doc.layout=previous->layout->rebindItems(*previous,doc);
        if(doc.layout){measured();return true;}
    }
    auto next=std::make_shared<web::Layout>();
    next->build(doc,available,viewportHeight,scale,previous.get(),local.get());
    doc.layout=std::move(next);
    doc.pendingFormReflow=false;
    measured();
    return false;
}
}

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
    dirty.top=std::max<LONG>(dirty.top,top);
    if(IsRectEmpty(&dirty))return true;
    POINT origin{};
    SetViewportOrgEx(dc,0,0,&origin);
    RECT area=dirty;
    OffsetRect(&area,origin.x,origin.y);
    if(!gfx.bind(dc,area)){
        SetViewportOrgEx(dc,origin.x,origin.y,nullptr);
        return false;
    }
    auto& layout=doc.layout;
    if(!layout||!compatible(*layout,available,viewportHeight,scale)){
        if(tab.worker)tab.worker->setViewport(scale,available,viewportHeight);
        reflow(doc,available,viewportHeight,scale);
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
                layout->syncPosition(0);
                float targetTop=std::numeric_limits<float>::infinity();
                for(const auto& box:layout->boxes)if(box.style==item)targetTop=std::min(targetTop,box.y);
                for(const auto& line:layout->lines)for(const auto& run:line.runs)
                    if(run.item==item)targetTop=std::min(targetTop,line.y);
                if(std::isfinite(targetTop)){
                    const auto resolveSpacing=[&](web::BoxLength value){
                        return web::positionInset(value,viewportHeight,available,viewportHeight).value_or(0.f);
                    };
                    const auto* root=doc.rootElement();
                    const float padding=root?std::max(0.f,resolveSpacing(root->scrollPaddingTop)):0.f;
                    const float margin=resolveSpacing(item->scrollMarginTop);
                    view.offset=std::clamp(int(std::lround((targetTop-padding-margin)*scale)),0,view.limit);
                }
            }else if(target.size()==3&&(target[0]==L't'||target[0]==L'T')&&
                     (target[1]==L'o'||target[1]==L'O')&&(target[2]==L'p'||target[2]==L'P')){
                view.offset=0;
            }
        }
        view.scrollStarted=0;
        view.wheelRemainder=0;
        tab.pendingFragmentNavigation=false;
        tab.pendingFragment.clear();
    }
    // On wake, preserve the saved position while a short prefix is visible.
    int offset=std::min(view.limit,view.offset);
    if(doc.meta.complete)view.offset=offset;
    layout->syncPosition(offset/scale);
    forms::syncEditor(window,tab,*layout);
    const auto paintStart=std::chrono::steady_clock::now();
    layout->prepareImages(doc);
    auto target=gfx.target.Get();
    target->BeginDraw();
    target->SetTransform(D2D1::Matrix3x2F(scale,0,0,scale,-float(dirty.left),float(start-offset-dirty.top)));
    layout->paint(doc,(dirty.top-start+offset)/scale,(dirty.bottom-start+offset)/scale);
    layout->paintViewportScrollbar(doc,offset/scale);
    const bool usedGpu=bool(gfx.surface);
    auto result=gfx.present(dc,area,target->EndDraw());
    SetViewportOrgEx(dc,origin.x,origin.y,nullptr);
    if(FAILED(result)&&usedGpu){
        InvalidateRect(window,&dirty,FALSE);
    }
    doc.paintMicros=std::chrono::duration_cast<std::chrono::microseconds>(
        std::chrono::steady_clock::now()-paintStart).count();
    if(SUCCEEDED(result))doc.renderDirty&=~web::PaintDirty;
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
    if(!compatible(layout,available,viewportHeight,factor)||
       (tab.pendingFragmentNavigation&&doc.meta.complete)||client.bottom<=contentTop){
        InvalidateRect(window,nullptr,FALSE);
        return;
    }
    const bool same=reflow(doc,available,viewportHeight,factor);
    if(previous->title!=doc.title||previous->icon!=doc.icon){
        RECT chrome{0,0,client.right,contentTop};
        InvalidateRect(window,&chrome,FALSE);
    }
    if(same)return;

    // A shorter document can move the entire viewport when its offset is clamped.
    if(tab.viewport.offset>0&&doc.layout->height!=layout.height){
        InvalidateRect(window,nullptr,FALSE);
        return;
    }
    auto invalidateScrollbar=[&](const web::Layout& view,const web::Document& owner){
        if(auto bar=view.viewportScrollbar(owner,tab.viewport.offset/factor)){
            RECT track{LONG(std::floor(bar->geometry.track.left*factor)),contentTop,
                       LONG(std::ceil(bar->geometry.track.right*factor)),client.bottom};
            InvalidateRect(window,&track,FALSE);
        }
    };
    invalidateScrollbar(layout,*previous);
    invalidateScrollbar(*doc.layout,doc);
    const float first=doc.layout->damageStart(*previous,doc);
    if(!std::isfinite(first)&&doc.layout->height==layout.height)return;
    const float screenTop=contentTop+(first-4.f)*factor-tab.viewport.offset;
    if(screenTop>=client.bottom&&doc.layout->height==layout.height)return;
    const float top=std::clamp(screenTop,float(contentTop),float(client.bottom-1));
    RECT dirty{0,int(std::floor(top)),client.right,client.bottom};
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
