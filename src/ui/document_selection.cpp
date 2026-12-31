#include "controls.h"
#include "document_layout.h"
#include "../navigation.h"
#include "../engine/network.h"

namespace {
Identity selectionTab=0;
bool selectingText=false;
struct SelectionRange {web::TextPoint first,last;};
SelectionRange selectionOrigin{};
web::DomNodeId originGroup=0;

bool before(web::TextPoint a,web::TextPoint b){
    return a.item<b.item||(a.item==b.item&&a.offset<b.offset);
}
bool same(web::TextPoint a,web::TextPoint b){return a.item==b.item&&a.offset==b.offset;}
bool selectableRun(const web::Run& run,bool find=false){
    return !run.imageMarker&&run.item->visible&&!(run.item->flags&web::Inert)&&(find||run.item->textSelectable)&&
        run.item->control==web::Control::None&&run.range.length;
}
SelectionRange selectionGroupRange(const web::Document& doc,web::TextPoint point){
    SelectionRange range{point,point};
    const auto group=doc.items[point.item].selectionGroup;
    if(!group)return range;
    for(const auto& line:doc.layout->lines)for(const auto& run:line.runs){
        if(!selectableRun(run)||run.item->selectionGroup!=group)continue;
        const auto index=unsigned(run.item-doc.items.data());
        const web::TextPoint first{index,0},last{index,run.range.length};
        if(before(first,range.first))range.first=first;
        if(before(range.last,last))range.last=last;
    }
    return range;
}
bool textPointAt(int x,int y,web::Document& doc,web::TextPoint& point){
    auto& tab=tabs[active];
    if(!doc.layout||!tab.response||tab.response->document.get()!=&doc||dropdown)return false;
    int start=full?0:(header?px(bookmarksBar?128:96):0);
    if(y<start)return false;
    auto& view=*doc.layout;
    const float offset=std::min(tab.viewport.offset,tab.viewport.limit)/view.scale;
    view.syncPosition(offset);
    const float position=(y-start)/view.scale+offset;
    const auto hitItem=view.topHit(doc,x/view.scale,position);
    for(auto& line:view.lines){
        if(view.orderedLines&&line.y>position)break;
        if(line.y>position||line.y+line.height<=position)continue;
        BOOL trailing=FALSE,inside=FALSE;
        DWRITE_HIT_TEST_METRICS hit{};
        if(FAILED(line.layout->HitTestPoint(x/view.scale-line.x,position-line.y,&trailing,&inside,&hit))||!inside)continue;
        for(const auto& run:line.runs){
            if(!run.item->pointerTarget()||!selectableRun(run)||hit.textPosition<run.range.startPosition||
               hit.textPosition-run.range.startPosition>=run.range.length||
               !view.pointVisible(doc,run.item->domNodeId,x/view.scale,position,true)||
               !view.acceptsHit(doc,hitItem,*run.item))continue;
            auto offset=hit.textPosition-run.range.startPosition;
            if(trailing)offset=std::min(run.range.length,offset+hit.length);
            auto index=size_t(run.item-doc.items.data());
            if(index>=doc.items.size())return false;
            point={unsigned(index),offset};
            return true;
        }
    }
    return false;
}
void updateSelection(web::Document& doc,web::TextPoint point){
    doc.selectionFocus=point;
    doc.hasSelection=!same(doc.selectionAnchor,doc.selectionFocus);
}
}
bool documentSelectionActive(){return selectingText;}
bool documentSelectionExtended(){
    if(!selectingText||!tabs[active].response||!tabs[active].response->document)return false;
    const auto& doc=*tabs[active].response->document;
    return doc.hasSelection&&(!same(doc.selectionAnchor,selectionOrigin.first)||!same(doc.selectionFocus,selectionOrigin.last));
}
bool beginDocumentSelection(HWND window,int x,int y){
    auto& tab=tabs[active];
    if(!tab.response||!tab.response->document)return false;
    web::TextPoint point;
    auto& doc=*tab.response->document;
    if(!textPointAt(x,y,doc,point))return false;
    selectionTab=tab.uid;
    selectingText=true;
    const bool hadSelection=doc.hasSelection;
    selectionOrigin=selectionGroupRange(doc,point);
    originGroup=doc.items[point.item].selectionGroup;
    doc.selectionAnchor=selectionOrigin.first;
    updateSelection(doc,selectionOrigin.last);
    doc.findActive=false;
    if(hadSelection||doc.hasSelection)InvalidateRect(window,nullptr,FALSE);
    return true;
}
bool updateDocumentSelection(HWND window,int x,int y){
    if(!selectingText||tabs[active].uid!=selectionTab||!tabs[active].response||
       !tabs[active].response->document){
        endDocumentSelection();
        return false;
    }
    auto& doc=*tabs[active].response->document;
    web::TextPoint point;
    if(!textPointAt(x,y,doc,point))return false;
    const auto current=originGroup&&doc.items[point.item].selectionGroup==originGroup?
        selectionOrigin:selectionGroupRange(doc,point);
    const bool backwards=before(current.first,selectionOrigin.first);
    const auto anchor=backwards?selectionOrigin.last:selectionOrigin.first;
    const auto end=backwards?current.first:current.last;
    const bool changed=!same(doc.selectionAnchor,anchor)||!same(doc.selectionFocus,end);
    doc.selectionAnchor=anchor;
    updateSelection(doc,end);
    if(changed)InvalidateRect(window,nullptr,FALSE);
    return true;
}
void endDocumentSelection(){selectingText=false;selectionTab=0;}
void clearDocumentSelection(HWND window){
    endDocumentSelection();
    if(tabs[active].response&&tabs[active].response->document){
        auto& doc=*tabs[active].response->document;
        bool changed=doc.hasSelection||doc.findActive||doc.focusedControl!=~0u||doc.focusedLink||doc.focusedNode;
        doc.findActive=false;
        doc.hasSelection=false;
        doc.focusedControl=~0u;
        doc.focusedLink=0;
        doc.focusedNode=0;
        if(changed)InvalidateRect(window,nullptr,FALSE);
    }
}
void clearDocumentFocus(HWND window){
    if(!tabs[active].response||!tabs[active].response->document)return;
    auto& doc=*tabs[active].response->document;
    if(doc.focusedControl==~0u&&!doc.focusedLink&&!doc.focusedNode)return;
    doc.focusedControl=~0u;
    doc.focusedLink=0;
    doc.focusedNode=0;
    InvalidateRect(window,nullptr,FALSE);
}
bool selectAllDocumentText(HWND window){
    if(!tabs[active].response||!tabs[active].response->document)return false;
    auto& doc=*tabs[active].response->document;
    if(!doc.layout)return false;
    bool found=false;
    web::TextPoint first{},last{};
    for(const auto& line:doc.layout->lines)for(const auto& run:line.runs){
        if(!selectableRun(run))continue;
        auto index=size_t(run.item-doc.items.data());
        if(index>=doc.items.size())continue;
        web::TextPoint begin{unsigned(index),0},end{unsigned(index),run.range.length};
        if(!found||before(begin,first))first=begin;
        if(!found||before(last,end))last=end;
        found=true;
    }
    if(!found)return false;
    endDocumentSelection();
    doc.selectionAnchor=first;doc.selectionFocus=last;
    doc.hasSelection=!same(first,last);
    doc.findActive=false;
    if(doc.hasSelection)InvalidateRect(window,nullptr,FALSE);
    return doc.hasSelection;
}
bool copyDocumentSelection(HWND window){
    if(!tabs[active].response||!tabs[active].response->document)return false;
    const auto& doc=*tabs[active].response->document;
    if(!doc.hasSelection||!doc.layout)return false;
    auto begin=doc.selectionAnchor,end=doc.selectionFocus;
    if(before(end,begin))std::swap(begin,end);
    std::wstring copied;
    for(const auto& line:doc.layout->lines){
        std::wstring part;
        for(const auto& run:line.runs){
            if(!selectableRun(run,doc.findActive))continue;
            auto index=unsigned(run.item-doc.items.data());
            if(index<begin.item||index>end.item)continue;
            auto from=index==begin.item?begin.offset:0u;
            auto to=index==end.item?end.offset:run.range.length;
            from=std::min(from,run.range.length);to=std::min(to,run.range.length);
            auto at=run.range.startPosition+from;
            if(to<=from||at+to-from>line.text.size())continue;
            if(run.item->kind==web::Kind::Image){
                if(from==0)part.append(doc.read(run.item->imageAlt));
            }else if(run.item->whiteSpace==web::WhiteSpaceMode::NoWrap||run.item->whiteSpace==web::WhiteSpaceMode::Pre){
                for(size_t i=at;i<at+to-from;++i)part.push_back(line.text[i]==L'\u00a0'?L' ':line.text[i]);
            }else part.append(line.text,at,to-from);
        }
        if(!part.empty()){
            if(!copied.empty())copied+=L'\n';
            copied+=part;
        }
    }
    if(copied.empty())return false;
    copyText(window,std::move(copied));
    return true;
}
std::wstring documentFindQuery(){
    if(!tabs[active].response||!tabs[active].response->document)return {};
    return tabs[active].response->document->findQuery;
}
bool findDocumentText(HWND window,std::wstring query,bool backwards,bool restart){
    if(!tabs[active].response||!tabs[active].response->document)return false;
    auto& doc=*tabs[active].response->document;
    if(query.empty())query=doc.findQuery;
    if(query.empty()||query.size()>256||!doc.layout)return false;
    const bool sameQuery=query==doc.findQuery;
    const bool resume=sameQuery&&doc.findActive&&!restart;
    if(!sameQuery)doc.findQuery=query;
    if(restart)doc.findActive=false;
    auto currentStart=doc.selectionAnchor,currentEnd=doc.selectionFocus;
    if(before(currentEnd,currentStart))std::swap(currentStart,currentEnd);
    struct Match {web::TextPoint start,end;float y;};
    Match first{},last{},next{},previous{};
    bool haveFirst=false,haveNext=false,havePrevious=false;
    for(const auto& line:doc.layout->lines){
        std::wstring searchable=line.text;
        std::replace(searchable.begin(),searchable.end(),L'\u00a0',L' ');
        if(searchable.size()<query.size())continue;
        for(size_t at=0;at+query.size()<=searchable.size();++at){
            if(CompareStringOrdinal(searchable.data()+at,int(query.size()),query.data(),int(query.size()),TRUE)!=CSTR_EQUAL)continue;
            const auto finish=at+query.size();
            bool selectable=false;
            auto firstRun=std::lower_bound(line.runs.begin(),line.runs.end(),at,
                [](const auto& run,size_t position){return size_t(run.range.startPosition)+run.range.length<=position;});
            for(auto run=firstRun;run!=line.runs.end()&&run->range.startPosition<finish;++run){
                if(run->imageMarker||!run->item->visible||(run->item->flags&web::Inert)||run->item->control!=web::Control::None){selectable=false;break;}
                selectable=true;
            }
            if(!selectable)continue;
            auto mapPosition=[&](size_t position,bool isEnd,web::TextPoint& result){
                auto run=isEnd?std::lower_bound(line.runs.begin(),line.runs.end(),position,
                    [](const auto& value,size_t at){return size_t(value.range.startPosition)+value.range.length<at;}):
                    std::upper_bound(line.runs.begin(),line.runs.end(),position,
                    [](size_t at,const auto& value){return at<value.range.startPosition;});
                // upper_bound returns end for a match starting in the final run.
                if(!isEnd){if(run==line.runs.begin())return false;--run;}
                else if(run==line.runs.end())return false;
                auto begin=size_t(run->range.startPosition),end=begin+run->range.length;
                if(position<begin||position>end||(!isEnd&&position==end)||run->item->control!=web::Control::None)return false;
                auto index=size_t(run->item-doc.items.data());
                if(index>=doc.items.size())return false;
                result={unsigned(index),unsigned(position-begin)};
                return true;
            };
            Match match{};
            match.y=line.y;
            if(!mapPosition(at,false,match.start)||!mapPosition(finish,true,match.end))continue;
            if(!haveFirst){first=match;haveFirst=true;}
            last=match;
            if(resume){
                if(!backwards&&!haveNext&&before(currentEnd,match.start)){next=match;haveNext=true;}
                if(backwards&&before(match.end,currentStart)){previous=match;havePrevious=true;}
            }
        }
    }
    if(!haveFirst){
        doc.findActive=false;doc.hasSelection=false;
        doc.findQuery=std::move(query);
        InvalidateRect(window,nullptr,FALSE);
        MessageBeep(MB_ICONWARNING);
        return false;
    }
    auto match=resume?(backwards?(havePrevious?previous:last):(haveNext?next:first)):(backwards?last:first);
    doc.selectionAnchor=match.start;doc.selectionFocus=match.end;
    doc.hasSelection=!same(match.start,match.end);
    doc.findQuery=std::move(query);doc.findActive=true;
    auto& tab=tabs[active];
    int start=full?0:(header?px(bookmarksBar?128:96):0);
    RECT client{};GetClientRect(window,&client);
    int visible=std::max(0,int(client.bottom)-start);
    int top=int(std::lround(match.y*doc.layout->scale));
    if(top<tab.viewport.offset||top>tab.viewport.offset+visible-px(32))
        tab.viewport.offset=std::clamp(top-visible/3,0,tab.viewport.limit);
    InvalidateRect(window,nullptr,FALSE);
    return true;
}
std::wstring documentLink(int x,int y,bool* newContext){
    if(newContext)*newContext=false;
    auto& tab=tabs[active];
    int top=full?0:header?px(bookmarksBar?128:96):0;
    if(!tab.response||y<top||dropdown)return {};
    auto doc=tab.response->document;
    if(!doc||!doc->layout)return {};
    auto& view=*doc->layout;
    const float offset=std::min(tab.viewport.offset,tab.viewport.limit)/view.scale;
    view.syncPosition(offset);
    const float position=(y-top)/view.scale+offset;
    auto resolveLink=[&](const web::Item& item)->std::wstring{
        const web::Item* linkItem=&item;
        auto link=doc->read(linkItem->link);
        if(link.empty())for(auto node:doc->domEventPath(item.domNodeId?item.domNodeId:item.parentDomNodeId)){
            auto found=doc->linkItemsByNode.find(node);
            if(found==doc->linkItemsByNode.end()||found->second>=doc->items.size())continue;
            auto candidate=doc->read(doc->items[found->second].link);
            if(!candidate.empty()){linkItem=&doc->items[found->second];link=candidate;break;}
        }
        if(link.empty()||link.size()>4096)return {};
        std::wstring url(link);
        if((url.starts_with(L"https://")||url.starts_with(L"http://"))&&net::valid(url)){
            if(newContext)*newContext=bool(linkItem->flags&web::LinkNewContext);
            return url;
        }
        return {};
    };
    if(!view.paintPasses.empty()){
        const auto target=view.topHit(*doc,x/view.scale,position);
        return target?resolveLink(*target):std::wstring{};
    }
    for(auto& line:view.lines){
        if(view.orderedLines&&line.y>position)break;
        if(line.y>position||line.y+line.height<=position)continue;
        BOOL trailing=FALSE,inside=FALSE;
        DWRITE_HIT_TEST_METRICS hit{};
        if(FAILED(line.layout->HitTestPoint(x/view.scale-line.x,position-line.y,&trailing,&inside,&hit))||!inside)continue;
        for(auto& run:line.runs)if(run.item->pointerTarget()&&hit.textPosition>=run.range.startPosition&&
            hit.textPosition-run.range.startPosition<run.range.length&&
            view.pointVisible(*doc,run.item->domNodeId,x/view.scale,position,true)){
            if(run.item->kind==web::Kind::Image){
                const auto bounds=line.objectBounds(run);
                const float horizontal=x/view.scale;
                if(!bounds||horizontal<bounds->left+run.margin[3]||
                   horizontal>bounds->right-run.margin[1]||position<bounds->top+run.margin[0]||
                   position>bounds->bottom-run.margin[2])continue;
            }
            return resolveLink(*run.item);
        }
    }
    return {};
}
std::wstring focusedDocumentLink(POINT* clientPoint){
    auto& tab=tabs[active];
    if(!tab.response||!tab.response->document)return {};
    auto& doc=*tab.response->document;
    if(!doc.focusedLink)return {};
    for(const auto& item:doc.items){
        if(item.linkId!=doc.focusedLink||!item.link.length)continue;
        auto value=doc.read(item.link);
        if(value.empty()||value.size()>4096)return {};
        std::wstring url(value);
        if((!url.starts_with(L"https://")&&!url.starts_with(L"http://"))||!net::valid(url))return {};
        if(clientPoint&&doc.layout){
            auto& view=*doc.layout;
            for(const auto& line:view.lines){
                for(const auto& run:line.runs){
                    if(run.item->linkId!=doc.focusedLink||!run.range.length)continue;
                    UINT32 count=0;
                    if(FAILED(line.layout->HitTestTextRange(run.range.startPosition,run.range.length,
                        line.x,line.y,nullptr,0,&count))||!count)continue;
                    std::vector<DWRITE_HIT_TEST_METRICS> metrics(count);
                    if(FAILED(line.layout->HitTestTextRange(run.range.startPosition,run.range.length,
                        line.x,line.y,metrics.data(),count,&count))||!count)continue;
                    const auto& hit=metrics.front();
                    int top=full?0:(header?px(bookmarksBar?128:96):0);
                    clientPoint->x=int(std::lround((hit.left+hit.width*.5f)*view.scale));
                    clientPoint->y=top+int(std::lround((hit.top+hit.height*.5f)*view.scale))-tab.viewport.offset;
                    return url;
                }
            }
        }
        return url;
    }
    return {};
}
std::wstring documentStatusLink(int x,int y){
    auto hovered=documentLink(x,y);
    return hovered.empty()?focusedDocumentLink():hovered;
}
