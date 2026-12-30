#include "markup.h"
#include "css_values.h"
#include <lexbor/dom/interface.h>
#include <algorithm>
#include <charconv>
#include <cmath>
#include <limits>

namespace web::markup {
namespace {
struct ImageCandidates {
    MediaViewport viewport;
    double sizeLength(Name raw) const{
        auto normalized=lower(trim(raw));
        auto length=boxLength(normalized,16);
        if(!length||length->unit==SizeUnit::Auto||length->unit==SizeUnit::Percent)return 0;
        double value=length->value;
        if(length->unit==SizeUnit::ViewWidth)value*=viewport.width*.01;
        if(length->unit==SizeUnit::ViewHeight)value*=viewport.height*.01;
        if(length->unit==SizeUnit::Calculated){
            if(length->percent)return 0;
            value+=(length->vw*viewport.width+length->vh*viewport.height)*.01;
        }
        return value>0?std::clamp(value,1.,32768.):0;
    }
    bool mediaMatches(Name raw) const{return matchesMedia(raw,viewport);}
    bool supportedImageType(Name raw) const{
        auto type=lower(trim(raw));
        if(auto parameter=type.find(';');parameter!=type.npos)type.resize(parameter);
        auto mime=trim(type);
        if(mime=="image/svg+xml")return true;
        if(mime!="image/png"&&mime!="image/jpeg"&&mime!="image/gif"&&mime!="image/webp"&&mime!="image/avif")return false;
        return supportsImageMime(wide(mime));
    }
    std::pair<Name,Name> splitSizeEntry(Name entry) const{
        entry=trim(entry);
        size_t split=Name::npos;
        unsigned depth=0;
        for(size_t i=0;i<entry.size();++i){
            if(entry[i]=='(')++depth;
            else if(entry[i]==')'){if(!depth)return {};--depth;}
            else if(!depth&&(entry[i]==' '||entry[i]=='\t'||entry[i]=='\n'))split=i;
        }
        if(depth)return {};
        return split==Name::npos?std::pair{Name{},entry}:std::pair{trim(entry.substr(0,split)),trim(entry.substr(split+1))};
    }
    std::pair<Name,Name> pictureSource(lxb_dom_node_t* image) const{
        auto picture=image?image->parent:nullptr;
        if(!picture||picture->type!=LXB_DOM_NODE_TYPE_ELEMENT||picture->ns!=LXB_NS_HTML||picture->local_name!=LXB_TAG_PICTURE)return {};
        for(auto node=picture->first_child;node&&node!=image;node=node->next){
            if(node->type!=LXB_DOM_NODE_TYPE_ELEMENT||node->ns!=LXB_NS_HTML||node->local_name!=LXB_TAG_SOURCE)continue;
            auto source=lxb_dom_interface_element(node);
            if(!mediaMatches(attr(source,"media")))continue;
            auto type=trim(attr(source,"type"));
            if(!type.empty()&&!supportedImageType(type))continue;
            auto set=attr(source,"srcset");
            if(trim(set).empty())continue;
            return {set,attr(source,"sizes")};
        }
        return {};
    }
    double sourceSize(Name sizes) const{
        if(trim(sizes).empty())return viewport.width;
        size_t start=0;
        while(start<sizes.size()){
            auto end=sizes.find(',',start);
            auto entry=trim(sizes.substr(start,end==sizes.npos?sizes.size()-start:end-start));
            if(end==sizes.npos)start=sizes.size();else start=end+1;
            auto [media,length]=splitSizeEntry(entry);
            if(!media.empty()&&!mediaMatches(media))continue;
            auto value=sizeLength(length);
            if(value>0)return value;
        }
        return viewport.width;
    }
    Name densityImage(Name sourceSet,Name sizes) const{
        Name bestAbove,bestBelow;
        double above=std::numeric_limits<double>::infinity(),below=0;
        Name bestWidthAbove,bestWidthBelow;
        double widthAbove=std::numeric_limits<double>::infinity(),widthBelow=0;
        const double wantedWidth=sourceSize(sizes)*viewport.density;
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
            if(density>=viewport.density&&density<above){above=density;bestAbove=url;}
            else if(density<viewport.density&&density>below){below=density;bestBelow=url;}
        }
        auto selected=bestAbove.empty()?bestBelow:bestAbove;
        if(selected.empty())selected=bestWidthAbove.empty()?bestWidthBelow:bestWidthAbove;
        return selected;
    }
};
} // namespace

Name responsiveSource(lxb_dom_node_t* image,MediaViewport viewport){
    const ImageCandidates candidates{viewport};
    auto [sourceSet,sizes]=candidates.pictureSource(image);
    if(sourceSet.empty()){
        auto element=lxb_dom_interface_element(image);
        sourceSet=attr(element,"srcset");
        sizes=attr(element,"sizes");
    }
    return candidates.densityImage(sourceSet,sizes);
}
} // namespace web::markup
