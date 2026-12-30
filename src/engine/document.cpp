#include "markup.h"
#include <lexbor/dom/interface.h>
#include <lexbor/html/encoding.h>
#include <lexbor/encoding/encoding.h>
#include <lexbor/dom/interfaces/processing_instruction.h>
#include <lexbor/url/url.h>
#include <windows.h>
#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <unordered_map>

namespace web {
namespace markup {
std::wstring wide(Name value){
    auto n=MultiByteToWideChar(CP_UTF8,0,value.data(),int(value.size()),nullptr,0);
    std::wstring result(n,0);
    if(n)MultiByteToWideChar(CP_UTF8,0,value.data(),int(value.size()),result.data(),n);
    return result;
}
std::string utf8(std::wstring_view value){
    auto n=WideCharToMultiByte(CP_UTF8,0,value.data(),int(value.size()),nullptr,0,nullptr,nullptr);
    std::string result(n,0);
    if(n)WideCharToMultiByte(CP_UTF8,0,value.data(),int(value.size()),result.data(),n,nullptr,nullptr);
    return result;
}
std::string lower(Name s){
    std::string out(s);
    for(char& c:out)if(c>='A'&&c<='Z')c+='a'-'A';
    return out;
}
bool blankTarget(Name value){
    auto target=lower(value);
    auto first=target.find_first_not_of(" \t\r\n\f");
    return first!=target.npos&&target.substr(first,target.find_last_not_of(" \t\r\n\f")-first+1)=="_blank";
}
Span Writer::put(std::wstring_view s){
    if(s.empty())return {};
    auto& m=out.meta;
    unsigned n=unsigned(std::min<size_t>(s.size(),charLimit-m.used));
    if(n<s.size()){
        m.limited=1;
        if(n&&s[n-1]>=0xd800&&s[n-1]<=0xdbff)--n;
    }
    std::copy_n(s.data(),n,out.text+m.used);
    m.used+=n;
    return {m.used-n,n};
}
Span Writer::putUrl(std::wstring_view url){
    // A clipped URL may point to a different resource.
    if(url.size()>charLimit-out.meta.used){out.meta.limited=1;return {};}
    return put(url);
}
Span Writer::putUrlReference(Name reference,const lxb_css_rule_t* group){
    if(!resolveUrl||reference.empty()||reference.size()>4096)return {};
    auto base=urlBases.find(group);
    auto url=resolveUrl(reference,base==urlBases.end()?std::wstring_view{}:std::wstring_view(base->second));
    return url.empty()?Span{}:putUrl(url);
}
bool Writer::emit(Item item){
    if(out.meta.count>=itemLimit){out.meta.limited=1;return false;}
    out.items[out.meta.count++]=item;
    return true;
}
namespace {
struct Urls {
    std::string source;
    lxb_url_parser_t parser{};
    lxb_url_t *base=nullptr,*origin=nullptr;
    explicit Urls(Name url):source(url){
        if(lxb_url_parser_init(&parser,nullptr)!=LXB_STATUS_OK)throw std::bad_alloc();
        origin=base=lxb_url_parse(&parser,nullptr,bytes(source),source.size());
    }
    ~Urls(){lxb_url_parser_memory_destroy(&parser);lxb_url_parser_destroy(&parser,false);}
    lxb_url_t* resolve(Name ref,lxb_url_t* from){
        if(!from||ref.empty()||ref.size()>4096)return nullptr;
        lxb_url_parser_clean(&parser);
        return lxb_url_parse(&parser,from,bytes(ref),ref.size());
    }
    std::wstring target(Name ref,bool root=false){
        auto url=resolve(ref,root?origin:base);
        if(!url)return {};
        std::string result;
        auto append=[](const lxb_char_t* p,size_t n,void* context)->lxb_status_t{
            static_cast<std::string*>(context)->append(str(p,n));
            return LXB_STATUS_OK;
        };
        lxb_url_serialize(url,append,&result,false);
        if(result.size()>4096||(!result.starts_with("https://")&&!result.starts_with("http://")))return {};
        return wide(result);
    }
};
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
std::string optionLabel(lxb_dom_node_t* option){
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
bool relContains(Element* e,Name name){
    auto rel=lower(attr(e,"rel"));
    Name remaining=rel;
    while(!remaining.empty()){
        auto pos=remaining.find_first_of(" \r\n\t\f");
        if(remaining.substr(0,pos)==name)return true;
        if(pos==remaining.npos)break;
        remaining.remove_prefix(pos+1);
    }
    return false;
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
std::wstring listMarker(ListStyle kind,long long number){
    switch(kind){
    case ListStyle::None:return {};
    case ListStyle::Disc:return L"\u2022";
    case ListStyle::Circle:return L"\u25E6";
    case ListStyle::Square:return L"\u25AA";
    case ListStyle::LowerAlpha:case ListStyle::UpperAlpha:
        if(number>0){
            std::wstring letters;
            auto base=kind==ListStyle::UpperAlpha?L'A':L'a';
            while(number){
                --number;
                letters+=wchar_t(base+number%26);
                number/=26;
            }
            std::reverse(letters.begin(),letters.end());
            return letters+L".";
        }
        break;
    case ListStyle::LowerRoman:case ListStyle::UpperRoman:
        if(number>0&&number<4000){
            constexpr std::pair<int,std::wstring_view> digits[]={{1000,L"M"},{900,L"CM"},{500,L"D"},
                {400,L"CD"},{100,L"C"},{90,L"XC"},{50,L"L"},{40,L"XL"},{10,L"X"},
                {9,L"IX"},{5,L"V"},{4,L"IV"},{1,L"I"}};
            std::wstring roman;
            for(auto [value,symbol]:digits)
                while(number>=value){roman+=symbol;number-=value;}
            if(kind==ListStyle::LowerRoman)for(auto& c:roman)c+=L'a'-L'A';
            return roman+L".";
        }
        break;
    case ListStyle::Decimal:break;
    }
    return std::to_wstring(number)+L".";
}
bool matchesMedia(Name raw,double viewportWidth){
    auto trim=[](Name value){
        while(!value.empty()&&(value.front()==' '||value.front()=='\t'||value.front()=='\r'||value.front()=='\n'||value.front()=='\f'))value.remove_prefix(1);
        while(!value.empty()&&(value.back()==' '||value.back()=='\t'||value.back()=='\r'||value.back()=='\n'||value.back()=='\f'))value.remove_suffix(1);
        return value;
    };
    raw=trim(raw);
    if(raw.empty())return true;
    auto normalizedRaw=lower(raw);
    raw=normalizedRaw;
    auto conditionMatches=[&](Name condition){
        auto normalized=lower(trim(condition));
        Name value=normalized;
        bool minimum=false;
        if(value.starts_with("min-width:")){minimum=true;value.remove_prefix(10);}
        else if(value.starts_with("max-width:"))value.remove_prefix(10);
        else return false;
        value=trim(value);
        double multiplier=1;
        if(value.ends_with("px"))value.remove_suffix(2);
        else if(value.ends_with("em")||value.ends_with("rem")){value.remove_suffix(value.ends_with("rem")?3:2);multiplier=16;}
        else return false;
        double threshold=0;
        auto parsed=std::from_chars(value.data(),value.data()+value.size(),threshold);
        if(parsed.ec!=std::errc{}||parsed.ptr!=value.data()+value.size()||!std::isfinite(threshold)||threshold<0)return false;
        threshold=std::min(32768.,threshold*multiplier);
        return minimum?viewportWidth>=threshold:viewportWidth<=threshold;
    };
    size_t start=0;
    while(start<raw.size()){
        auto end=raw.find(',',start);
        auto query=trim(raw.substr(start,end==raw.npos?raw.size()-start:end-start));
        bool valid=!query.empty(),first=true;
        size_t pos=0;
        while(valid&&pos<query.size()){
            while(pos<query.size()&&(query[pos]==' '||query[pos]=='\t'||query[pos]=='\r'||query[pos]=='\n'||query[pos]=='\f'))++pos;
            if(pos==query.size())break;
            if(!first){
                if(query.substr(pos,3)!="and"||(pos+3<query.size()&&query[pos+3]!=' '&&query[pos+3]!='\t'&&query[pos+3]!='\r'&&query[pos+3]!='\n'&&query[pos+3]!='\f')){valid=false;break;}
                pos+=3;
                while(pos<query.size()&&(query[pos]==' '||query[pos]=='\t'||query[pos]=='\r'||query[pos]=='\n'||query[pos]=='\f'))++pos;
            }
            if(first&&(query.substr(pos,6)=="screen"||query.substr(pos,3)=="all")){
                auto length=query.substr(pos,6)=="screen"?6u:3u;
                if(pos+length<query.size()&&query[pos+length]!=' '&&query[pos+length]!='\t'&&query[pos+length]!='\r'&&query[pos+length]!='\n'&&query[pos+length]!='\f'){valid=false;break;}
                pos+=length;
            }else if(pos<query.size()&&query[pos]=='('){
                auto close=query.find(')',pos+1);
                if(close==query.npos||!conditionMatches(query.substr(pos+1,close-pos-1))){valid=false;break;}
                pos=close+1;
            }else{valid=false;break;}
            first=false;
        }
        if(valid&&!first)return true;
        if(end==raw.npos)break;
        start=end+1;
    }
    return false;
}
struct Tree {
    Writer writer;
    Urls urls;
    std::unordered_map<const lxb_dom_node_t*,std::uint32_t>& domIds;
    std::uint32_t& nextDomId;
    std::vector<std::uint8_t> domRecorded;
    double targetDensity=1;
    double viewportWidth=1280;
    std::unordered_map<std::wstring,std::unique_ptr<Urls>> stylesheetUrls;
    bool space=false,atStart=true,baseFound=false;
    Name icon;
    unsigned nodes=0,forms=0,implicitLabels=0;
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
    Tree(Packet& packet,Name url,float density,float width,
         std::unordered_map<const lxb_dom_node_t*,std::uint32_t>& ids,std::uint32_t& nextId):
        writer{packet},urls(url),domIds(ids),nextDomId(nextId),domRecorded(domNodeLimit+1),
        targetDensity(std::clamp(double(density),.25,16.)),viewportWidth(std::clamp(double(width),1.,32768.)){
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
    static Name trimSize(Name value){
        while(!value.empty()&&(value.front()==' '||value.front()=='\t'||value.front()=='\r'||value.front()=='\n'||value.front()=='\f'))value.remove_prefix(1);
        while(!value.empty()&&(value.back()==' '||value.back()=='\t'||value.back()=='\r'||value.back()=='\n'||value.back()=='\f'))value.remove_suffix(1);
        return value;
    }
    double sizeLength(Name raw) const{
        auto normalized=lower(trimSize(raw));
        Name size=normalized;
        double value=0;
        Name number=size;
        double multiplier=1;
        if(size.ends_with("vw")){number.remove_suffix(2);multiplier=viewportWidth/100.;}
        else if(size.ends_with("px"))number.remove_suffix(2);
        else return 0;
        auto parsed=std::from_chars(number.data(),number.data()+number.size(),value);
        if(parsed.ec!=std::errc{}||parsed.ptr!=number.data()+number.size()||!std::isfinite(value)||value<=0)return 0;
        return std::clamp(value*multiplier,1.,32768.);
    }
    bool mediaMatches(Name raw) const{return matchesMedia(raw,viewportWidth);}
    bool supportedImageType(Name raw) const{
        auto type=lower(trimSize(raw));
        if(auto parameter=type.find(';');parameter!=type.npos)type.resize(parameter);
        auto mime=trimSize(type);
        if(mime=="image/svg+xml")return true;
        if(mime!="image/png"&&mime!="image/jpeg"&&mime!="image/gif"&&mime!="image/webp"&&mime!="image/avif")return false;
        return supportsImageMime(wide(mime));
    }
    std::pair<Name,Name> splitSizeEntry(Name entry) const{
        entry=trimSize(entry);
        if(entry.empty())return {{},{}};
        auto skip=[&](size_t pos){
            while(pos<entry.size()&&(entry[pos]==' '||entry[pos]=='\t'||entry[pos]=='\r'||entry[pos]=='\n'||entry[pos]=='\f'))++pos;
            return pos;
        };
        auto hasAnd=[&](size_t pos){
            return entry.substr(pos,3)=="and"&&(pos+3==entry.size()||entry[pos+3]==' '||entry[pos+3]=='\t'||entry[pos+3]=='\r'||entry[pos+3]=='\n'||entry[pos+3]=='\f');
        };
        auto mediaType=[&](Name value){
            if(entry.size()<value.size()||lower(entry.substr(0,value.size()))!=value)return false;
            return entry.size()==value.size()||entry[value.size()]==' '||entry[value.size()]=='\t'||entry[value.size()]=='\r'||entry[value.size()]=='\n'||entry[value.size()]=='\f';
        };
        size_t pos=0,mediaEnd=0;
        if(entry.front()=='('){}
        else if(mediaType("screen")){
            pos=6;mediaEnd=pos;
        }else if(mediaType("all")){
            pos=3;mediaEnd=pos;
        }else return {{},entry};
        pos=skip(pos);
        if(mediaEnd&&pos<entry.size()){
            if(!hasAnd(pos))return {entry.substr(0,mediaEnd),entry.substr(pos)};
            pos=skip(pos+3);
        }
        for(;;){
            if(pos>=entry.size()||entry[pos]!='(')return {entry.substr(0,mediaEnd),{}};
            auto close=entry.find(')',pos+1);
            if(close==entry.npos)return {entry.substr(0,mediaEnd),{}};
            mediaEnd=close+1;
            pos=skip(mediaEnd);
            if(hasAnd(pos)){
                pos=skip(pos+3);
                continue;
            }
            return {entry.substr(0,mediaEnd),entry.substr(pos)};
        }
    }
    std::pair<Name,Name> pictureSource(lxb_dom_node_t* image) const{
        auto picture=image?image->parent:nullptr;
        if(!picture||picture->type!=LXB_DOM_NODE_TYPE_ELEMENT||picture->ns!=LXB_NS_HTML||picture->local_name!=LXB_TAG_PICTURE)return {};
        for(auto node=picture->first_child;node&&node!=image;node=node->next){
            if(node->type!=LXB_DOM_NODE_TYPE_ELEMENT||node->ns!=LXB_NS_HTML||node->local_name!=LXB_TAG_SOURCE)continue;
            auto source=lxb_dom_interface_element(node);
            if(!mediaMatches(attr(source,"media")))continue;
            auto type=trimSize(attr(source,"type"));
            if(!type.empty()&&!supportedImageType(type))continue;
            auto set=attr(source,"srcset");
            if(trimSize(set).empty())continue;
            return {set,attr(source,"sizes")};
        }
        return {};
    }
    double sourceSize(Name sizes) const{
        if(trimSize(sizes).empty())return viewportWidth;
        size_t start=0;
        while(start<sizes.size()){
            auto end=sizes.find(',',start);
            auto entry=trimSize(sizes.substr(start,end==sizes.npos?sizes.size()-start:end-start));
            if(end==sizes.npos)start=sizes.size();else start=end+1;
            auto [media,length]=splitSizeEntry(entry);
            if(!media.empty()&&!mediaMatches(media))continue;
            auto value=sizeLength(length);
            if(value>0)return value;
        }
        return viewportWidth;
    }
    std::wstring densityImage(Name sourceSet,Name sizes){
        Name bestAbove,bestBelow;
        double above=std::numeric_limits<double>::infinity(),below=0;
        Name bestWidthAbove,bestWidthBelow;
        double widthAbove=std::numeric_limits<double>::infinity(),widthBelow=0;
        const double wantedWidth=sourceSize(sizes)*targetDensity;
        size_t pos=0;
        for(unsigned count=0;count<32&&pos<sourceSet.size();++count){
            while(pos<sourceSet.size()&&(sourceSet[pos]==','||sourceSet[pos]==' '||sourceSet[pos]=='\t'||
                  sourceSet[pos]=='\r'||sourceSet[pos]=='\n'||sourceSet[pos]=='\f'))++pos;
            if(pos>=sourceSet.size())break;
            auto start=pos;
            while(pos<sourceSet.size()&&sourceSet[pos]!=','&&sourceSet[pos]!=' '&&sourceSet[pos]!='\t'&&
                  sourceSet[pos]!='\r'&&sourceSet[pos]!='\n'&&sourceSet[pos]!='\f')++pos;
            auto url=sourceSet.substr(start,pos-start);
            while(pos<sourceSet.size()&&(sourceSet[pos]==' '||sourceSet[pos]=='\t'||sourceSet[pos]=='\r'||
                  sourceSet[pos]=='\n'||sourceSet[pos]=='\f'))++pos;
            auto descriptorStart=pos;
            while(pos<sourceSet.size()&&sourceSet[pos]!=',')++pos;
            auto descriptor=sourceSet.substr(descriptorStart,pos-descriptorStart);
            if(pos<sourceSet.size())++pos;
            double density=1;
            if(!descriptor.empty()){
                while(!descriptor.empty()&&(descriptor.front()==' '||descriptor.front()=='\t'||
                      descriptor.front()=='\r'||descriptor.front()=='\n'||descriptor.front()=='\f'))descriptor.remove_prefix(1);
                while(!descriptor.empty()&&(descriptor.back()==' '||descriptor.back()=='\t'||
                      descriptor.back()=='\r'||descriptor.back()=='\n'||descriptor.back()=='\f'))descriptor.remove_suffix(1);
                if(descriptor.size()<2)continue;
                auto number=descriptor.substr(0,descriptor.size()-1);
                if(descriptor.back()=='w'){
                    double candidate=0;
                    auto parsed=std::from_chars(number.data(),number.data()+number.size(),candidate);
                    if(parsed.ec==std::errc{}&&parsed.ptr==number.data()+number.size()&&candidate>0&&candidate<=1e7){
                        if(candidate>=wantedWidth&&candidate<widthAbove){widthAbove=candidate;bestWidthAbove=url;}
                        else if(candidate<wantedWidth&&candidate>widthBelow){widthBelow=candidate;bestWidthBelow=url;}
                    }
                    continue;
                }
                if(descriptor.back()!='x')continue;
                auto parsed=std::from_chars(number.data(),number.data()+number.size(),density);
                if(parsed.ec!=std::errc{}||parsed.ptr!=number.data()+number.size()||density<=0||density>16)continue;
            }
            if(url.empty()||url.size()>4096)continue;
            if(density>=targetDensity&&density<above){above=density;bestAbove=url;}
            else if(density<targetDensity&&density>below){below=density;bestBelow=url;}
        }
        auto selected=bestAbove.empty()?bestBelow:bestAbove;
        if(selected.empty())selected=bestWidthAbove.empty()?bestWidthBelow:bestWidthAbove;
        return selected.empty()?L"":urls.target(selected);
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
            if(name=="head"||name=="script"||name=="style"||name=="template"||name=="noscript"||
               name=="title"||name=="link"||name=="base"||name=="meta"||name=="svg"||name=="iframe"||name=="object")
                childFormsAllowed=false;
            if(name=="form"&&formsAllowed){
                auto id=++forms;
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
    void bindForm(Item& item,lxb_dom_node_t* node,unsigned id){
        auto element=lxb_dom_interface_element(node);
        item.formId=id;
        item.formAction={};
        item.formPost=lower(attr(element,"method"))=="post";
        item.formValid=true;
        item.flags&=~(FormNewContext|NoValidate);
        if(lxb_dom_element_has_attribute(element,bytes("novalidate"),10))item.flags|=NoValidate;
        if(blankTarget(attr(element,"target")))item.flags|=FormNewContext;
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
    void walk(lxb_dom_node_t* node,const Item& parent,unsigned depth,ListCounter* list=nullptr,bool summary=false){
        auto& m=writer.out.meta;
        if(!node||m.limited)return;
        if(depth>domDepthLimit||++nodes>domNodeLimit||!domId(node)){m.limited=1;return;}
        if(node->type==LXB_DOM_NODE_TYPE_TEXT){
            auto& data=lxb_dom_interface_character_data(node)->data;
            auto value=str(data.data,data.length);
            std::string text;
            auto mode=parent.whiteSpace;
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
                Item item=parent;item.kind=Kind::Text;
                item.domNodeId=domId(node);
                item.parentDomNodeId=domParentId(node);
                auto rendered=wide(text);
                if(mode==WhiteSpaceMode::NoWrap||mode==WhiteSpaceMode::Pre)
                    std::replace(rendered.begin(),rendered.end(),L' ',L'\u00a0');
                item.text=writer.put(rendered);writer.emit(item);
            }
            return;
        }
        if(node->type!=LXB_DOM_NODE_TYPE_ELEMENT)return;
        auto e=lxb_dom_interface_element(node);
        auto name=tag(e);
        if(name=="base"&&!baseFound){
            if(auto url=urls.resolve(attr(e,"href"),urls.origin)){urls.base=url;baseFound=true;}
        }
        if(name=="link"&&icon.empty()&&relContains(e,"icon"))icon=attr(e,"href");
        if(name=="head"){
            for(auto child=node->first_child;child;child=child->next){
                if(child->local_name==LXB_TAG_BASE||child->local_name==LXB_TAG_LINK)
                    walk(child,parent,depth+1);
            }
            return;
        }
        if(name=="script"||name=="style"||name=="template"||name=="noscript"||name=="title"||
           name=="link"||name=="base"||name=="meta"||name=="svg"||name=="iframe"||name=="object")return;
        auto style=compute(writer,e,name,parent);
        if(style.hidden)return;
        auto& item=style.item;
        item.domNodeId=domId(node);
        item.parentDomNodeId=domParentId(node);
        item.tabIndex=0;
        item.hasTabIndex=false;
        Name tabIndex=trimSize(attr(e,"tabindex"));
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
        if(name=="details"){
            item.detailsElement=true;
            item.detailsOpen=lxb_dom_element_has_attribute(e,bytes("open"),4);
        }
        item.summaryElement=summary;
        if(item.detailsElement||item.summaryElement)style.block=true;
        if(name=="label"){
            auto target=attr(e,"for");
            bool explicitTarget=lxb_dom_element_has_attribute(e,bytes("for"),3);
            item.labelFor=target.empty()?Span{}:writer.put(wide(target));
            item.implicitLabel=explicitTarget?0:++implicitLabels;
        }
        item.formId=parent.formId;
        item.formAction=parent.formAction;
        item.formPost=parent.formPost;
        item.formValid=parent.formValid;
        if(name=="form"){
            auto form=formNumbers.find(node);
            bindForm(item,node,form==formNumbers.end()?0:form->second);
        }else if((name=="input"||name=="textarea"||name=="select"||name=="button")&&
                 lxb_dom_element_has_attribute(e,bytes("form"),4)){
            auto reference=attr(e,"form");
            auto form=formsById.find(std::string(reference));
            if(form==formsById.end()){
                item.formId=0;item.formAction={};item.formPost=false;item.formValid=true;item.flags&=~FormNewContext;
            }else{
                auto id=formNumbers.find(form->second);
                bindForm(item,form->second,id==formNumbers.end()?0:id->second);
            }
        }
        Name inputValue{},inputPlaceholder{};
        if(name=="input"){
            const auto type=lower(attr(e,"type"));
            if(type=="hidden")item.control=Control::Hidden;
            else if(type=="checkbox")item.control=Control::Checkbox;
            else if(type=="radio")item.control=Control::Radio;
            else if(type=="range"){
                item.control=Control::Range;
                item.minValue=writer.put(wide(attr(e,"min")));
                item.maxValue=writer.put(wide(attr(e,"max")));
                item.stepValue=writer.put(wide(attr(e,"step")));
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
            else if(type=="number"){
                item.textType=TextType::Number;
                item.minValue=writer.put(wide(attr(e,"min")));
                item.maxValue=writer.put(wide(attr(e,"max")));
                item.stepValue=writer.put(wide(attr(e,"step")));
            }
            if(type=="password")item.flags|=Password;
            inputValue=attr(e,"value");
            inputPlaceholder=attr(e,"placeholder");
            item.name=writer.put(wide(attr(e,"name")));
            if(lxb_dom_element_has_attribute(e,bytes("value"),5)){
                item.flags|=HasValue;
                item.value=writer.put(wide(inputValue));
            }
            if(inputValue.empty()&&!inputPlaceholder.empty())item.placeholder=writer.put(wide(inputPlaceholder));
            if(lxb_dom_element_has_attribute(e,bytes("checked"),7))item.flags|=Checked|InitialChecked;
        }else if(name=="textarea"){
            item.control=Control::TextArea;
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
            if(type.empty()||type=="submit")item.flags|=Submit;
            else if(type=="reset")item.flags|=Reset;
        }
        if(item.control!=Control::None){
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
                if(lxb_dom_element_has_attribute(e,bytes("formmethod"),10))
                    item.formPost=lower(attr(e,"formmethod"))=="post";
                if(lxb_dom_element_has_attribute(e,bytes("formtarget"),10)){
                    if(blankTarget(attr(e,"formtarget")))item.flags|=FormNewContext;
                    else item.flags&=~FormNewContext;
                }
            }
            if((item.control==Control::Text||item.control==Control::TextArea)&&
               lxb_dom_element_has_attribute(e,bytes("readonly"),8))item.flags|=ReadOnly;
            if((item.control==Control::Text&&item.textType!=TextType::Number)||item.control==Control::TextArea){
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
        if(item.control!=Control::None)item.controlId=writer.out.meta.count;
        if(item.control==Control::Hidden){item.kind=Kind::Text;writer.emit(item);return;}
        if(item.flags&TableCell)
            item.columnSpan=unsigned(std::clamp(listInteger(attr(e,"colspan"),1),1LL,64LL));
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
        if(style.listItem){
            long long number=1;
            if(list&&list->ordered){
                number=name=="li"?listInteger(attr(e,"value"),list->next):list->next;
                list->next=number+list->step;
            }
            item.marker=writer.put(listMarker(item.listStyle,number));
        }
        if(name=="a"){
            item.link=writer.putUrl(urls.target(attr(e,"href")));
            item.linkId=item.link.length?item.domNodeId:0;
            auto anchorName=attr(e,"name");
            if(!anchorName.empty()){
                item.name=writer.put(wide(anchorName));
                item.namedAnchor=true;
            }
            if(blankTarget(attr(e,"target")))item.flags|=LinkNewContext;
        }
        if(name=="img"){
            auto fallback=urls.target(attr(e,"src"));
            auto candidates=attr(e,"srcset"),sizes=attr(e,"sizes");
            auto picture=pictureSource(node);
            if(!picture.first.empty()){candidates=picture.first;sizes=picture.second;}
            auto source=densityImage(candidates,sizes);
            if(source.empty())source=std::move(fallback);
            // Match the network cache key for both intrinsic sizing and paint.
            if(auto fragment=source.find(L'#');fragment!=source.npos)source.resize(fragment);
            item.image=writer.putUrl(source);
            item.imageAlt=writer.put(wide(attr(e,"alt")));
            item.lazyImage=lower(attr(e,"loading"))=="lazy";
        }
        if(name=="img"&&!style.block){
            if(space&&!atStart){Item gap=parent;gap.kind=Kind::Text;gap.domNodeId=0;gap.parentDomNodeId=domParentId(node);gap.text=writer.put(L" ");writer.emit(gap);}
            if(item.image.length||item.imageAlt.length){item.kind=Kind::Image;writer.emit(item);}
            atStart=false;space=false;
            return;
        }
        if(name=="br"){item.kind=Kind::Break;writer.emit(item);atStart=true;space=false;return;}
        if(style.block){
            item.kind=Kind::Open;
            if(!writer.emit(item))return;
            atStart=true;space=false;
        }
        if(name=="input"){
            auto value=inputValue.empty()?inputPlaceholder:inputValue;
            bool placeholder=inputValue.empty()&&!inputPlaceholder.empty();
            if(item.control==Control::Text&&value.size()<=4096){
                auto rendered=wide(value);
                if(lower(attr(e,"type"))=="password")std::fill(rendered.begin(),rendered.end(),L'\u2022');
                Item text=item;text.kind=Kind::Text;text.text=writer.put(rendered);
                if(placeholder){text.flags|=Placeholder;text.color=0xff85828a;}
                // Empty fields still need a run for edits made after parsing.
                writer.emit(text);
            }else if(item.control==Control::Button&&(item.flags&HasValue)){
                Item text=item;text.kind=Kind::Text;text.text=item.value;
                if(text.text.length)writer.emit(text);
            }
        }
        if(name=="select"){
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
            size_t chosen=0;
            bool selected=false;
            if(!multiple)for(size_t i=0;i<options.size();++i){
                auto option=lxb_dom_interface_element(options[i].first);
                if(lxb_dom_element_has_attribute(option,bytes("selected"),8)){chosen=i;selected=true;break;}
            }
            std::wstring selectedLabel;
            bool hasSelection=false;
            for(size_t i=0;i<options.size()&&!m.limited;++i){
                auto option=lxb_dom_interface_element(options[i].first);
                auto label=optionLabel(options[i].first);
                auto value=lxb_dom_element_has_attribute(option,bytes("value"),5)?attr(option,"value"):Name(label);
                Item entry=item;
                entry.kind=Kind::Text;
                entry.domNodeId=domId(options[i].first);
                entry.parentDomNodeId=domParentId(options[i].first);
                entry.flags|=SelectOption;
                if(options[i].second||lxb_dom_element_has_attribute(option,bytes("disabled"),8))entry.flags|=Disabled;
                entry.text=writer.put(wide(label));
                entry.optionValue=writer.put(wide(value));
                bool optionSelected=multiple?lxb_dom_element_has_attribute(option,bytes("selected"),8):
                    selected?i==chosen:i==0;
                if(optionSelected){
                    entry.flags|=Checked|InitialChecked;
                    if(hasSelection)selectedLabel+=L", ";
                    selectedLabel+=wide(label);
                    hasSelection=true;
                }
                writer.emit(entry);
            }
            if(hasSelection){
                Item visible=item;
                visible.kind=Kind::Text;
                visible.text=writer.put(selectedLabel);
                writer.emit(visible);
                atStart=false;space=false;
            }
        }else{
            lxb_dom_node_t* firstSummary=nullptr;
            if(item.detailsElement&&!m.limited){
                for(auto child=node->first_child;child;child=child->next)
                    if(child->type==LXB_DOM_NODE_TYPE_ELEMENT&&tag(lxb_dom_interface_element(child))=="summary"){
                        firstSummary=child;
                        break;
                    }
                if(!firstSummary){
                    Item label{};
                    label.kind=Kind::Open;
                    label.parentDomNodeId=item.domNodeId;
                    label.summaryElement=true;
                    label.size=item.size;
                    label.color=item.color;
                    label.font=item.font;
                    label.flags=item.flags&Rtl;
                    if(!writer.emit(label))return;
                    Item text=label;
                    text.kind=Kind::Text;
                    text.text=writer.put(L"Details");
                    if(!writer.emit(text))return;
                    label.kind=Kind::Close;
                    if(!writer.emit(label))return;
                }
            }
            for(auto child=node->first_child;child&&!m.limited;child=child->next)
                walk(child,item,depth+1,list,child==firstSummary);
        }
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
        if(style.block){item.kind=Kind::Close;writer.emit(item);atStart=true;space=false;}
    }
};
}
void display(Packet& packet,lxb_html_document_t* doc,Name url,float density,float viewportWidth,
             const std::unordered_map<const lxb_css_stylesheet_t*,std::wstring>& sheetBases,
             std::unordered_map<const lxb_dom_node_t*,std::uint32_t>& domIds,std::uint32_t& nextDomId){
    Tree tree(packet,url,density,viewportWidth,domIds,nextDomId);
    tree.writer.indexSheets(doc,sheetBases);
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
}
using namespace markup;
struct Parser::State {
    std::string url,mime,preamble;
    std::wstring plain;
    float density=1.f;
    float viewportWidth=1280.f;
    bool html=false,complete=false;
    lxb_html_document_t* doc=nullptr;
    std::unordered_map<const lxb_css_stylesheet_t*,std::wstring> sheetBases;
    std::unordered_map<const lxb_dom_node_t*,std::uint32_t> domIds;
    std::uint32_t nextDomId=1;
    struct SheetLink {size_t index;std::wstring href;};
    std::vector<SheetLink> links;
    const lxb_encoding_data_t* encoding=nullptr;
    lxb_encoding_decode_t decoder{};
    lxb_codepoint_t buffer[4096]{},replacement=0xfffd;
    State(std::wstring_view address,std::wstring_view type,float scale,float width):url(utf8(address)),mime(lower(utf8(type))),
        density(std::isfinite(scale)?std::clamp(scale,.25f,16.f):1.f),
        viewportWidth(std::isfinite(width)?std::clamp(width,1.f,32768.f):1280.f){
        html=mime.substr(0,mime.find_first_of("; \t"))=="text/html";
    }
    ~State(){
        if(doc){lxb_style_destroy(doc);lxb_html_document_destroy(doc);}
    }
    void discover(){
        if(!doc->head)return;
        Urls urls(url);
        auto head=lxb_dom_interface_node(doc->head);
        for(auto node=head->first_child;node;node=node->next){
            if(node->local_name!=LXB_TAG_BASE)continue;
            auto href=attr(lxb_dom_interface_element(node),"href");
            if(auto base=urls.resolve(href,urls.origin)){urls.base=base;break;}
        }
        size_t index=0;
        for(auto node=head->first_child;node&&links.size()<sheetLimit;node=node->next){
            if(node->local_name==LXB_TAG_STYLE&&node->ns==LXB_NS_HTML&&lxb_html_interface_style(node)->stylesheet)++index;
            if(node->local_name!=LXB_TAG_LINK)continue;
            auto e=lxb_dom_interface_element(node);
            auto media=lower(attr(e,"media"));
            if(!relContains(e,"stylesheet")||relContains(e,"alternate")||
               lxb_dom_element_has_attribute(e,bytes("disabled"),8)||
               !matchesMedia(media,viewportWidth))continue;
            auto href=urls.target(attr(e,"href"));
            if(!href.empty())links.push_back({index,std::move(href)});
        }
    }
    void cascade(const Sheets& sheets){
        // Insert into the document's own arena in source order. Run Lexbor's
        // end-of-document selector pass once, regardless of network timing.
        auto css=doc->dom_document.css;
        size_t inserted=0;
        for(size_t i=0;i<links.size();++i){
            Name data=sheets[i];
            if(data.starts_with("\xef\xbb\xbf"))data.remove_prefix(3);
            if(data.empty())continue;
            auto sheet=lxb_css_stylesheet_create(css->memory);
            if(!sheet)throw std::bad_alloc();
            if(lxb_css_stylesheet_parse(sheet,css->parser,bytes(data),data.size()))continue;
            sheetBases.emplace(sheet,links[i].href);
            auto position=std::min(links[i].index+inserted,lexbor_array_length(css->stylesheets));
            if(lexbor_array_insert(css->stylesheets,position,sheet))throw std::bad_alloc();
            ++inserted;
        }
        links.clear();
        if(lxb_html_document_done_cb(doc))throw std::runtime_error("CSS cascade failed");
        complete=true;
    }
    size_t detect(){
        auto name=[&](Name s){return lxb_encoding_data_by_pre_name(bytes(s),s.size());};
        if(preamble.starts_with("\xef\xbb\xbf")){encoding=name("utf-8");return 3;}
        if(preamble.starts_with("\xff\xfe")){encoding=name("utf-16le");return 2;}
        if(preamble.starts_with("\xfe\xff")){encoding=name("utf-16be");return 2;}
        auto at=mime.find("charset=");
        if(at!=mime.npos){
            at=mime.find_first_not_of(" \t\"'",at+8);
            if(at!=mime.npos)encoding=name(Name(mime).substr(at,mime.find_first_of(" \t;\"'",at)-at));
        }
        if(!encoding&&html){
            lxb_html_encoding_t scan{};
            if(lxb_html_encoding_init(&scan)==LXB_STATUS_OK){
                auto data=bytes(preamble);
                if(lxb_html_encoding_determine(&scan,data,data+std::min<size_t>(1024,preamble.size()))==LXB_STATUS_OK){
                    if(auto entry=lxb_html_encoding_meta_entry(&scan,0))
                        encoding=name(str(entry->name,entry->end-entry->name));
                }
                lxb_html_encoding_destroy(&scan,false);
            }
            if(encoding&&(encoding->encoding==LXB_ENCODING_UTF_16LE||encoding->encoding==LXB_ENCODING_UTF_16BE))
                encoding=nullptr;
        }
        if(!encoding)encoding=name("utf-8");
        return 0;
    }
    void flush(){
        std::wstring text;
        for(size_t i=0;i<lxb_encoding_decode_buf_used(&decoder);i++){
            auto c=buffer[i];
            if(!c||c>0x10ffff||(c>=0xd800&&c<=0xdfff))c=0xfffd;
            if(c<=0xffff)text+=wchar_t(c);
            else {c-=0x10000;text+=wchar_t(0xd800+(c>>10));text+=wchar_t(0xdc00+(c&1023));}
        }
        lxb_encoding_decode_buf_used_set(&decoder,0);
        if(!html)plain+=text;
        else if(!text.empty()){
            auto chunk=utf8(text);
            if(lxb_html_document_parse_chunk(doc,bytes(chunk),chunk.size())!=LXB_STATUS_OK)
                throw std::runtime_error("HTML parse failed");
        }
    }
    bool feed(Name chunk,bool last){
        if(!encoding){
            preamble+=chunk;
            if(!last&&preamble.size()<(html&&mime.find("charset=")==mime.npos?1024u:3u))return false;
            auto skip=detect();
            chunk=Name(preamble).substr(skip);
            if(!encoding||lxb_encoding_decode_init(&decoder,encoding,buffer,std::size(buffer))||
               lxb_encoding_decode_replace_set(&decoder,&replacement,1))throw std::runtime_error("Encoding setup failed");
            if(html){
                // Lexbor's document owns the node and string arenas for this navigation.
                doc=lxb_html_document_create();
                if(!doc||lxb_style_init(doc)||lxb_html_document_parse_chunk_begin(doc))
                    throw std::runtime_error("DOM setup failed");
                lxb_html_document_done_set(doc,nullptr);
            }
        }
        auto p=bytes(chunk),end=p+chunk.size();
        while(p<end){
            auto before=p;
            auto status=encoding->decode(&decoder,&p,end);
            flush();
            if(p==before||status==LXB_STATUS_ERROR)throw std::runtime_error("Invalid stream");
        }
        preamble.clear();
        if(last){
            lxb_encoding_decode_finish(&decoder);flush();
            if(doc&&lxb_html_document_parse_chunk_end(doc))throw std::runtime_error("HTML completion failed");
            if(doc){
                discover();
                if(links.empty())cascade({});
            }else complete=true;
        }
        return last||(doc&&doc->body);
    }
};
Parser::Parser(std::wstring_view url,std::wstring_view mime,float density,float viewportWidth):
    state(std::make_unique<State>(url,mime,density,viewportWidth)){}
Parser::~Parser()=default;
bool Parser::feed(std::string_view chunk,bool last){return state->feed(chunk,last);}
void Parser::apply(const Sheets& sheets){if(!state->links.empty())state->cascade(sheets);}
void Parser::setViewport(float density,float viewportWidth){
    state->density=std::isfinite(density)?std::clamp(density,.25f,16.f):1.f;
    state->viewportWidth=std::isfinite(viewportWidth)?std::clamp(viewportWidth,1.f,32768.f):1280.f;
}
void Parser::snapshot(Packet& output){
    output.meta={};
    output.meta.html=state->html;
    output.meta.complete=state->complete;
    Writer writer{output};
    output.meta.encoding=writer.put(wide(reinterpret_cast<const char*>(state->encoding->name)));
    output.meta.pendingStyles=unsigned(state->links.size());
    for(size_t i=0;i<state->links.size();++i)output.meta.sheets[i]=writer.putUrl(state->links[i].href);
    if(state->html)display(output,state->doc,state->url,state->density,state->viewportWidth,
                           state->sheetBases,state->domIds,state->nextDomId);
    else {
        Item text;
        text.text=writer.put(state->plain);
        writer.emit(text);
    }
}
}
