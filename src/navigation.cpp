#include "ui/permissions.h"
#include "navigation.h"
#include <psapi.h>
#include <tuple>
#include <unordered_map>
#include "engine/network.h"
#include "engine/web_font.h"
#include "engine/document.h"
#include "ui/controls.h"

namespace {
bool imageReferenced(const web::Document& doc,const std::wstring& url){
    for(const auto& item:doc.items)for(auto reference:{item.image,item.backgroundImage,item.markerImage()})if(reference.length){
        auto raw=doc.read(reference);
        raw=raw.substr(0,raw.find(L'#'));
        if(raw==url)return true;
    }
    return false;
}
web::DomNodeId previousSharedSibling(const web::Document& source,const web::Document& other,
                                     web::DomNodeId node,web::DomNodeId parent){
    auto current=source.domNode(node);
    while(current&&current->previousSibling){
        auto candidate=current->previousSibling;
        auto sourceNode=source.domNode(candidate),otherNode=other.domNode(candidate);
        if(sourceNode&&sourceNode->parent==parent&&otherNode&&otherNode->parent==parent)return candidate;
        current=sourceNode;
    }
    return 0;
}
void appendSubtreeMutation(web::Document& target,const web::Document& source,web::DomMutationKind kind,
                           web::DomNodeId node,web::DomNodeId oldParent,web::DomNodeId newParent){
    web::DomMutation mutation;
    mutation.kind=kind;
    mutation.node=node;
    mutation.oldParent=oldParent;
    mutation.newParent=newParent;
    if(!source.walkDomSubtree(node,[&](const web::DomNodeRecord&){++mutation.subtreeSize;}))
        mutation.subtreeSize=0;
    target.domMutations.push_back(mutation);
}
void adoptDocument(net::Page& page,web::Document update){
    if(auto old=page.document){
        update.domMutations.clear();
        const auto maximumMutations=update.domNodes.size()+old->domNodes.size();
        const auto recentMutations=old->domMutations.size();
        update.domMutations.reserve(std::min(maximumMutations,std::max<size_t>(16,recentMutations*2)));
        for(const auto& node:update.domNodes)if(node.id){
            auto previous=old->domNode(node.id);
            if(!previous){
                // The new parent already represents this whole inserted subtree.
                if(node.parent&&!old->domNode(node.parent))continue;
                appendSubtreeMutation(update,update,web::DomMutationKind::Inserted,node.id,0,node.parent);
            }else{
                if(previous->parent!=node.parent)
                    update.domMutations.push_back({web::DomMutationKind::Reparented,node.id,previous->parent,node.parent});
                if(previous->parent==node.parent){
                    auto oldCommonPrevious=previousSharedSibling(*old,update,node.id,node.parent);
                    auto newCommonPrevious=previousSharedSibling(update,*old,node.id,node.parent);
                    if(oldCommonPrevious!=newCommonPrevious)
                        update.domMutations.push_back({web::DomMutationKind::Reordered,node.id,node.parent,node.parent,previous->previousSibling,node.previousSibling});
                }
                if(previous->fingerprint!=node.fingerprint)
                    update.domMutations.push_back({
                        previous->kind==web::DomNodeKind::Text&&node.kind==web::DomNodeKind::Text
                            ?web::DomMutationKind::TextChanged
                            :previous->kind==web::DomNodeKind::Element&&node.kind==web::DomNodeKind::Element
                                ?web::DomMutationKind::AttributesChanged:web::DomMutationKind::Updated,
                        node.id,node.parent,node.parent});
            }
        }
        for(const auto& node:old->domNodes)if(node.id&&!update.domNode(node.id)){
            // The removed parent already represents this whole removed subtree.
            if(node.parent&&!update.domNode(node.parent))continue;
            appendSubtreeMutation(update,*old,web::DomMutationKind::Removed,node.id,node.parent,0);
        }
        update.fontRevision=old->fontRevision+unsigned(!web::sameWebFontRules(*old,update));
        update.listeners=old->listeners;
        if(update.listeners)update.listeners->prune([&](auto node,auto){return !update.domNode(node);});
        update.webFonts=old->webFonts;
        update.fontLoadTimes=old->fontLoadTimes;
        update.previousLayout=old->layout?old:old->previousLayout;
        update.findQuery=old->findQuery;
        update.findActive=old->findActive;
        std::unordered_map<std::uint32_t,unsigned> controlItems,textItems;
        web::DomNodeId focusedDetails=0;
        if(old->focusedControl<old->items.size()&&old->items[old->focusedControl].summaryElement)
            focusedDetails=old->items[old->focusedControl].parentDomNodeId;
        std::unordered_map<std::uint32_t,bool> valueNodes,selectNodes,optionNodes;
        std::unordered_map<std::uint32_t,bool> checked,detailsOpen,closedDialogs;
        for(const auto& item:old->items){
            if(item.kind==web::Kind::Open&&item.detailsElement&&item.domNodeId)
                detailsOpen.try_emplace(item.domNodeId,item.detailsOpen);
            if(item.kind==web::Kind::Open&&item.dialogElement&&item.dialogClosed)
                closedDialogs.emplace(item.domNodeId,true);
            if(!item.domNodeId)continue;
            if((item.kind==web::Kind::Open&&
                (item.control==web::Control::Checkbox||item.control==web::Control::Radio))||
               (item.control==web::Control::Select&&(item.flags&web::SelectOption)))
                checked.insert_or_assign(item.domNodeId,bool(item.flags&web::Checked));
        }
        for(unsigned i=0;i<update.items.size();++i){
            const auto& item=update.items[i];
            if(focusedDetails&&item.kind==web::Kind::Open&&item.summaryElement&&item.parentDomNodeId==focusedDetails)
                update.focusedControl=i;
            if(!item.domNodeId)continue;
            if(item.control!=web::Control::None){
                controlItems.try_emplace(item.domNodeId,i);
            }
            if(item.control==web::Control::Text||item.control==web::Control::TextArea||item.control==web::Control::Range||item.control==web::Control::Color)
                valueNodes.insert_or_assign(item.domNodeId,true);
            if(item.control==web::Control::Select){
                if(item.flags&web::SelectOption)optionNodes.insert_or_assign(item.domNodeId,true);
                else selectNodes.insert_or_assign(item.domNodeId,true);
            }
            if(item.kind==web::Kind::Text)textItems.try_emplace(item.domNodeId,i);
            if(item.linkId==old->focusedLink&&item.link.length)update.focusedLink=item.linkId;
        }
        for(auto& item:update.items){
            if(item.kind==web::Kind::Open&&item.dialogElement&&closedDialogs.contains(item.domNodeId))
                item.dialogClosed=true;
            if(item.kind==web::Kind::Open&&item.detailsElement)
                if(auto found=detailsOpen.find(item.domNodeId);found!=detailsOpen.end())item.detailsOpen=found->second;
            if(!item.domNodeId)continue;
            if((item.kind==web::Kind::Open&&
                (item.control==web::Control::Checkbox||item.control==web::Control::Radio))||
               (item.control==web::Control::Select&&(item.flags&web::SelectOption))){
                if(auto found=checked.find(item.domNodeId);found!=checked.end()){
                    if(found->second)item.flags|=web::Checked;
                    else item.flags&=~web::Checked;
                }
            }
        }
        for(auto& [node,selection]:old->formFiles){
            auto found=controlItems.find(node);
            if(found!=controlItems.end()&&update.items[found->second].fileInput)
                update.formFiles.emplace(node,std::move(selection));
        }
        old->formFiles.clear();
        for(const auto& [node,value]:old->formValues)
            if(node&&valueNodes.contains(node))update.formValues.emplace(node,value);
        for(const auto& [select,option]:old->formSelections)
            if(select&&option&&selectNodes.contains(select)&&optionNodes.contains(option))
                update.formSelections.emplace(select,option);
        if(!focusedDetails&&old->focusedControl<old->items.size()){
            auto node=old->items[old->focusedControl].domNodeId;
            if(auto found=controlItems.find(node);node&&found!=controlItems.end())update.focusedControl=found->second;
        }
        update.focusedNode=0;
        if(old->focusedNode){
            auto found=std::find_if(update.items.begin(),update.items.end(),[&](const web::Item& item){
                return item.domNodeId==old->focusedNode&&item.kind==web::Kind::Open&&item.control==web::Control::None&&
                       !item.linkId&&item.hasTabIndex&&item.tabIndex>=0;
            });
            if(found!=update.items.end())update.focusedNode=old->focusedNode;
        }
        if(old->hasSelection&&old->selectionAnchor.item<old->items.size()&&old->selectionFocus.item<old->items.size()){
            auto anchor=old->items[old->selectionAnchor.item].domNodeId;
            auto focus=old->items[old->selectionFocus.item].domNodeId;
            auto a=textItems.find(anchor),f=textItems.find(focus);
            if(anchor&&focus&&a!=textItems.end()&&f!=textItems.end()){
                update.selectionAnchor={a->second,unsigned(std::min<size_t>(old->selectionAnchor.offset,update.read(update.items[a->second].text).size()))};
                update.selectionFocus={f->second,unsigned(std::min<size_t>(old->selectionFocus.offset,update.read(update.items[f->second].text).size()))};
                update.hasSelection=true;
            }
        }
        for(auto& [url,image]:old->images)
            if(imageReferenced(update,url))update.images.emplace(url,image);
        // A retained prior layout needs its image refs for exact-input comparison.
        if(!old->layout)old->images.clear();
    }
    update.renderDirty&=~web::StyleDirty;
    page.document=std::make_shared<web::Document>(std::move(update));
    page.eagerImagesPending=page.document->meta.html;
}
void requestEagerImages(const Tab& tab){
    auto& page=*tab.response;
    if(!page.eagerImagesPending)return;
    page.eagerImagesPending=false;
    page.hasLazyImages=false;
    const auto& items=page.document->items;
    std::vector<unsigned> needed;
    for(unsigned index=0;index<items.size();++index){
        const auto& item=items[index];
        if(item.kind!=web::Kind::Open&&item.kind!=web::Kind::Image)continue;
        if(item.lazyImage&&item.image.length)page.hasLazyImages=true;
        if(item.backgroundImage.length||item.markerImage().length||(item.image.length&&!item.lazyImage))needed.push_back(index);
    }
    if(!needed.empty())net::requestImages(tab.response,tab.privateMode,needed);
}
void release(Tab& t){
    if(t.response)t.response->cancel.request_stop();
    t.response.reset();
    t.load={};
    t.worker.reset();
    t.received=false;
    t.permissions.clear();
}
void trim(HWND w,bool reserve){
    size_t total=0,live=0,cache=0;
    PROCESS_MEMORY_COUNTERS_EX mem{};
    GetProcessMemoryInfo(GetCurrentProcess(),(PROCESS_MEMORY_COUNTERS*)&mem,sizeof(mem));
    total=mem.PrivateUsage;
    std::vector<int> victims;
    for(int i=0;i<count();++i){
        auto& t=tabs[i];
        if(t.worker){++live;total+=t.worker->committed();}
        cache+=t.preview.capacity()*sizeof(unsigned);
        if(i!=active&&(t.worker||t.preview.capacity())) victims.push_back(i);
    }
    net::adapt(total);
    bool pressure=total>=(net::pressureMiB<<20);
    if(pressure)browser().events.emit({EventType::Pressure,0});
    if(!pressure&&live+reserve<=int(budget::workers)&&cache<=(budget::previews*budget::MiB)) return;
    auto rank=[](const Tab& t){return std::tuple(t.pinned||t.showSound,bool(t.load),t.used);};
    std::sort(victims.begin(),victims.end(),[&](int a,int b){
        return rank(tabs[a])<rank(tabs[b]);
    });
    for(int i:victims){
        auto& t=tabs[i];
        if(pressure||cache>(budget::previews*budget::MiB)){
            cache-=t.preview.capacity()*sizeof(unsigned);
            std::vector<unsigned>().swap(t.preview);
        }
        if(t.worker&&(pressure||live+reserve>int(budget::workers))){
            sleepTab(w,i);
            --live;
        }
    }
}
void startLoading(HWND w,bool bypassCache=false){
    auto& t=tabs[active];
    release(t);
    if(auto fragment=t.location.find(L'#');fragment!=t.location.npos&&t.viewport.offset==0){
        t.pendingFragmentNavigation=true;
        t.pendingFragment=t.location.substr(fragment+1);
    }else{
        t.pendingFragmentNavigation=false;
        t.pendingFragment.clear();
    }
    // Keep the offset on reload or wake. Layout will clamp it to the new document.
    t.viewport.measuredWidth=0;
    t.viewport.wheelRemainder=0;
    t.viewport.limit=0;
    t.crashed=false;
    auto& ticking=browser().ticking;
    auto now=GetTickCount64();
    if(!t.location.empty()&&!t.location.starts_with(L"about:")){
        t.load.started=now;
        trim(w,true);
        const bool network=net::external(t.location);
        auto method=std::move(t.requestMethod);
        auto body=std::move(t.requestBody);
        auto encoding=t.requestEncoding;
        t.requestEncoding=web::FormEncoding::Url;
        t.requestMethod=L"GET";
        t.requestBody.clear();
        const float imageDensity=(dpi/96.f)*(t.zoom/100.f);
        const float imageViewport=std::max(1.f,width/imageDensity);
        RECT client{};
        GetClientRect(w,&client);
        const int contentTop=full?0:header?px(bookmarksBar?128:96):0;
        const float imageViewportHeight=std::max(1.f,(client.bottom-contentTop)/imageDensity);
        t.worker=web::launch(t.uid,t.location,network,imageDensity,imageViewport,imageViewportHeight);
        if(!t.worker){
            t.load={};t.crashed=true;
            browser().events.emit({EventType::Crashed,t.uid});
            InvalidateRect(w,nullptr,FALSE);
            return;
        }
        if(network){
            if(!t.cache)t.cache=std::make_shared<net::TabCache>();
            t.response=net::fetch(t.location,t.privateMode,t.worker,t.cache,std::move(method),std::move(body),bypassCache,encoding);
        }
        t.load.request=t.worker;
        t.load.fraction=.04f;
        if(!ticking){
            browser().timerPeriod=IsIconic(w)?250:30;
            ticking=SetTimer(w,loadingTimer,browser().timerPeriod,nullptr)!=0;
        }
        if(!ticking){release(t);t.crashed=true;browser().events.emit({EventType::Crashed,t.uid});}
        else browser().events.emit({EventType::Started,t.uid});
    }
    refresh(w);
}
}
void scheduleEngines(HWND w,web::Time now){
    bool hidden=IsIconic(w);
    bool background=hidden||GetForegroundWindow()!=w;
    bool foregroundLoad=false,anyLoad=false;
    for(int i=0;i<count();++i){
        auto& t=tabs[i];
        if(!t.worker)continue;
        bool inactive=i!=active;
        t.worker->background(inactive||background);
        if(!inactive)t.backgroundSince=0;
        else if(!t.backgroundSince)t.backgroundSince=now;
        else if(now>=t.backgroundSince+45ull*60000&&!t.pinned&&!t.showSound&&!t.load){
            sleepTab(w,i);
            continue;
        }
        anyLoad|=bool(t.load);
        foregroundLoad|=!inactive&&bool(t.load);
    }
    if(browser().ticking&&!anyLoad){
        KillTimer(w,loadingTimer);
        browser().ticking=false;
        browser().timerPeriod=0;
    }
    if(browser().ticking&&anyLoad){
        auto delay=hidden?250:(!foregroundLoad||background)?100:30;
        if(browser().timerPeriod!=delay&&SetTimer(w,loadingTimer,delay,nullptr))browser().timerPeriod=delay;
    }
}
void maintainEngines(HWND w){
    for(auto& t:tabs)if(t.worker&&t.response&&t.response->waitingIcon&&t.worker->collectIcon(t.response->icon)){
        t.response->waitingIcon=false;
        refresh(w);
    }
    for(auto& t:tabs)if(t.worker&&t.response&&t.response->document){
        web::Document update;
        if(t.worker->collect(update)){
            adoptDocument(*t.response,std::move(update));
            if(t.uid==tabs[active].uid)invalidateDocumentUpdate(w,*t.response->document);
        }
    }
    for(auto& t:tabs)if(t.response&&t.response->document){
        auto& response=*t.response;
        auto& doc=*response.document;
        const auto fontRevision=doc.fontRevision;
        net::updateFonts(t.response,t.privateMode);
        bool changed=doc.fontRevision!=fontRevision;
        {
            std::lock_guard lock(response.imageGuard);
            for(auto& image:response.images)if(image.ready&&!image.consumed){
                image.consumed=true;
                if(!imageReferenced(doc,image.url)){
                    // An old snapshot occupied a slot until this request finished.
                    response.eagerImagesPending=true;
                }else if(image.decoded&&image.decoded->width&&image.decoded->height){
                    doc.images[image.url]=std::move(image.decoded);
                    changed=true;
                }
            }
        }
        if(changed){
            doc.invalidateLayout();
            if(t.uid==tabs[active].uid)InvalidateRect(w,nullptr,FALSE);
        }
        requestEagerImages(t);
        if(response.hasLazyImages&&t.uid==tabs[active].uid&&doc.layout){
            RECT client{};GetClientRect(w,&client);
            int contentTop=full?0:header?px(bookmarksBar?128:96):0;
            float scale=(dpi/96.f)*(t.zoom/100.f);
            auto lazy=visibleLazyImages(doc,float(t.viewport.offset),float(std::max(0L,client.bottom-contentTop)),scale);
            if(!lazy.empty())net::requestImages(t.response,t.privateMode,lazy,true);
        }
    }
    for(auto& t:tabs) if(t.worker&&!t.worker->alive()){
        release(t);
        t.crashed=true;
        if(t.uid==tabs[active].uid) permissions::dismiss();
        browser().events.emit({EventType::Crashed,t.uid});
        InvalidateRect(w,nullptr,FALSE);
    }
    scheduleEngines(w);
    trim(w,false);
}
void tickLoads(HWND w,web::Time now){
    bool pending=false;
    Strip strip;
    for(int i=0;i<count();++i){
        auto& load=tabs[i].load;
        if(!load) continue;
        auto& t=tabs[i];
        if(t.worker&&!t.received&&t.worker->progress()){
            t.received=true;
            permissions::receive(w,i,t.worker->requested());
        }
        load.fraction=t.worker?std::max(.04f,t.worker->progress()/1000.f):1.f;
        if(t.response){
            auto& p=*t.response;
            bool done=p.done.load();
            load.fraction=done?1.f:std::max(.04f,p.percent/100.f);
            web::Document update;
            if(t.worker->collect(update)){
                adoptDocument(p,std::move(update));
                if(i==active)invalidateDocumentUpdate(w,*p.document);
            }
            if(done&&!p.bytes.empty()){
                if(p.document&&p.document->meta.pendingStyles){
                    if(!p.stylesDeadline)p.stylesDeadline=now+60000;
                    net::requestStyles(t.response,t.privateMode);
                    if(now>=p.stylesDeadline)net::finishStyles(p);
                }
                if(p.document&&p.document->meta.complete){
                    auto& doc=*p.document;
                    if(doc.meta.html){
#ifdef BROWSER_SMOKE_TEST
                        auto live=_wgetenv(L"NANOBYTE_COMPARE_SOURCE");
                        const size_t sourceLimit=live&&!wcscmp(live,L"1")?web::htmlLimit:256*1024;
#else
                        constexpr size_t sourceLimit=256*1024;
#endif
                        p.sourceLimited=p.truncated||p.bytes.size()>sourceLimit;
                        p.source.assign(p.bytes,0,sourceLimit);
                        doc.meta.limited|=p.truncated;
                        if(!doc.icon.empty())p.waitingIcon=net::requestIcon(t.response,doc.icon,t.privateMode);
                        requestEagerImages(t);
                        net::updateFonts(t.response,t.privateMode);
                    }else if(!doc.items.empty()){
                        p.body=doc.read(doc.items.front().text);
                        if(p.truncated)p.body+=L"\n\n[Preview limited to 64 KiB]";
                        p.document.reset();
                    }
                    std::string().swap(p.bytes);
                    refresh(w);
                // Stylesheets have their own deadline. Leave time to publish
                // the final document after supplying the timeout fallback.
                }else if(now>(p.stylesDeadline?p.stylesDeadline+5000:load.started+60000)||!t.worker->alive()){
                    release(t);t.crashed=true;
                    browser().events.emit({EventType::Crashed,t.uid});
                    InvalidateRect(w,nullptr,FALSE);
                    continue;
                }else load.fraction=.98f;
            }
            if(done&&p.bytes.empty()&&p.document&&!p.document->meta.complete)p.document.reset();
            if(!done&&now-load.started>60000){
                p.cancel.request_stop();
                t.response=std::make_shared<net::Page>();
                t.response->failed=true;
                t.response->title=L"Network timeout";
                t.response->done=true;
                load.fraction=1;
            }
        }
        if(!t.response&&now-load.started>15000&&load.fraction<1){
            release(t);t.crashed=true;
            browser().events.emit({EventType::Crashed,t.uid});
            InvalidateRect(w,nullptr,FALSE);
            continue;
        }
        if(load.fraction>=1.f){
            load={};
            if(t.response&&i==active) InvalidateRect(w,nullptr,FALSE);
            browser().events.emit({EventType::Ready,t.uid});
        }
        else pending=true;
        if(i==active&&!IsIconic(w)){
            RECT status{};
            GetClientRect(w,&status);
            status.top=std::max<LONG>(0,status.bottom-px(24));
            status.right=std::min<LONG>(status.right,px(240));
            InvalidateRect(w,&status,FALSE);
        }
        if(!header||IsIconic(w)) continue;
        if(i==active){
            RECT bar{0,px(91),addressEnd,px(96)};
            InvalidateRect(w,&bar,FALSE);
        }
        if(!stripMap.empty()){refresh(w);continue;}
        if((animations||!load)&&i>=first&&i<first+strip.visible){
            int left=strip.left+(i-first)*strip.step;
            RECT icon{left,px(12),left+px(32),px(35)};
            InvalidateRect(w,&icon,FALSE);
        }
    }
    if(!pending){
        KillTimer(w,loadingTimer);
        browser().ticking=false;
        browser().timerPeriod=0;
    }
}
void stopLoading(HWND w){
    release(tabs[active]);
    permissions::dismiss();
    browser().events.emit({EventType::Stopped,tabs[active].uid});
    tickLoads(w,GetTickCount64());
    InvalidateRect(w,nullptr,FALSE);
    refresh(w);
}
void reloadPage(HWND w,bool bypassCache){
    if(bypassCache){
        const auto& tab=tabs[active];
        net::clearSiteCache(tab.location,tab.privateMode,tab.cache);
        if(tab.response&&tab.response->done&&tab.response->url!=tab.location)
            net::clearSiteCache(tab.response->url,tab.privateMode,tab.cache);
    }
    InvalidateRect(w,nullptr,FALSE);
    startLoading(w,bypassCache);
    showInternal(w);
    permissions::navigated(w);
}

std::wstring encoded(std::wstring text){
    std::string bytes(text.size()*4,0);
    int n=WideCharToMultiByte(CP_UTF8,0,text.data(),text.size(),bytes.data(),bytes.size(),nullptr,nullptr);
    std::wstring out;
    for(int i=0;i<n;++i){
        unsigned char c=bytes[i];
        if(isalnum(c)||c=='-'||c=='_'||c=='.') out+=wchar_t(c);
        else{ wchar_t b[4]; swprintf(b,4,L"%%%02X",unsigned(c)); out+=b; }
    }
    return out;
}
std::wstring searchUrl(std::wstring q){
    constexpr LPCWSTR urls[]={L"https://www.google.com/search?q=",L"https://www.bing.com/search?q=",L"https://duckduckgo.com/?q="};
    int provider=engine;
    for(int i=0;i<3;i++) if(q.starts_with(i==0?L"!g ":i==1?L"!b ":L"!d ")){
        provider=i; q.erase(0,3); break;
    }
    if(provider>=3){
        auto url=appearance::providers[provider-3].second;
        url.replace(url.find(L"%s"),2,encoded(q));
        return url;
    }
    return urls[provider]+encoded(q);
}
void navigate(HWND w,std::wstring url,bool record,std::wstring method,std::string body,web::FormEncoding encoding){
    if(url.empty()||url.size()>32767||(method!=L"GET"&&method!=L"POST")||body.size()>web::formLimit)return;
    auto& t=tabs[active];
    auto withoutFragment=[](const std::wstring& value){
        auto fragment=value.find(L'#');
        return std::wstring_view(value).substr(0,fragment);
    };
    const auto oldFragment=t.location.find(L'#');
    const auto newFragment=url.find(L'#');
    const bool sameDocument=method==L"GET"&&body.empty()&&t.response&&t.response->document&&
        (oldFragment!=t.location.npos||newFragment!=url.npos)&&
        !withoutFragment(t.location).empty()&&
        (withoutFragment(t.location)==withoutFragment(url)||
         (t.response->done.load()&&!t.response->url.empty()&&
          withoutFragment(t.response->url)==withoutFragment(url)));
    if(sameDocument){
        if(record&&url!=t.location){
            t.back.push_back(t.location);
            if(t.back.size()>100)t.back.erase(t.back.begin());
            t.forward.clear();
        }
        t.location=url;
        t.address=url;
        t.pendingFragmentNavigation=true;
        t.pendingFragment=newFragment==url.npos?L"":url.substr(newFragment+1);
        t.googleSearch=false;
        activate(w,active);
        SetFocus(w);
        InvalidateRect(w,nullptr,FALSE);
        refresh(w);
        return;
    }
    if(record&&url!=t.location){
        t.back.push_back(t.location);
        if(t.back.size()>100) t.back.erase(t.back.begin());
        t.forward.clear();
    }
    t.preview.clear();
    t.viewport={};
    t.sleeping=false;
    t.location=url;
    t.address=url;
    t.requestMethod=std::move(method);
    t.requestBody=std::move(body);
    t.requestEncoding=encoding;
    t.googleSearch=false;
    activate(w,active);
    SetFocus(w);
    reloadPage(w);
}
void travel(HWND w,bool reverse){
    auto& t=tabs[active];
    auto& from=reverse?t.back:t.forward;
    if(from.empty()) return;
    (reverse?t.forward:t.back).push_back(t.location);
    auto url=from.back();
    from.pop_back();
    navigate(w,url.empty()?L"about:newtab":url,false);
}
std::wstring cleanUrl(std::wstring url){
    size_t q=url.find(L'?');
    if(q==url.npos) return url;
    auto end=url.find(L'#');
    if(end<q) return url;
    std::wstring out=url.substr(0,q);
    std::wistringstream in(url.substr(q+1,end-q-1));
    std::wstring part;
    bool first=true;
    while(std::getline(in,part,L'&')){
        auto key=part.substr(0,part.find(L'='));
        for(auto& c:key) c=towlower(c);
        if(key.starts_with(L"utm_")||key==L"fbclid"||key==L"gclid"||key==L"msclkid") continue;
        out+=first?L"?":L"&"; first=false; out+=part;
    }
    return end==url.npos?out:out+url.substr(end);
}
void copyText(HWND w,std::wstring text){
    if(!OpenClipboard(w)) return;
    size_t n=(text.size()+1)*sizeof(wchar_t);
    auto mem=GlobalAlloc(GMEM_MOVEABLE,n);
    if(auto p=GlobalLock(mem)){
        memcpy(p,text.c_str(),n); GlobalUnlock(mem);
        EmptyClipboard();
        if(!SetClipboardData(CF_UNICODETEXT,mem)) GlobalFree(mem);
    }else if(mem) GlobalFree(mem);
    CloseClipboard();
}
