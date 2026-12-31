#include <chrono>
#include <unordered_set>
#include "markup_urls.h"
#include "frame_data.h"
#include "html_time.h"
#include "html_input.h"
#include "html_radio.h"
#include "html_color.h"
#include "inline_svg.h"
#include "css_rules.h"
#include <lexbor/dom/interface.h>
#include <lexbor/dom/interfaces/processing_instruction.h>
#include <algorithm>
#include <charconv>
#include <limits>

namespace web::markup {
namespace {
bool blankTarget(Name value){
    auto target=lower(value);
    auto first=target.find_first_not_of(" \t\r\n\f");
    return first!=target.npos&&target.substr(first,target.find_last_not_of(" \t\r\n\f")-first+1)=="_blank";
}
Name tag(Element* element){
    size_t n=0;
    auto value=lxb_dom_element_local_name(element,&n);
    return str(value,n);
}
void appendOptionText(lxb_dom_node_t* node,std::string& value,unsigned depth=0){
    if(!node||depth>domDepthLimit)return;
    if(node->type==LXB_DOM_NODE_TYPE_TEXT){
        auto& data=lxb_dom_interface_character_data(node)->data;
        value.append(str(data.data,data.length));
        return;
    }
    for(auto child=node->first_child;child;child=child->next)appendOptionText(child,value,depth+1);
}
FormEncoding formEncoding(Name value){
    auto type=lower(value);
    if(type=="multipart/form-data")return FormEncoding::Multipart;
    if(type=="text/plain")return FormEncoding::Plain;
    return FormEncoding::Url;
}
std::string optionText(lxb_dom_node_t* option){
    std::string raw,result;
    appendOptionText(option,raw);
    bool pendingSpace=false;
    for(unsigned char c:raw){
        if(c==' '||c=='\t'||c=='\r'||c=='\n'||c=='\f'){
            pendingSpace=!result.empty();
            continue;
        }
        if(pendingSpace)result+=' ';
        pendingSpace=false;
        result+=char(c);
    }
    return result;
}
struct ListCounter {
    bool ordered;
    long long next;
    int step;
};
long long listInteger(Name input,long long fallback){
    const auto start=input.find_first_not_of(" \r\n\t\f");
    if(start==input.npos)return fallback;
    input.remove_prefix(start);
    if(input.starts_with('+'))input.remove_prefix(1);
    long long number=0;
    auto parsed=std::from_chars(input.data(),input.data()+input.size(),number);
    return parsed.ec==std::errc{}?std::clamp(number,-2147483648LL,2147483647LL):fallback;
}
struct Tree {
    Writer writer;
    Urls urls;
    std::unordered_map<const lxb_dom_node_t*,std::uint32_t>& domIds;
    std::uint32_t& nextDomId;
    std::vector<std::uint8_t> domRecorded;
    MediaViewport viewport;
    size_t svgRemaining=96u<<10;
    size_t frameBytes=512u<<10;
    unsigned frameCount=0;
    RadioGroups<unsigned> checkedRadios;
    bool hasContentPolicy=false;
    bool embedded=false;
    const FrameInputs* frames=nullptr;
    std::unordered_map<std::wstring,std::unique_ptr<Urls>> stylesheetUrls;
    bool space=false,atStart=true,baseFound=false,targetFound=false,defaultBlank=false;
    Name icon;
    std::unordered_set<Name> expandedGroups;
    unsigned nodes=0,implicitLabels=0;
    std::unordered_map<lxb_dom_node_t*,lxb_dom_node_t*> firstLegends;
    std::unordered_map<lxb_dom_node_t*,unsigned> formNumbers;
    std::unordered_map<std::string,lxb_dom_node_t*> formsById;
    static void hashBytes(std::uint64_t& hash,const lxb_char_t* value,size_t length){
        for(size_t i=0;i<length;++i){hash^=value[i];hash*=1099511628211ull;}
        hash^=0xff;hash*=1099511628211ull;
    }
    static void hashNumber(std::uint64_t& hash,std::uint64_t value){
        for(unsigned i=0;i<8;++i){hash^=std::uint8_t(value>>(i*8));hash*=1099511628211ull;}
    }
    static std::uint64_t domFingerprint(const lxb_dom_node_t* node){
        std::uint64_t hash=14695981039346656037ull;
        hashNumber(hash,node->type);
        if(node->type==LXB_DOM_NODE_TYPE_ELEMENT){
            hashNumber(hash,node->ns);hashNumber(hash,node->local_name);
            std::uint64_t attributeXor=0,attributeSum=0;
            std::uint32_t attributeCount=0;
            for(auto attribute=lxb_dom_element_first_attribute(lxb_dom_interface_element(const_cast<lxb_dom_node_t*>(node)));
                attribute;attribute=lxb_dom_element_next_attribute(attribute)){
                size_t nameLength=0,valueLength=0;
                auto name=lxb_dom_attr_qualified_name(attribute,&nameLength);
                auto value=lxb_dom_attr_value(attribute,&valueLength);
                std::uint64_t item=14695981039346656037ull;
                hashNumber(item,nameLength);hashBytes(item,name,nameLength);
                hashNumber(item,valueLength);hashBytes(item,value,valueLength);
                item^=item>>30;item*=0xbf58476d1ce4e5b9ull;
                item^=item>>27;item*=0x94d049bb133111ebull;item^=item>>31;
                attributeXor^=item;
                attributeSum+=item;
                ++attributeCount;
            }
            hashNumber(hash,attributeCount);hashNumber(hash,attributeXor);hashNumber(hash,attributeSum);
        }else if(node->type==LXB_DOM_NODE_TYPE_TEXT||node->type==LXB_DOM_NODE_TYPE_COMMENT||
                 node->type==LXB_DOM_NODE_TYPE_CDATA_SECTION||
                 node->type==LXB_DOM_NODE_TYPE_PROCESSING_INSTRUCTION){
            const auto& data=lxb_dom_interface_character_data(const_cast<lxb_dom_node_t*>(node))->data;
            hashBytes(hash,data.data,data.length);
            if(node->type==LXB_DOM_NODE_TYPE_PROCESSING_INSTRUCTION){
                size_t targetLength=0;
                auto target=lxb_dom_processing_instruction_target(
                    lxb_dom_interface_processing_instruction(const_cast<lxb_dom_node_t*>(node)),&targetLength);
                hashNumber(hash,targetLength);
                hashBytes(hash,target,targetLength);
            }
        }
        return hash;
    }
    static DomNodeKind domNodeKind(const lxb_dom_node_t* node){
        if(node->type==LXB_DOM_NODE_TYPE_ELEMENT)return DomNodeKind::Element;
        if(node->type==LXB_DOM_NODE_TYPE_TEXT)return DomNodeKind::Text;
        if(node->type==LXB_DOM_NODE_TYPE_DOCUMENT)return DomNodeKind::Document;
        return DomNodeKind::Other;
    }
    Tree(Packet& packet,Name url,MediaViewport view,
         std::unordered_map<const lxb_dom_node_t*,std::uint32_t>& ids,std::uint32_t& nextId):
        writer{packet},urls(url),domIds(ids),nextDomId(nextId),domRecorded(domNodeLimit+1),
        viewport(view){
        writer.viewport=view;
        writer.resolveUrl=[this](Name reference,std::wstring_view base){
            if(base.empty())return urls.target(reference);
            auto key=std::wstring(base);
            auto found=stylesheetUrls.find(key);
            if(found==stylesheetUrls.end())
                found=stylesheetUrls.emplace(key,std::make_unique<Urls>(utf8(base))).first;
            return found->second->target(reference);
        };
    }
    DomNodeId domId(const lxb_dom_node_t* node) const{
        if(!node)return 0;
        auto found=domIds.find(node);
        return found!=domIds.end()&&domRecorded[found->second]?found->second:0;
    }
    std::uint32_t domParentId(const lxb_dom_node_t* node){
        auto parent=node?node->parent:nullptr;
        return parent&&(parent->type==LXB_DOM_NODE_TYPE_ELEMENT||parent->type==LXB_DOM_NODE_TYPE_DOCUMENT)?domId(parent):0;
    }
    // Emit in tree order. IDs survive snapshots, but a new node may precede an older one.
    DomNodeId indexDomAndForms(lxb_dom_node_t* node,DomNodeId parent=0,DomNodeId previous=0,
                               unsigned depth=0,bool formsAllowed=true){
        auto& packet=writer.out;
        if(!node||depth>domDepthLimit+1||packet.meta.domCount>=domNodeLimit)return 0;
        auto found=domIds.find(node);
        if(found==domIds.end()){
            if(nextDomId>domNodeLimit)return 0;
            found=domIds.emplace(node,nextDomId++).first;
        }
        const auto nodeId=found->second;
        domRecorded[nodeId]=1;
        packet.domNodes[packet.meta.domCount++]={nodeId,parent,domFingerprint(node),domNodeKind(node),previous};
        bool childFormsAllowed=formsAllowed;
        if(node->type==LXB_DOM_NODE_TYPE_ELEMENT){
            auto element=lxb_dom_interface_element(node);
            auto name=tag(element);
            if(name=="meta"&&lower(trim(attr(element,"http-equiv")))=="content-security-policy")
                hasContentPolicy=true;
            if(name=="base"&&node->ns==LXB_NS_HTML){
                if(!baseFound&&lxb_dom_element_has_attribute(element,bytes("href"),4)){
                    baseFound=true;
                    urls.setBase(attr(element,"href"));
                }
                if(!targetFound&&lxb_dom_element_has_attribute(element,bytes("target"),6)){
                    targetFound=true;
                    auto target=attr(element,"target");
                    defaultBlank=blankTarget(target)||target.find_first_of("\t\r\n<")!=Name::npos;
                }
            }
            if(name=="head"||name=="script"||name=="style"||name=="template"||
               name=="title"||name=="link"||name=="base"||name=="meta"||name=="svg"||name=="iframe")
                childFormsAllowed=false;
            if(name=="form"&&formsAllowed){
                auto id=nodeId;
                formNumbers.emplace(node,id);
                auto name=attr(element,"id");
                if(!name.empty())formsById.try_emplace(std::string(name),node);
            }
        }
        DomNodeId sibling=0;
        for(auto child=node->first_child;child;child=child->next){
            sibling=indexDomAndForms(child,nodeId,sibling,depth+1,childFormsAllowed);
            if(!sibling)break;
        }
        return nodeId;
    }
    bool opensNewContext(Element* element)const{
        return lxb_dom_element_has_attribute(element,bytes("target"),6)?
            blankTarget(attr(element,"target")):defaultBlank;
    }
    void bindForm(Item& item,lxb_dom_node_t* node,unsigned id){
        auto element=lxb_dom_interface_element(node);
        item.formId=id;
        item.formAction={};
        auto method=lower(attr(element,"method"));
        item.formPost=method=="post";
        item.formDialog=method=="dialog";
        item.formEncoding=formEncoding(attr(element,"enctype"));
        item.formValid=true;
        item.flags&=~(FormNewContext|NoValidate);
        if(lxb_dom_element_has_attribute(element,bytes("novalidate"),10))item.flags|=NoValidate;
        if(opensNewContext(element))item.flags|=FormNewContext;
        auto action=attr(element,"action");
        if(!action.empty()){
            auto target=urls.target(action);
            item.formValid=!target.empty();
            if(item.formValid)item.formAction=writer.putUrl(target);
        }
    }
    lxb_dom_node_t* firstLegend(lxb_dom_node_t* fieldset){
        auto [entry,inserted]=firstLegends.try_emplace(fieldset,nullptr);
        if(inserted)for(auto child=fieldset->first_child;child;child=child->next){
            if(child->type==LXB_DOM_NODE_TYPE_ELEMENT&&tag(lxb_dom_interface_element(child))=="legend"){
                entry->second=child;break;
            }
        }
        return entry->second;
    }
    bool disabledByFieldset(lxb_dom_node_t* node){
        for(auto ancestor=node->parent;ancestor;ancestor=ancestor->parent){
            if(ancestor->type!=LXB_DOM_NODE_TYPE_ELEMENT)continue;
            auto fieldset=lxb_dom_interface_element(ancestor);
            if(tag(fieldset)!="fieldset"||!lxb_dom_element_has_attribute(fieldset,bytes("disabled"),8))continue;
            auto legend=firstLegend(ancestor);
            bool exempt=false;
            for(auto current=node;current&&current!=ancestor;current=current->parent)
                if(current==legend){exempt=true;break;}
            if(!exempt)return true;
        }
        return false;
    }
    void emitText(Item item,Name value){
        std::string text;
        auto mode=item.whiteSpace;
        if(mode==WhiteSpaceMode::Pre||mode==WhiteSpaceMode::PreWrap||mode==WhiteSpaceMode::BreakSpaces){
            if(space&&!atStart)text+=' ';
            text+=value;
            space=false;
            if(!value.empty())atStart=value.back()=='\n'||value.back()=='\r';
        }else if(mode==WhiteSpaceMode::PreLine){
            for(size_t i=0;i<value.size();++i){
                char c=value[i];
                if(c=='\r'||c=='\n'||c=='\f'){
                    if(c=='\r'&&i+1<value.size()&&value[i+1]=='\n')++i;
                    text+='\n';space=false;atStart=true;
                }else if(c==' '||c=='\t')space=!atStart;
                else{
                    if(space)text+=' ';
                    space=false;atStart=false;text+=c;
                }
            }
        }else for(char c:value){
            if(c==' '||c=='\n'||c=='\r'||c=='\t'||c=='\f'){space=!atStart;continue;}
            if(space)text+=' ';
            space=atStart=false;
            text+=c;
        }
        if(!text.empty()){
            item.kind=Kind::Text;
            auto rendered=wide(text);
            if(mode==WhiteSpaceMode::NoWrap||mode==WhiteSpaceMode::Pre)
                std::replace(rendered.begin(),rendered.end(),L' ',L'\u00a0');
            item.text=writer.put(rendered);
            writer.emit(item);
        }
    }

    void emitPseudoText(Element* element,const Item& host,GeneratedPart part,long long number){
        auto generated=generatedPresentation(writer,element,part,host,number);
        if(!generated.content||generated.display==GeneratedDisplay::None)return;
        auto& item=generated.style;
        item.flags|=host.flags&Inert;
        item.elementId={};
        item.namedAnchor=false;
        item.hasTabIndex=false;
        item.marker={};
        item.listItem=false;
        if(generated.display==GeneratedDisplay::Inline){
            if(!generated.content->empty())emitText(item,utf8(*generated.content));
            return;
        }

        Item box;
        box.kind=Kind::Open;
        box.parentDomNodeId=host.domNodeId;
        box.inlineBlock=generated.display==GeneratedDisplay::InlineBlock;
        box.visible=item.visible;
        box.pointerEvents=item.pointerEvents;
        box.flags=item.flags&(Inert|Rtl|AutoDirection|Center|Right|Left|Justify|AlignEnd|BorderBox|AutoLeft|AutoRight);
        box.size=item.size;
        box.width=item.width;
        box.height=item.height;
        box.background=item.background;
        box.border=item.border;
        box.borderColor=item.borderColor;
        box.borderRadius=item.borderRadius;
        box.borderRadiusPercent=item.borderRadiusPercent;
        box.outline=item.outline;
        box.link=item.link;
        box.linkId=item.linkId;
        std::copy(std::begin(item.padding),std::end(item.padding),std::begin(box.padding));
        std::copy(std::begin(item.margin),std::end(item.margin),std::begin(box.margin));
        if(box.inlineBlock&&space&&!atStart){
            Item gap=item;
            gap.kind=Kind::Text;
            gap.text=writer.put(L" ");
            if(!writer.emit(gap))return;
        }
        if(!writer.emit(box))return;
        atStart=true;
        space=false;
        if(!generated.content->empty())emitText(item,utf8(*generated.content));
        box.kind=Kind::Close;
        writer.emit(box);
        atStart=!box.inlineBlock;
        space=false;
    }

    Style computeStyle(Element* element,Name name,const Item& parent,bool embeddedObject=false){
        const auto started=std::chrono::steady_clock::now();
        auto style=compute(writer,element,name,parent,embeddedObject);
        writer.out.meta.styleMicros+=std::chrono::duration_cast<std::chrono::microseconds>(
            std::chrono::steady_clock::now()-started).count();
        return style;
    }

    bool staticFrame(Name source,const Item& host){
        if(embedded||source.empty()||source.size()>frameBytes||frameCount>=16)return false;
        frameBytes-=source.size();
        ++frameCount;
        auto destroy=[](lxb_html_document_t* d){
            lxb_style_destroy(d);
            lxb_html_document_destroy(d);
        };
        std::unique_ptr<lxb_html_document_t,decltype(destroy)> child(lxb_html_document_create(),destroy);
        if(!child)return false;
        lxb_html_document_scripting_set(child.get(),false);
        if(lxb_style_init(child.get())||lxb_html_document_parse(child.get(),bytes(source),source.size()))return false;
        auto root=lxb_dom_document_element(&child->dom_document);
        if(!root)return false;
        const float vw=float(viewport.width),vh=float(viewport.height);
        float width=resolveBoxLength(host.width,vw,vw,vh,-1);
        float height=resolveBoxLength(host.height,vh,vw,vh,-1);
        if(width<0)width=host.aspectRatio>0&&height>=0?std::min(8192.f,height*host.aspectRatio):300.f;
        if(height<0)height=host.aspectRatio>0?std::min(8192.f,width/host.aspectRatio):150.f;
        MediaViewport view{width,height,viewport.density};
        auto& packet=writer.out;
        const auto saved=packet.meta;
        std::unordered_map<const lxb_dom_node_t*,std::uint32_t> ids;
        std::uint32_t next=1;
        Tree frame(packet,urls.source,view,ids,next);
        frame.embedded=true;
        frame.writer.resolveUrl={};
        frame.writer.indexSheets(child.get(),{});
        frame.indexDomAndForms(lxb_dom_interface_node(&child->dom_document));
        frame.walk(lxb_dom_interface_node(root),Item{},0);
        // Keep only inert display records. Child DOM IDs, form owners and URL
        // references must never be treated as part of the outer document.
        if(packet.meta.limited||packet.meta.count+1>=itemLimit){
            packet.meta=saved;
            return false;
        }
        packet.meta.domCount=saved.domCount;
        packet.meta.fontCount=saved.fontCount;
        for(auto i=saved.count;i<packet.meta.count;++i){
            auto& part=packet.items[i];
            part.domNodeId=part.linkId=part.formId=part.implicitLabel=0;
            part.parentDomNodeId=host.domNodeId;
            part.directionName=part.name=part.elementId=part.labelFor=part.link=part.formAction={};
            part.image=part.backgroundImage=part.listStyleImage={};
            part.pointerEvents=part.hasTabIndex=part.textSelectable=part.namedAnchor=false;
            part.value=part.optionValue=part.placeholder={};
            part.controlId=part.selectionGroup=0;
            part.control=Control::None;
            part.fileInput=part.summaryElement=part.detailsElement=part.dialogElement=false;
            part.position={};
            part.flags|=host.flags&Inert;
            part.visible=part.visible&&host.visible;
        }
        return true;
    }

    void walk(lxb_dom_node_t* node,const Item& parent,unsigned depth,ListCounter* list=nullptr,bool summary=false,
              const Style* precomputed=nullptr){
        auto& m=writer.out.meta;
        if(!node||m.limited)return;
        if(depth>domDepthLimit||++nodes>domNodeLimit||!domId(node)){m.limited=1;return;}
        if(node->type==LXB_DOM_NODE_TYPE_TEXT){
            auto& data=lxb_dom_interface_character_data(node)->data;
            auto value=str(data.data,data.length);
            Item item=parent;
            item.domNodeId=domId(node);
            item.parentDomNodeId=domParentId(node);
            emitText(item,value);
            return;
        }
        if(node->type!=LXB_DOM_NODE_TYPE_ELEMENT)return;
        auto e=lxb_dom_interface_element(node);
        auto name=tag(e);
        if(name=="link"&&icon.empty()&&relContains(e,"icon"))icon=attr(e,"href");
        if(name=="head"){
            for(auto child=node->first_child;child;child=child->next){
                if(child->local_name==LXB_TAG_BASE||child->local_name==LXB_TAG_LINK)
                    walk(child,parent,depth+1);
            }
            return;
        }
        if(name=="script"||name=="style"||name=="template"||name=="title"||
           name=="link"||name=="base"||name=="meta"||(embedded&&name=="iframe"))return;
        // Network payloads have already passed the static frame loader's
        // origin and response checks. Borrow them for this synchronous walk.
        std::string inlineHtml;
        Name embeddedSource;
        if((name=="object"||name=="embed")&&node->ns==LXB_NS_HTML&&!embedded&&!hasContentPolicy&&
           frameCount<16&&frameBytes&&acceptsEmbeddedHtml(e)){
            if(frames&&frames->contains(node))embeddedSource=frames->at(node);
            else{
                inlineHtml=frameData(attr(e,name=="object"?"data":"src"),frameBytes);
                embeddedSource=inlineHtml;
            }
            if(embeddedSource.size()>frameBytes)embeddedSource={};
        }
        const bool embeddedObject=!embeddedSource.empty();
        auto style=precomputed?*precomputed:computeStyle(e,name,parent,embeddedObject);
        if(style.hidden)return;
        auto& item=style.item;
        item.domNodeId=domId(node);
        item.parentDomNodeId=domParentId(node);
        if(name=="col"||name=="colgroup"){
            item.kind=Kind::TableColumn;
            item.columnSpan=unsigned(std::clamp(listInteger(attr(e,"span"),1),1LL,64LL));
            if(name=="colgroup"){
                bool hasColumns=false;
                for(auto child=node->first_child;child&&!m.limited;child=child->next){
                    if(child->type==LXB_DOM_NODE_TYPE_ELEMENT&&tag(lxb_dom_interface_element(child))=="col"){
                        hasColumns=true;
                        walk(child,item,depth+1,list);
                    }
                }
                if(hasColumns)return;
            }else if(item.width.unit==SizeUnit::Auto&&parent.kind==Kind::TableColumn){
                item.width=parent.width;
            }
            writer.emit(item);
            return;
        }
        item.textSelectable=item.userSelect==UserSelect::Auto?parent.textSelectable:item.userSelect!=UserSelect::None;
        if(item.userSelect==UserSelect::Auto)item.selectionGroup=parent.selectionGroup;
        else if(item.userSelect==UserSelect::All)
            item.selectionGroup=parent.selectionGroup?parent.selectionGroup:item.domNodeId;
        // Inertness crosses descendant style overrides but does not disable
        // controls for form serialization.
        if((parent.flags&Inert)||lxb_dom_element_has_attribute(e,bytes("inert"),5)){
            item.flags|=Inert;
            item.textSelectable=false;
            item.selectionGroup=0;
        }
        item.tabIndex=0;
        item.hasTabIndex=false;
        Name tabIndex=trim(attr(e,"tabindex"));
        if(!tabIndex.empty()){
            if(tabIndex.front()=='+')tabIndex.remove_prefix(1);
            long long value=0;
            auto parsed=std::from_chars(tabIndex.data(),tabIndex.data()+tabIndex.size(),value);
            if(parsed.ec==std::errc{}&&parsed.ptr==tabIndex.data()+tabIndex.size()){
                item.tabIndex=int(std::clamp(value,static_cast<long long>(std::numeric_limits<int>::min()),
                                                   static_cast<long long>(std::numeric_limits<int>::max())));
                item.hasTabIndex=true;
            }
        }
        auto elementId=attr(e,"id");
        if(!elementId.empty())item.elementId=writer.put(wide(elementId));
        if(name=="iframe"||embeddedObject){
            if(!style.block)item.inlineBlock=true;
            style.block=true;
            item.overflowX=item.overflowY=!embeddedObject&&lower(attr(e,"scrolling"))=="no"?OverflowMode::Hidden:OverflowMode::Auto;
        }
        item.dialogElement=name=="dialog";
        if(name=="details"){
            item.detailsElement=true;
            auto group=attr(e,"name");
            if(!group.empty())item.name=writer.put(wide(group));
            item.detailsOpen=lxb_dom_element_has_attribute(e,bytes("open"),4)&&
                (group.empty()||expandedGroups.insert(group).second);
        }
        item.summaryElement=summary;
        if(item.dialogElement||item.detailsElement||item.summaryElement||parent.flex.container||parent.grid.container)style.block=true;
        if(parent.flex.container||parent.grid.container){item.flex.inlineContainer=false;item.grid.inlineContainer=false;item.inlineBlock=false;}
        const bool priorStart=atStart,priorSpace=space;
        if(item.position.outOfFlow()){
            style.block=true;
            item.flex.inlineContainer=false;
            item.grid.inlineContainer=false;
            item.inlineBlock=false;
        }else if(!style.block&&(item.position.mode!=PositionMode::Static||item.opacity<1||
                  (name=="mark"&&item.background)||(name=="sub"||name=="sup"))&&name!="br"){
            item.position.inlineBox=true;
            style.block=true;
        }
        if(name=="label"){
            auto target=attr(e,"for");
            bool explicitTarget=lxb_dom_element_has_attribute(e,bytes("for"),3);
            item.labelFor=target.empty()?Span{}:writer.put(wide(target));
            item.implicitLabel=explicitTarget?0:++implicitLabels;
        }
        item.formId=parent.formId;
        item.formAction=parent.formAction;
        item.formPost=parent.formPost;
        item.formDialog=parent.formDialog;
        item.formEncoding=parent.formEncoding;
        item.formValid=parent.formValid;
        if(name=="form"){
            auto form=formNumbers.find(node);
            bindForm(item,node,form==formNumbers.end()?0:form->second);
        }else if((name=="input"||name=="textarea"||name=="select"||name=="button")&&
                 lxb_dom_element_has_attribute(e,bytes("form"),4)){
            auto reference=attr(e,"form");
            auto form=formsById.find(std::string(reference));
            if(form==formsById.end()){
                item.formId=0;item.formAction={};item.formPost=item.formDialog=false;item.formValid=true;item.flags&=~FormNewContext;
            }else{
                auto id=formNumbers.find(form->second);
                bindForm(item,form->second,id==formNumbers.end()?0:id->second);
            }
        }
        Name inputValue{},inputPlaceholder{};
        std::string sanitized;
        if(name=="input"){
            const auto type=lower(attr(e,"type"));
            if(type=="file"){
                item.control=Control::Button;
                item.fileInput=true;
                item.flags|=HasValue;
                item.value=writer.put(L"Choose file...");
            }else if(type=="hidden")item.control=Control::Hidden;
            else if(type=="color")item.control=Control::Color;
            else if(type=="checkbox")item.control=Control::Checkbox;
            else if(type=="radio")item.control=Control::Radio;
            else if(type=="range"){
                item.control=Control::Range;
                item.minValue=writer.put(wide(attr(e,"min")));
                item.maxValue=writer.put(wide(attr(e,"max")));
                item.stepValue=writer.put(wide(attr(e,"step")));
            }
            else if(type=="image"){
                item.control=Control::Button;
                item.flags|=Submit;
                auto source=urls.target(attr(e,"src"));
                if(auto hash=source.find(L'#');hash!=source.npos)source.resize(hash);
                item.image=writer.putUrl(source);
                auto alt=attr(e,"alt");
                item.imageAlt=writer.put(alt.empty()?L"Submit":wide(alt));
            }
            else if(type=="button"||type=="submit"||type=="reset"){
                item.control=Control::Button;
                if(type=="submit"){
                    item.flags|=Submit;
                    if(!lxb_dom_element_has_attribute(e,bytes("value"),5)){
                        item.flags|=HasValue;
                        item.value=writer.put(L"Submit");
                    }
                }else if(type=="reset"){
                    item.flags|=Reset;
                    if(!lxb_dom_element_has_attribute(e,bytes("value"),5)){
                        item.flags|=HasValue;
                        item.value=writer.put(L"Reset");
                    }
                }
            }
            else item.control=Control::Text;
            if(type=="search")item.textType=TextType::Search;
            else if(type=="email"){
                item.textType=TextType::Email;
                if(lxb_dom_element_has_attribute(e,bytes("multiple"),8))item.flags|=Multiple;
            }else if(type=="url")item.textType=TextType::Url;
            else if(type=="number")item.textType=TextType::Number;
            else if(type=="date")item.textType=TextType::Date;
            else if(type=="time")item.textType=TextType::Time;
            else if(type=="week")item.textType=TextType::Week;
            else if(type=="month")item.textType=TextType::Month;
            else if(type=="datetime-local")item.textType=TextType::LocalDateTime;
            if(item.textType==TextType::Number||temporal(item.textType)){
                item.minValue=writer.put(wide(attr(e,"min")));
                item.maxValue=writer.put(wide(attr(e,"max")));
                item.stepValue=writer.put(wide(attr(e,"step")));
            }
            if(type=="password")item.flags|=Password;
            if(!item.fileInput)inputValue=attr(e,"value");
            if(temporal(item.textType)){
                double number;
                std::wstring normalized;
                if(temporalValue(item.textType,wide(inputValue),number,&normalized))sanitized=utf8(normalized);
                inputValue=sanitized;
            }else if(item.control==Control::Text){
                inputPlaceholder=attr(e,"placeholder");
                if(item.textType==TextType::Number){
                    double number;
                    if(!htmlNumber(inputValue,number))inputValue={};
                }else if(item.textType==TextType::Email||item.textType==TextType::Url||
                         inputValue.find_first_of("\r\n")!=Name::npos){
                    sanitized.assign(inputValue);
                    sanitizeSingleLine(sanitized,item.textType,item.flags&Multiple);
                    inputValue=sanitized;
                }
            }
            item.name=writer.put(wide(attr(e,"name")));
            if(item.control==Control::Color){
                item.flags|=HasValue;
                item.value=writer.put(colorValue(simpleColor(wide(inputValue))));
            }else if(!item.fileInput&&lxb_dom_element_has_attribute(e,bytes("value"),5)){
                item.flags|=HasValue;
                item.value=writer.put(wide(inputValue));
            }
            if(item.control==Control::Text&&!inputPlaceholder.empty()){
                inputPlaceholder=inputPlaceholder.substr(0,4096);
                item.placeholder=writer.put(wide(inputPlaceholder));
            }
            if(lxb_dom_element_has_attribute(e,bytes("checked"),7))item.flags|=Checked|InitialChecked;
        }else if(name=="textarea"){
            item.control=Control::TextArea;
            std::string raw;
            for(auto child=node->first_child;child;child=child->next){
                if(child->type!=LXB_DOM_NODE_TYPE_TEXT)continue;
                const auto& data=lxb_dom_interface_character_data(child)->data;
                raw.append(str(data.data,data.length));
            }
            auto initial=wide(raw);
            normalizeTextarea(initial);
            item.value=writer.put(initial);
            item.flags|=HasValue;
            auto hint=wide(attr(e,"placeholder").substr(0,4096));
            normalizeTextarea(hint);
            item.placeholder=writer.put(hint);
            item.name=writer.put(wide(attr(e,"name")));
        }else if(name=="select"){
            item.control=Control::Select;
            item.name=writer.put(wide(attr(e,"name")));
            if(lxb_dom_element_has_attribute(e,bytes("multiple"),8))item.flags|=Multiple;
        }else if(name=="button"){
            item.control=Control::Button;
            item.name=writer.put(wide(attr(e,"name")));
            if(lxb_dom_element_has_attribute(e,bytes("value"),5)){
                item.flags|=HasValue;
                item.value=writer.put(wide(attr(e,"value")));
            }
            auto type=lower(attr(e,"type"));
            if(type=="reset")item.flags|=Reset;
            else if(type=="submit"||(type!="button"&&
                    !lxb_dom_element_has_attribute(e,bytes("command"),7)&&
                    !lxb_dom_element_has_attribute(e,bytes("commandfor"),10)))item.flags|=Submit;
        }
        if(item.control!=Control::None){
            if(item.control==Control::TextArea||item.control==Control::Hidden||
               (item.control==Control::Text&&item.textType!=TextType::Number&&!temporal(item.textType)))
                item.directionName=writer.put(wide(attr(e,"dirname")));
            if(lxb_dom_element_has_attribute(e,bytes("disabled"),8)||disabledByFieldset(node))item.flags|=Disabled;
            if(lxb_dom_element_has_attribute(e,bytes("required"),8))item.flags|=Required;
            if(item.control==Control::Button&&(item.flags&Submit)){
                if(lxb_dom_element_has_attribute(e,bytes("formnovalidate"),14))item.flags|=NoValidate;
                if(lxb_dom_element_has_attribute(e,bytes("formaction"),10)){
                    auto action=attr(e,"formaction");
                    item.formAction={};
                    item.formValid=action.empty();
                    if(!action.empty()){
                        auto target=urls.target(action);
                        item.formValid=!target.empty();
                        if(item.formValid)item.formAction=writer.putUrl(target);
                    }
                }
                if(lxb_dom_element_has_attribute(e,bytes("formenctype"),11))
                    item.formEncoding=formEncoding(attr(e,"formenctype"));
                if(lxb_dom_element_has_attribute(e,bytes("formmethod"),10)){
                    auto method=lower(attr(e,"formmethod"));
                    item.formPost=method=="post";
                    item.formDialog=method=="dialog";
                }
                if(lxb_dom_element_has_attribute(e,bytes("formtarget"),10)){
                    if(blankTarget(attr(e,"formtarget")))item.flags|=FormNewContext;
                    else item.flags&=~FormNewContext;
                }
            }
            if((item.control==Control::Text||item.control==Control::TextArea)&&
               lxb_dom_element_has_attribute(e,bytes("readonly"),8))item.flags|=ReadOnly;
            if((item.control==Control::Text&&item.textType!=TextType::Number&&!temporal(item.textType))||item.control==Control::TextArea){
                auto minimum=attr(e,"minlength"),maximum=attr(e,"maxlength");
                if(!minimum.empty()){
                    auto length=listInteger(minimum,-1);
                    if(length>=0)item.minLength=unsigned(std::min(length,4096LL));
                }
                if(!maximum.empty()){
                    auto length=listInteger(maximum,-1);
                    if(length>=0)item.maxLength=unsigned(std::min(length,4096LL));
                }
            }
        }
        if(item.placeholder.length&&!writer.generatedRules[static_cast<unsigned>(GeneratedPart::Placeholder)].empty())
            item.placeholderInk=generatedPresentation(writer,e,GeneratedPart::Placeholder,item,0).style.color;
        if(item.control!=Control::None&&(!style.block||item.control==Control::Hidden))item.controlId=writer.out.meta.count;
        if(item.control==Control::Hidden){item.kind=Kind::Text;writer.emit(item);return;}
        if((item.flags&TableCell)&&(name=="td"||name=="th")){
            item.columnSpan=unsigned(std::clamp(listInteger(attr(e,"colspan"),1),1LL,64LL));
            const auto span=listInteger(attr(e,"rowspan"),1);
            item.rowSpan=span<0?1u:unsigned(std::min(span,65534LL));
        }
        ListCounter local{};
        if(name=="ol"||name=="ul"||name=="menu"){
            local={name=="ol",1,1};
            if(local.ordered){
                if(lxb_dom_element_has_attribute(e,bytes("reversed"),8)){
                    local.step=-1;
                    local.next=0;
                    for(auto child=node->first_child;child;child=child->next)
                        if(child->local_name==LXB_TAG_LI)++local.next;
                }
                local.next=listInteger(attr(e,"start"),local.next);
            }
            list=&local;
        }
        item.listItem=style.listItem;
        long long number=0;
        if(style.listItem){
            number=1;
            if(list){
                number=list->ordered&&name=="li"?listInteger(attr(e,"value"),list->next):list->next;
                list->next=number+list->step;
            }
            auto presentation=generatedPresentation(writer,e,GeneratedPart::Marker,item,number);
            item.customMarkerContent=presentation.content.has_value();
            item.marker=writer.put(presentation.content?*presentation.content:listMarker(item.listStyle,number));
            item.markerInk=presentation.style.color;
        }
        if(name=="a"){
            if(lxb_dom_element_has_attribute(e,bytes("href"),4))
                item.link=writer.putUrl(urls.target(attr(e,"href"),false,true));
            else item.link={};
            item.linkId=item.link.length?item.domNodeId:0;
            auto anchorName=attr(e,"name");
            if(!anchorName.empty()){
                item.name=writer.put(wide(anchorName));
                item.namedAnchor=true;
            }
            if(item.link.length&&opensNewContext(e))item.flags|=LinkNewContext;
        }
        if(name=="svg"){
            if(!svgRemaining||node->ns!=LXB_NS_SVG)return;
            auto source=inlineSvg(e,item.color);
            if(source.empty()||source.size()>svgRemaining||source.size()>charLimit-m.used)return;
            svgRemaining-=source.size();
            item.image=writer.putUrl(source);
            item.imageAlt=writer.put(wide(attr(e,"aria-label")));
        }
        // Use the ordinary image loader for video posters. Without playback,
        // keep fallback children when no usable poster was supplied.
        if(name=="video"){
            auto poster=urls.target(attr(e,"poster"));
            if(auto fragment=poster.find(L'#');fragment!=poster.npos)poster.resize(fragment);
            if(!poster.empty())item.image=writer.putUrl(poster);
        }
        const bool hasPoster=name=="video"&&item.image.length;
        if(name=="img"){
            auto fallback=urls.target(attr(e,"src"));
            auto source=urls.target(responsiveSource(node,viewport));
            if(source.empty())source=std::move(fallback);
            // Match the network cache key for both intrinsic sizing and paint.
            if(auto fragment=source.find(L'#');fragment!=source.npos)source.resize(fragment);
            item.image=writer.putUrl(source);
            item.imageAlt=writer.put(wide(attr(e,"alt")));
            item.lazyImage=lower(attr(e,"loading"))=="lazy";
        }
        if((name=="img"||name=="svg"||hasPoster)&&!style.block){
            if(space&&!atStart){Item gap=parent;gap.kind=Kind::Text;gap.domNodeId=0;gap.parentDomNodeId=domParentId(node);gap.text=writer.put(L" ");writer.emit(gap);}
            if(item.image.length||item.imageAlt.length){item.kind=Kind::Image;writer.emit(item);}
            atStart=false;space=false;
            return;
        }
        if(name=="wbr"){emitText(item,"\xe2\x80\x8b");return;}
        if(name=="br"){item.kind=Kind::Break;writer.emit(item);atStart=true;space=false;return;}
        if(style.block){
            if((item.flex.inlineContainer||item.grid.inlineContainer||item.inlineBlock||item.position.inlineBox)&&space&&!atStart){
                Item gap=parent;
                gap.kind=Kind::Text;gap.domNodeId=0;gap.parentDomNodeId=domParentId(node);
                gap.text=writer.put(L" ");
                writer.emit(gap);
            }
            item.kind=Kind::Open;
            if(item.control!=Control::None)item.controlId=writer.out.meta.count;
            if(item.control==Control::Radio&&(item.flags&Checked)&&item.name.length){
                auto& packet=writer.out;
                RadioGroup key{item.formId,{packet.text+item.name.start,item.name.length}};
                auto [it,first]=checkedRadios.try_emplace(key,packet.meta.count);
                if(!first){
                    // The last checked member wins on both load and reset.
                    packet.items[it->second].flags&=~(Checked|InitialChecked);
                    it->second=packet.meta.count;
                }
            }
            if(!writer.emit(item))return;
            if(!item.position.outOfFlow()){atStart=true;space=false;}
        }
        const bool generatesText=item.control==Control::None&&!item.image.length&&!item.imageAlt.length;
        if(generatesText)emitPseudoText(e,item,GeneratedPart::Before,number);
        if(name=="input"){
            auto value=inputValue.empty()?inputPlaceholder:inputValue;
            bool placeholder=inputValue.empty()&&!inputPlaceholder.empty();
            if(item.control==Control::Text&&value.size()<=4096){
                auto rendered=wide(value);
                if(!placeholder&&(item.flags&Password))std::fill(rendered.begin(),rendered.end(),L'\u2022');
                Item text=item;text.kind=Kind::Text;text.text=writer.put(rendered);
                if(placeholder)text.flags|=Placeholder;
                // Empty fields still need a run for edits made after parsing.
                writer.emit(text);
            }else if(item.control==Control::Button&&!item.imageAlt.length&&(item.flags&HasValue)){
                Item text=item;text.kind=Kind::Text;text.text=item.value;
                if(text.text.length)writer.emit(text);
            }
        }
        if(embeddedObject){
            if(!staticFrame(embeddedSource,item)&&name=="object"){
                for(auto child=node->first_child;child&&!m.limited;child=child->next)
                    walk(child,item,depth+1,list);
            }
        }else if(name=="iframe"){
            if(lxb_dom_element_has_attribute(e,bytes("srcdoc"),6))
                staticFrame(attr(e,"srcdoc"),item);
            else if(frameCount<16&&frameBytes){
                if(frames&&frames->contains(node))staticFrame(frames->at(node),item);
                else staticFrame(frameData(attr(e,"src"),frameBytes),item);
            }
        }else if(name=="textarea"){
            // Share the raw value with the normal pre-wrapped run. CSS may
            // change display whitespace but never the submitted value.
            if(item.whiteSpace==WhiteSpaceMode::PreWrap||item.whiteSpace==WhiteSpaceMode::Pre||
               item.whiteSpace==WhiteSpaceMode::BreakSpaces){
                Item run=item;
                run.kind=Kind::Text;
                run.text=item.value;
                if(node->first_child){
                    run.domNodeId=domId(node->first_child);
                    run.parentDomNodeId=item.domNodeId;
                }
                writer.emit(run);
            }else if(item.value.length){
                emitText(item,utf8({writer.out.text+item.value.start,item.value.length}));
            }
        }else if(name=="select"){
            std::vector<std::pair<lxb_dom_node_t*,bool>> options;
            for(auto child=node->first_child;child;child=child->next){
                if(child->type!=LXB_DOM_NODE_TYPE_ELEMENT)continue;
                auto childTag=tag(lxb_dom_interface_element(child));
                if(childTag=="option")options.emplace_back(child,false);
                else if(childTag=="optgroup"){
                    auto group=lxb_dom_interface_element(child);
                    bool disabled=lxb_dom_element_has_attribute(group,bytes("disabled"),8);
                    for(auto option=child->first_child;option;option=option->next)
                        if(option->type==LXB_DOM_NODE_TYPE_ELEMENT&&tag(lxb_dom_interface_element(option))=="option")
                            options.emplace_back(option,disabled);
                }
            }
            bool multiple=item.flags&Multiple;
            size_t chosen=options.size();
            unsigned rows=0;
            auto size=trim(attr(e,"size"));
            if(!size.empty())std::from_chars(size.data(),size.data()+size.size(),rows);
            if(!multiple)for(size_t i=0;i<options.size();++i){
                auto option=lxb_dom_interface_element(options[i].first);
                if(lxb_dom_element_has_attribute(option,bytes("selected"),8))chosen=i;
                else if(chosen==options.size()&&rows<=1&&!options[i].second&&
                        !lxb_dom_element_has_attribute(option,bytes("disabled"),8))chosen=i;
            }
            std::wstring selectedLabel;
            bool hasSelection=false;
            for(size_t i=0;i<options.size()&&!m.limited;++i){
                auto option=lxb_dom_interface_element(options[i].first);
                auto text=optionText(options[i].first);
                auto label=attr(option,"label");
                if(label.empty())label=text;
                auto value=lxb_dom_element_has_attribute(option,bytes("value"),5)?attr(option,"value"):Name(text);
                Item entry=item;
                entry.kind=Kind::Text;
                entry.domNodeId=domId(options[i].first);
                entry.parentDomNodeId=domParentId(options[i].first);
                entry.flags|=SelectOption;
                if(i==0&&!multiple&&rows<=1&&value.empty()&&options[i].first->parent==node)
                    entry.flags|=Placeholder;
                if(options[i].second||lxb_dom_element_has_attribute(option,bytes("disabled"),8))entry.flags|=Disabled;
                entry.text=writer.put(wide(label));
                entry.optionValue=writer.put(wide(value));
                bool optionSelected=multiple?lxb_dom_element_has_attribute(option,bytes("selected"),8):
                    i==chosen;
                if(optionSelected){
                    entry.flags|=Checked|InitialChecked;
                    if(hasSelection)selectedLabel+=L", ";
                    selectedLabel+=wide(label);
                    hasSelection=true;
                }
                writer.emit(entry);
            }
            // Keep a text run for the first user choice in an initially empty list.
            if(!options.empty()){
                Item visible=item;
                visible.kind=Kind::Text;
                visible.text=writer.put(selectedLabel);
                writer.emit(visible);
                if(hasSelection){atStart=false;space=false;}
            }
        }else if(name!="svg"&&!hasPoster&&name!="progress"&&name!="meter"){
            lxb_dom_node_t* firstSummary=nullptr;
            if(item.detailsElement&&!m.limited){
                for(auto child=node->first_child;child;child=child->next)
                    if(child->type==LXB_DOM_NODE_TYPE_ELEMENT&&tag(lxb_dom_interface_element(child))=="summary"){
                        firstSummary=child;
                        break;
                    }
                if(firstSummary)walk(firstSummary,item,depth+1,list,true);
                else{
                    Item label{};
                    label.kind=Kind::Open;
                    label.parentDomNodeId=item.domNodeId;
                    label.summaryElement=true;
                    label.size=item.size;
                    label.color=item.color;
                    label.font=item.font;
                    label.flags=item.flags&(Rtl|Inert);
                    if(!writer.emit(label))return;
                    Item text=label;
                    text.kind=Kind::Text;
                    text.text=writer.put(L"Details");
                    if(!writer.emit(text))return;
                    label.kind=Kind::Close;
                    if(!writer.emit(label))return;
                }
            }
            if(item.flags&Table){
                std::vector<std::pair<lxb_dom_node_t*,Style>> captions;
                for(auto child=node->first_child;child&&!m.limited;child=child->next){
                    if(child->type==LXB_DOM_NODE_TYPE_ELEMENT&&tag(lxb_dom_interface_element(child))=="caption")
                        captions.emplace_back(child,computeStyle(lxb_dom_interface_element(child),"caption",item));
                }
                for(auto& [caption,styled]:captions)
                    if(!styled.item.captionBottom&&!m.limited)walk(caption,item,depth+1,list,false,&styled);
                for(auto child=node->first_child;child&&!m.limited;child=child->next){
                    if(child->type==LXB_DOM_NODE_TYPE_ELEMENT&&tag(lxb_dom_interface_element(child))=="caption")continue;
                    if(child!=firstSummary)walk(child,item,depth+1,list);
                }
                for(auto& [caption,styled]:captions)
                    if(styled.item.captionBottom&&!m.limited)walk(caption,item,depth+1,list,false,&styled);
            }else for(auto child=node->first_child;child&&!m.limited;child=child->next)
                if(child!=firstSummary)walk(child,item,depth+1,list);
        }
        if(generatesText&&!m.limited)emitPseudoText(e,item,GeneratedPart::After,number);
        if(name=="textarea"&&!m.limited){
            bool hasText=false;
            auto firstChild=item.controlId+(style.block?1u:0u);
            for(unsigned i=firstChild;i<m.count;++i){
                const auto& child=writer.out.items[i];
                if(child.controlId==item.controlId&&
                   (child.kind==Kind::Text||child.kind==Kind::Break)){hasText=true;break;}
            }
            if(!hasText){Item text=item;text.kind=Kind::Text;writer.emit(text);}
        }
        if(style.block){
            item.kind=Kind::Close;
            writer.emit(item);
            atStart=item.position.outOfFlow()?priorStart:!(item.flex.inlineContainer||item.grid.inlineContainer||item.inlineBlock||item.position.inlineBox);
            space=item.position.outOfFlow()&&priorSpace;
        }
    }
};
}

void buildSnapshot(Packet& packet,lxb_html_document_t* doc,Name url,MediaViewport viewport,const SheetInputs& sheets,const FrameInputs& frames,
                   std::unordered_map<const lxb_dom_node_t*,DomNodeId>& domIds,DomNodeId& nextDomId){
    Tree tree(packet,url,viewport,domIds,nextDomId);
    tree.frames=&frames;
    tree.writer.indexSheets(doc,sheets);
    size_t length=0;
    auto title=lxb_html_document_title(doc,&length);
    packet.meta.title=tree.writer.put(wide(str(title,std::min<size_t>(length,2048))));
    auto root=lxb_dom_document_element(&doc->dom_document);
    if(root){
        auto node=lxb_dom_interface_node(root);
        tree.indexDomAndForms(lxb_dom_interface_node(&doc->dom_document));
        tree.walk(node,Item{},0);
    }
    auto icon=tree.urls.target(tree.icon);
    if(icon.empty())icon=tree.urls.target("/favicon.ico",true);
    packet.meta.icon=tree.writer.putUrl(icon);
}
} // namespace web::markup
