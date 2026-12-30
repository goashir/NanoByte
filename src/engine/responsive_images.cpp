#include "markup.h"
#include <lexbor/dom/interface.h>
#include <algorithm>
#include <charconv>
#include <cmath>
#include <limits>

namespace web::markup {
bool matchesMedia(Name raw,double viewportWidth){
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

namespace {
struct ImageCandidates {
    double targetDensity;
    double viewportWidth;
    double sizeLength(Name raw) const{
        auto normalized=lower(trim(raw));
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
        auto type=lower(trim(raw));
        if(auto parameter=type.find(';');parameter!=type.npos)type.resize(parameter);
        auto mime=trim(type);
        if(mime=="image/svg+xml")return true;
        if(mime!="image/png"&&mime!="image/jpeg"&&mime!="image/gif"&&mime!="image/webp"&&mime!="image/avif")return false;
        return supportsImageMime(wide(mime));
    }
    std::pair<Name,Name> splitSizeEntry(Name entry) const{
        entry=trim(entry);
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
            auto type=trim(attr(source,"type"));
            if(!type.empty()&&!supportedImageType(type))continue;
            auto set=attr(source,"srcset");
            if(trim(set).empty())continue;
            return {set,attr(source,"sizes")};
        }
        return {};
    }
    double sourceSize(Name sizes) const{
        if(trim(sizes).empty())return viewportWidth;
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
        return viewportWidth;
    }
    Name densityImage(Name sourceSet,Name sizes) const{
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
        return selected;
    }
};
} // namespace

Name responsiveSource(lxb_dom_node_t* image,double density,double viewportWidth){
    const ImageCandidates candidates{density,viewportWidth};
    auto [sourceSet,sizes]=candidates.pictureSource(image);
    if(sourceSet.empty()){
        auto element=lxb_dom_interface_element(image);
        sourceSet=attr(element,"srcset");
        sizes=attr(element,"sizes");
    }
    return candidates.densityImage(sourceSet,sizes);
}
} // namespace web::markup
