#include "document_forms.h"
#include "document_layout.h"
#include "../navigation.h"
#include "../engine/network.h"
#include <limits>

int formControlAt(int x,int y){return formControlAt(x,y,nullptr);}
int formControlAt(int x,int y,POINT* local){
    auto& tab=tabs[active];
    int top=full?0:(header?px(bookmarksBar?128:96):0);
    if(!tab.response||y<top||dropdown)return -1;
    auto doc=tab.response->document;
    if(!doc||!doc->layout)return -1;
    auto& view=*doc->layout;
    const float offset=std::min(tab.viewport.offset,tab.viewport.limit)/view.scale;
    view.syncPosition(offset);
    const float position=(y-top)/view.scale+offset;
    const float horizontal=x/view.scale;
    const auto hitItem=view.topHit(*doc,horizontal,position);
    int summary=-1;
    for(const auto& box:view.boxes){
        auto control=box.style->control;
        if(box.style->pointerTarget()&&!(box.style->flags&web::Disabled)&&
           (control==web::Control::Checkbox||control==web::Control::Radio||control==web::Control::Select||
            control==web::Control::Text||control==web::Control::TextArea||
            control==web::Control::Range||control==web::Control::Color||
            box.style->summaryElement||control==web::Control::Button)&&
           horizontal>=box.x&&horizontal<=box.x+box.width&&position>=box.y&&position<=box.y+box.height&&
           view.pointVisible(*doc,box.style->domNodeId,horizontal,position,false)&&
           view.acceptsHit(*doc,hitItem,*box.style)){
            int index=int(box.style-doc->items.data());
            if(!box.style->summaryElement){
                if(local){
                    local->x=LONG(std::max(0.f,horizontal-box.x-box.style->border-box.padding[3]));
                    local->y=LONG(std::max(0.f,position-box.y-box.style->border-box.padding[0]));
                }
                return index;
            }
            summary=index;
        }
    }
    for(const auto& line:view.lines){
        if(view.orderedLines&&line.y>position)break;
        if(line.y>position||line.y+line.height<=position)continue;
        BOOL trailing=FALSE,inside=FALSE;
        DWRITE_HIT_TEST_METRICS hit{};
        if(FAILED(line.layout->HitTestPoint(horizontal-line.x,position-line.y,&trailing,&inside,&hit))||!inside)continue;
        for(const auto& run:line.runs){
            if(!run.item->pointerTarget()||hit.textPosition<run.range.startPosition||hit.textPosition-run.range.startPosition>=run.range.length||
               !view.pointVisible(*doc,run.item->domNodeId,horizontal,position,true)||
               !view.acceptsHit(*doc,hitItem,*run.item))continue;
            auto target=doc->read(run.item->labelFor);
            auto implicitLabel=run.item->implicitLabel;
            if(target.empty()&&!implicitLabel)return summary;
            web::DisclosureVisibility disclosure;
            for(size_t i=0;i<doc->items.size();++i){
                const auto& item=doc->items[i];
                if(!disclosure.visit(item)||item.kind!=web::Kind::Open)continue;
                bool associated=target.empty()?implicitLabel&&item.implicitLabel==implicitLabel:doc->read(item.elementId)==target;
                if(!associated)continue;
                auto control=item.control;
                if(item.flags&(web::Disabled|web::Inert))return -1;
                if(control==web::Control::Checkbox||control==web::Control::Radio||control==web::Control::Select||
                   control==web::Control::Text||control==web::Control::TextArea||
                   control==web::Control::Range||control==web::Control::Color||
                   control==web::Control::Button)return int(i);
                if(!target.empty())return -1;
            }
            return -1;
        }
    }
    return summary;
}
int tabIndexElementAt(int x,int y){
    auto& tab=tabs[active];
    int top=full?0:(header?px(bookmarksBar?128:96):0);
    if(!tab.response||y<top||dropdown)return -1;
    auto doc=tab.response->document;
    if(!doc||!doc->layout)return -1;
    auto& view=*doc->layout;
    const float offset=std::min(tab.viewport.offset,tab.viewport.limit)/view.scale;
    view.syncPosition(offset);
    const float position=(y-top)/view.scale+offset;
    const float horizontal=x/view.scale;
    const auto hitItem=view.topHit(*doc,horizontal,position);
    int target=-1;
    float targetArea=std::numeric_limits<float>::max();
    for(const auto& box:view.boxes){
        const auto& item=*box.style;
        if(!item.pointerTarget()||item.kind!=web::Kind::Open||item.control!=web::Control::None||item.summaryElement||item.linkId||!item.hasTabIndex||
           !item.domNodeId||horizontal<box.x||horizontal>box.x+box.width||position<box.y||position>box.y+box.height||
           !view.pointVisible(*doc,item.domNodeId,horizontal,position,false)||
           !view.acceptsHit(*doc,hitItem,item))continue;
        const float area=std::max(0.f,box.width)*std::max(0.f,box.height);
        if(area<=targetArea){target=int(&item-doc->items.data());targetArea=area;}
    }
    return target;
}
namespace {
int rangeDragItem=-1;
Identity rangeDragTab=0;
bool setRangeFromPoint(int index,int x){
    auto& tab=tabs[active];
    if(!tab.response||!tab.response->document||!tab.response->document->layout||
       index<0||size_t(index)>=tab.response->document->items.size())return false;
    auto& doc=*tab.response->document;
    const auto& item=doc.items[index];
    if(item.control!=web::Control::Range)return false;
    auto& view=*doc.layout;
    view.syncPosition(std::min(tab.viewport.offset,tab.viewport.limit)/view.scale);
    for(const auto& box:view.boxes)if(box.style==&item){
        float left=box.x+8.f,right=std::max(left+1.f,box.x+box.width-8.f);
        double progress=std::clamp(double((x/view.scale-left)/(right-left)),0.0,1.0);
        auto state=web::rangeState(doc,item);
        if(item.flags&web::Rtl)progress=1-progress;
        web::setRangeValue(doc,item,std::lerp(state.minimum,state.maximum,progress));
        return true;
    }
    return false;
}
}
bool beginRangeInput(HWND window,int x,int y){
    auto index=formControlAt(x,y);
    if(index<0||!tabs[active].response||!tabs[active].response->document||
       tabs[active].response->document->items[index].control!=web::Control::Range)return false;
    if(!focusFormControl(window,index))return false;
    rangeDragItem=index;
    rangeDragTab=tabs[active].uid;
    SetCapture(window);
    setRangeFromPoint(index,x);
    InvalidateRect(window,nullptr,FALSE);
    return true;
}
bool moveRangeInput(HWND window,int x,int){
    if(rangeDragItem<0)return false;
    if(tabs[active].uid!=rangeDragTab){cancelRangeInput();return false;}
    setRangeFromPoint(rangeDragItem,x);
    InvalidateRect(window,nullptr,FALSE);
    return true;
}
bool endRangeInput(HWND window,int x,int){
    if(rangeDragItem<0)return false;
    setRangeFromPoint(rangeDragItem,x);
    rangeDragItem=-1;rangeDragTab=0;
    if(GetCapture()==window)ReleaseCapture();
    InvalidateRect(window,nullptr,FALSE);
    return true;
}
void cancelRangeInput(){rangeDragItem=-1;rangeDragTab=0;}
namespace {
bool keyboardFocusable(const web::Item& item){
    if(!item.visible||item.kind!=web::Kind::Open||(item.flags&(web::Disabled|web::Inert)))return false;
    if(item.summaryElement)return true;
    return item.control==web::Control::Text||item.control==web::Control::TextArea||
           item.control==web::Control::Checkbox||item.control==web::Control::Radio||
           item.control==web::Control::Select||item.control==web::Control::Range||item.control==web::Control::Color||
           item.control==web::Control::Button;
}
bool sameRadioGroup(const web::Document& doc,unsigned a,unsigned b){
    if(a>=doc.items.size()||b>=doc.items.size())return false;
    const auto& first=doc.items[a];
    const auto& second=doc.items[b];
    if(first.kind!=web::Kind::Open||second.kind!=web::Kind::Open||
       first.control!=web::Control::Radio||second.control!=web::Control::Radio||first.formId!=second.formId)return false;
    auto name=doc.read(first.name);
    return !name.empty()&&name==doc.read(second.name);
}
struct FocusTarget {bool link=false,element=false;unsigned id=0,item=0;int tabIndex=0;};
std::vector<FocusTarget> documentTabTargets(const web::Document& doc){
    std::vector<FocusTarget> targets;
    std::unordered_map<std::wstring,size_t> radioGroups;
    std::unordered_map<unsigned,size_t> links;
    std::vector<bool> selected;
    web::DisclosureVisibility disclosure;
    for(unsigned i=0;i<doc.items.size();++i){
        const auto& item=doc.items[i];
        if(!disclosure.visit(item)||!item.visible||(item.flags&web::Inert))continue;
        if((item.kind==web::Kind::Open||item.kind==web::Kind::Text||item.kind==web::Kind::Image)&&
           item.control==web::Control::None&&item.linkId&&item.link.length&&!links.contains(item.linkId)){
            links.emplace(item.linkId,targets.size());
            if(!item.hasTabIndex||item.tabIndex>=0){
                targets.push_back({true,false,item.linkId,i,item.hasTabIndex?item.tabIndex:0});
                selected.push_back(false);
            }
        }
        if(item.kind==web::Kind::Open&&item.control==web::Control::None&&!item.summaryElement&&!item.linkId&&
           item.hasTabIndex&&item.tabIndex>=0){
            targets.push_back({false,true,item.domNodeId,i,item.tabIndex});
            selected.push_back(false);
            continue;
        }
        if(!keyboardFocusable(item)||(item.hasTabIndex&&item.tabIndex<0))continue;
        auto name=item.control==web::Control::Radio?doc.read(item.name):std::wstring_view{};
        if(name.empty()){
            targets.push_back({false,false,0,i,item.hasTabIndex?item.tabIndex:0});
            selected.push_back(false);
            continue;
        }
        std::wstring key=std::to_wstring(item.formId);
        key.push_back(L'\0');
        key.append(name);
        auto [group,inserted]=radioGroups.emplace(std::move(key),targets.size());
        if(inserted){
            targets.push_back({false,false,0,i,item.hasTabIndex?item.tabIndex:0});
            selected.push_back(false);
        }
        if((item.flags&web::Checked)&&!selected[group->second]){
            targets[group->second].item=i;
            targets[group->second].tabIndex=item.hasTabIndex?item.tabIndex:0;
            selected[group->second]=true;
        }
    }
    std::stable_sort(targets.begin(),targets.end(),[](const FocusTarget& first,const FocusTarget& second){
        const bool firstPositive=first.tabIndex>0,secondPositive=second.tabIndex>0;
        if(firstPositive!=secondPositive)return firstPositive;
        return firstPositive&&first.tabIndex<second.tabIndex;
    });
    return targets;
}
bool ensureFocusedControlVisible(HWND window,web::Document& doc,int index){
    if(!doc.layout){InvalidateRect(window,nullptr,FALSE);UpdateWindow(window);}
    if(!doc.layout||index<0||size_t(index)>=doc.items.size())return false;
    const web::Box* box=nullptr;
    for(const auto& candidate:doc.layout->boxes)
        if(candidate.style==&doc.items[index]){box=&candidate;break;}
    if(!box)return false;
    auto& tab=tabs[active];
    RECT client{};GetClientRect(window,&client);
    int start=full?0:(header?px(bookmarksBar?128:96):0);
    auto top=int(std::lround(box->y*doc.layout->scale));
    auto bottom=int(std::lround((box->y+box->height)*doc.layout->scale));
    int next=tab.viewport.offset;
    if(top<next)next=top;
    else if(bottom>next+client.bottom-start)next=bottom-(client.bottom-start);
    next=std::clamp(next,0,tab.viewport.limit);
    if(next!=tab.viewport.offset){
        tab.viewport.offset=next;
        InvalidateRect(window,nullptr,FALSE);
        UpdateWindow(window);
    }
    return true;
}
bool ensureFocusedLinkVisible(HWND window,web::Document& doc,unsigned linkId){
    if(!doc.layout){InvalidateRect(window,nullptr,FALSE);UpdateWindow(window);}
    if(!doc.layout||!linkId)return false;
    float targetTop=std::numeric_limits<float>::max(),targetBottom=0;
    for(const auto& line:doc.layout->lines){
        bool found=std::any_of(line.runs.begin(),line.runs.end(),[&](const auto& run){return run.item->linkId==linkId;});
        if(!found)continue;
        targetTop=std::min(targetTop,line.y);
        targetBottom=std::max(targetBottom,line.y+line.height);
    }
    if(targetTop==std::numeric_limits<float>::max())return false;
    auto& tab=tabs[active];
    RECT client{};GetClientRect(window,&client);
    int start=full?0:(header?px(bookmarksBar?128:96):0);
    auto top=int(std::lround(targetTop*doc.layout->scale));
    auto bottom=int(std::lround(targetBottom*doc.layout->scale));
    int next=tab.viewport.offset;
    if(top<next)next=top;
    else if(bottom>next+client.bottom-start)next=bottom-(client.bottom-start);
    next=std::clamp(next,0,tab.viewport.limit);
    if(next!=tab.viewport.offset){
        tab.viewport.offset=next;
        InvalidateRect(window,nullptr,FALSE);
        UpdateWindow(window);
    }
    return true;
}
bool focusDocumentLink(HWND window,web::Document& doc,unsigned linkId){
    if(!linkId)return false;
    if(isFormEditor(GetFocus()))hideFormEditor(window);
    doc.focusedLink=linkId;
    doc.focusedControl=~0u;
    doc.focusedNode=0;
    ensureFocusedLinkVisible(window,doc,linkId);
    SetFocus(window);
    InvalidateRect(window,nullptr,FALSE);
    return true;
}
bool focusDocumentElementImpl(HWND window,int index){
    auto& tab=tabs[active];
    if(!tab.response||!tab.response->document||index<0||size_t(index)>=tab.response->document->items.size())return false;
    auto& doc=*tab.response->document;
    const auto& item=doc.items[size_t(index)];
    if(item.kind!=web::Kind::Open||item.control!=web::Control::None||item.linkId||!item.hasTabIndex||!item.domNodeId)
        return false;
    if(isFormEditor(GetFocus()))hideFormEditor(window);
    doc.focusedNode=item.domNodeId;
    doc.focusedLink=0;
    doc.focusedControl=~0u;
    ensureFocusedControlVisible(window,doc,index);
    SetFocus(window);
    InvalidateRect(window,nullptr,FALSE);
    return true;
}
bool focusDocumentTarget(HWND window,web::Document& doc,const FocusTarget& target){
    if(target.link)return focusDocumentLink(window,doc,target.id);
    if(target.element)return focusDocumentElementImpl(window,int(target.item));
    return focusFormControl(window,int(target.item));
}
bool moveSelectSelection(web::Document& doc,int index,WPARAM key){
    if(index<0||size_t(index)>=doc.items.size())return false;
    const auto& select=doc.items[index];
    if(select.control!=web::Control::Select||(select.flags&web::Multiple))return false;
    bool home=key==VK_HOME,end=key==VK_END;
    int step=0;
    if(key==VK_DOWN||key==VK_RIGHT||key==VK_NEXT)step=key==VK_NEXT?10:1;
    else if(key==VK_UP||key==VK_LEFT||key==VK_PRIOR)step=key==VK_PRIOR?-10:-1;
    else if(!home&&!end)return false;
    if((key==VK_LEFT||key==VK_RIGHT)&&(select.flags&web::Rtl))step=-step;
    std::vector<unsigned> options,enabled;
    for(unsigned i=0;i<doc.items.size();++i){
        const auto& option=doc.items[i];
        if(option.control!=web::Control::Select||!(option.flags&web::SelectOption)||option.controlId!=select.controlId)continue;
        options.push_back(i);
        if(!(option.flags&web::Disabled))enabled.push_back(i);
    }
    if(enabled.empty())return true;
    web::DomNodeId current=0;
    if(auto value=doc.formSelections.find(select.domNodeId);value!=doc.formSelections.end())current=value->second;
    auto currentAt=std::find_if(options.begin(),options.end(),[&](unsigned option){return doc.items[option].domNodeId==current;});
    if(currentAt==options.end())for(auto option=options.begin();option!=options.end();++option)
        if(doc.items[*option].flags&web::Checked){currentAt=option;break;}
    int target=-1;
    if(home)target=int(enabled.front());
    else if(end)target=int(enabled.back());
    else{
        if(currentAt==options.end())target=int(step<0?enabled.back():enabled.front());
        else{
            int position=int(currentAt-options.begin());
            int candidate=std::clamp(position+step,0,int(options.size())-1);
            int direction=step<0?-1:1;
            while(candidate>=0&&candidate<int(options.size())&&
                  (doc.items[options[size_t(candidate)]].flags&web::Disabled))candidate+=direction;
            if(candidate>=0&&candidate<int(options.size()))target=int(options[size_t(candidate)]);
        }
    }
    if(target>=0)selectFormOption(index,target);
    return true;
}
}
bool focusDocumentElement(HWND window,int index){return focusDocumentElementImpl(window,index);}
bool focusDocumentBoundary(HWND window,bool backwards){
    if(!tabs[active].response||!tabs[active].response->document)return false;
    auto& doc=*tabs[active].response->document;
    auto targets=documentTabTargets(doc);
    if(targets.empty())return false;
    return focusDocumentTarget(window,doc,backwards?targets.back():targets.front());
}
bool focusFormControl(HWND window,int index){
    auto& tab=tabs[active];
    if(!tab.response||!tab.response->document||index<0||size_t(index)>=tab.response->document->items.size())return false;
    auto& doc=*tab.response->document;
    if(!keyboardFocusable(doc.items[index]))return false;
    doc.focusedControl=unsigned(index);
    doc.focusedLink=0;
    doc.focusedNode=0;
    if(forms::resumeEditor(window,doc,index))return true;
    if(isFormEditor(GetFocus()))hideFormEditor(window);
    ensureFocusedControlVisible(window,doc,index);
    const auto& item=doc.items[index];
    if((item.control==web::Control::Text||item.control==web::Control::TextArea)&&!(item.flags&web::ReadOnly)){
        if(openFormEditor(window,index))return true;
    }
    SetFocus(window);
    InvalidateRect(window,nullptr,FALSE);
    return true;
}
bool handleDocumentKey(HWND window,WPARAM key,bool backwards){
    if(!tabs[active].response||!tabs[active].response->document)return false;
    auto& doc=*tabs[active].response->document;
    if(key==VK_TAB){
        auto targets=documentTabTargets(doc);
        if(targets.empty())return false;
        auto current=std::find_if(targets.begin(),targets.end(),[&](const FocusTarget& target){
            return (doc.focusedLink&&target.link&&target.id==doc.focusedLink)||
                   (doc.focusedNode&&target.element&&target.id==doc.focusedNode)||
                   (!doc.focusedLink&&!target.link&&
                    !doc.focusedNode&&
                    (target.item==doc.focusedControl||sameRadioGroup(doc,target.item,doc.focusedControl)));
        });
        if(!doc.focusedLink&&!doc.focusedNode&&doc.focusedControl==~0u)
            return focusDocumentTarget(window,doc,backwards?targets.back():targets.front());
        if(current==targets.end()){
            // A focused node can stop being sequentially focusable after a snapshot update.
            if(doc.focusedLink||doc.focusedNode||doc.focusedControl!=~0u)
                return focusDocumentTarget(window,doc,backwards?targets.back():targets.front());
            return false;
        }
        if(backwards){if(current==targets.begin())return focusDocumentTarget(window,doc,targets.back());--current;}
        else {if(current+1==targets.end())return focusDocumentTarget(window,doc,targets.front());++current;}
        return focusDocumentTarget(window,doc,*current);
    }
    if(doc.focusedLink){
        if(key!=VK_RETURN)return false;
        for(const auto& item:doc.items){
            if(item.linkId!=doc.focusedLink||!item.link.length)continue;
            auto url=std::wstring(doc.read(item.link));
            if(!net::valid(url))return true;
            bool newContext=item.flags&web::LinkNewContext;
            bool privateMode=tabs[active].privateMode;
            if(newContext)newTab(window,false,privateMode);
            navigate(window,std::move(url));
            return true;
        }
        return true;
    }
    if(doc.focusedControl==~0u||doc.focusedControl>=doc.items.size())return false;
    const auto& item=doc.items[doc.focusedControl];
    if(!keyboardFocusable(item))return false;
    if((item.summaryElement||item.control==web::Control::Color)&&(key==VK_SPACE||key==VK_RETURN)){
        if(activateFormControl(int(doc.focusedControl)))InvalidateRect(window,nullptr,FALSE);
        return true;
    }
    if(item.control==web::Control::Text)return forms::handleTextKey(window,doc,key);
    if(item.control==web::Control::Select&&moveSelectSelection(doc,int(doc.focusedControl),key)){
        InvalidateRect(window,nullptr,FALSE);
        return true;
    }
    if(item.control==web::Control::Radio&&
       (key==VK_LEFT||key==VK_RIGHT||key==VK_UP||key==VK_DOWN)&&!doc.read(item.name).empty()){
        std::vector<unsigned> group;
        web::DisclosureVisibility disclosure;
        for(unsigned i=0;i<doc.items.size();++i)
            if(disclosure.visit(doc.items[i])&&keyboardFocusable(doc.items[i])&&sameRadioGroup(doc,doc.focusedControl,i))
                group.push_back(i);
        if(group.empty())return false;
        bool previous=key==VK_LEFT||key==VK_UP;
        if((key==VK_LEFT||key==VK_RIGHT)&&(item.flags&web::Rtl))previous=!previous;
        auto at=std::find(group.begin(),group.end(),doc.focusedControl);
        if(at==group.end())return false;
        auto position=size_t(at-group.begin());
        auto next=previous?(position+group.size()-1)%group.size():(position+1)%group.size();
        activateFormControl(int(group[next]));
        focusFormControl(window,int(group[next]));
        InvalidateRect(window,nullptr,FALSE);
        return true;
    }
    if(item.control==web::Control::Range){
        auto state=web::rangeState(doc,item);
        double value=state.value;
        if(key==VK_HOME)value=state.minimum;
        else if(key==VK_END)value=state.maximum;
        else if(key==VK_LEFT||key==VK_RIGHT)
            value+=(key==VK_RIGHT)!=bool(item.flags&web::Rtl)?state.step:-state.step;
        else if(key==VK_DOWN)value-=state.step;
        else if(key==VK_UP)value+=state.step;
        else if(key==VK_PRIOR)value+=state.step*10;
        else if(key==VK_NEXT)value-=state.step*10;
        else return false;
        web::setRangeValue(doc,item,value);
        InvalidateRect(window,nullptr,FALSE);
        return true;
    }
    if(key==VK_SPACE&&(item.control==web::Control::Checkbox||item.control==web::Control::Radio)){
        if(activateFormControl(int(doc.focusedControl))){InvalidateRect(window,nullptr,FALSE);return true;}
    }
    bool selectNavigation=key==VK_UP||key==VK_DOWN||key==VK_HOME||key==VK_END||
                          key==VK_PRIOR||key==VK_NEXT;
    if(item.control==web::Control::Select&&
       ((key==VK_RETURN||key==VK_SPACE)||((item.flags&web::Multiple)&&selectNavigation))){
        if(!ensureFocusedControlVisible(window,doc,int(doc.focusedControl)))return true;
        for(const auto& box:doc.layout->boxes)if(box.style==&item){
            int top=full?0:(header?px(bookmarksBar?128:96):0);
            int x=int(std::lround((box.x+box.width*.5f)*doc.layout->scale));
            int y=top+int(std::lround((box.y+box.height*.5f)*doc.layout->scale))-tabs[active].viewport.offset;
            openSelectMenu(window,int(doc.focusedControl),x,y);
            InvalidateRect(window,nullptr,FALSE);
            return true;
        }
        return true;
    }
    if((key==VK_RETURN||key==VK_SPACE)&&item.control==web::Control::Button){
        return activateFormControl(int(doc.focusedControl));
    }
    return false;
}
