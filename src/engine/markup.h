#pragma once
#include "document.h"
#include "markup_text.h"
#include <lexbor/style/style.h>
#include <functional>
#include <unordered_map>

namespace web::markup {
using Element=lxb_dom_element_t;
inline const lxb_char_t* bytes(Name s){ return reinterpret_cast<const lxb_char_t*>(s.data()); }
inline Name str(const lxb_char_t* s,size_t n){return s?Name(reinterpret_cast<const char*>(s),n):Name{};}
inline Name attr(Element* e,Name key){
    size_t n=0;
    auto value=lxb_dom_element_get_attribute(e,bytes(key),key.size(),&n);
    return str(value,n);
}
struct Writer {
    Packet& out;
    std::unordered_map<const lxb_css_rule_t*,size_t> order{};
    std::unordered_map<const lxb_css_rule_t*,std::wstring> urlBases{};
    std::function<std::wstring(Name,std::wstring_view)> resolveUrl{};
    void indexSheets(lxb_html_document_t*,const std::unordered_map<const lxb_css_stylesheet_t*,std::wstring>&);
    Span put(std::wstring_view);
    Span putUrl(std::wstring_view);
    Span putUrlReference(Name,const lxb_css_rule_t*);
    bool emit(Item);
};
struct Style {
    Item item{};
    bool block=false,hidden=false,listItem=false;
};
Style compute(Writer&,Element*,Name,const Item&);
bool matchesMedia(Name raw,double viewportWidth);
// The returned view borrows the HTML attributes of the image or its picture.
Name responsiveSource(lxb_dom_node_t* image,double density,double viewportWidth);
void buildSnapshot(Packet& packet,lxb_html_document_t* doc,Name url,float density,float viewportWidth,
                   const std::unordered_map<const lxb_css_stylesheet_t*,std::wstring>& sheetBases,
                   std::unordered_map<const lxb_dom_node_t*,DomNodeId>& domIds,DomNodeId& nextDomId);
} // namespace web::markup
