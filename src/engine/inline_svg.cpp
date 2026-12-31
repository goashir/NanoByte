#include "inline_svg.h"
#include <windows.h>
#include <wincrypt.h>
#include <algorithm>
#include <cstdio>

namespace web::markup {
namespace {
// Reconstruct only static shapes. Do not copy source markup, scripts, event
// attributes, URLs, text, foreign objects or external image references.
bool shape(std::string& xml,Element* element,Name color,unsigned depth,unsigned& count){
    if(depth>32||++count>256)return false;
    size_t length=0;
    auto local=lxb_dom_element_local_name(element,&length);
    auto name=str(local,length);
    constexpr Name allowed[]={"svg","g","path","rect","line","ellipse","circle","polygon","polyline"};
    if(std::find(std::begin(allowed),std::end(allowed),name)==std::end(allowed))return true;
    xml+='<';
    xml+=name;
    if(!depth)xml+=" xmlns=\"http://www.w3.org/2000/svg\"";
    constexpr Name attributes[]={"width","height","viewBox","d","points","x","y","x1","x2","y1","y2",
        "cx","cy","r","rx","ry","transform","opacity","fill","fill-rule","fill-opacity","stroke",
        "stroke-opacity","stroke-width","stroke-linecap","stroke-linejoin","stroke-dasharray","stroke-dashoffset"};
    for(auto key:attributes){
        auto raw=trim(attr(element,key));
        if(raw.empty()&&key=="viewBox")raw=trim(attr(element,"viewbox"));
        if(raw.empty())continue;
        if(raw.size()>12000||xml.size()+raw.size()>12000)return false;
        if(raw.find_first_of("\"<>&'")!=Name::npos)continue;
        if(key=="fill"||key=="stroke"){
            auto paint=lower(raw);
            if(paint.find("url")!=Name::npos||paint.find('\\')!=Name::npos)continue;
            if(paint=="currentcolor")raw=color;
        }
        xml+=' ';xml+=key;xml+="=\"";xml+=raw;xml+='"';
    }
    xml+='>';
    for(auto child=lxb_dom_interface_node(element)->first_child;child;child=child->next){
        if(child->type==LXB_DOM_NODE_TYPE_ELEMENT&&child->ns==LXB_NS_SVG&&
           !shape(xml,lxb_dom_interface_element(child),color,depth+1,count))return false;
    }
    xml+="</";xml+=name;xml+='>';
    return xml.size()<=12000;
}
}

std::wstring inlineSvg(Element* element,unsigned color){
    std::string xml;
    unsigned count=0;
    char rgb[8]{};
    std::snprintf(rgb,sizeof(rgb),"#%06x",color&0xffffff);
    if(!shape(xml,element,rgb,0,count)||xml.empty())return {};
    DWORD size=DWORD(4*((xml.size()+2)/3)+1);
    std::wstring result(inlineSvgPrefix);
    result.resize(result.size()+size);
    if(!CryptBinaryToStringW(reinterpret_cast<const BYTE*>(xml.data()),DWORD(xml.size()),
        CRYPT_STRING_BASE64|CRYPT_STRING_NOCRLF,result.data()+inlineSvgPrefix.size(),&size))return {};
    result.resize(inlineSvgPrefix.size()+size);
    return result;
}
std::string svgPayload(std::wstring_view url){
    if(!url.starts_with(inlineSvgPrefix)||url.size()>inlineSvgLimit)return {};
    url.remove_prefix(inlineSvgPrefix.size());
    if(url.empty())return {};
    std::string output(url.size(),0);
    DWORD size=DWORD(output.size());
    if(!CryptStringToBinaryW(url.data(),DWORD(url.size()),CRYPT_STRING_BASE64,
        reinterpret_cast<BYTE*>(output.data()),&size,nullptr,nullptr))return {};
    output.resize(size);
    return output;
}
}
