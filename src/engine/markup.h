#pragma once
#include "document.h"
#include "markup_text.h"
#include <lexbor/style/style.h>
#include <functional>
#include <unordered_map>
#include <unordered_set>

namespace web::markup {
using Element=lxb_dom_element_t;
enum class GeneratedPart : unsigned { Marker, Before, After, Placeholder, Count };
struct MediaViewport {double width=1280,height=720,density=1;};
struct SheetInput {std::wstring url;std::vector<std::string> media;std::string source;};
using FrameInputs=std::unordered_map<const lxb_dom_node_t*,std::string>;
using SheetInputs=std::unordered_map<const lxb_css_stylesheet_t*,SheetInput>;
inline const lxb_char_t* bytes(Name s){ return reinterpret_cast<const lxb_char_t*>(s.data()); }
inline Name str(const lxb_char_t* s,size_t n){return s?Name(reinterpret_cast<const char*>(s),n):Name{};}
inline Name attr(Element* e,Name key){
    size_t n=0;
    auto value=lxb_dom_element_get_attribute(e,bytes(key),key.size(),&n);
    return str(value,n);
}
inline bool acceptsEmbeddedHtml(Element* element){
    auto type=trim(attr(element,"type"));
    return type.empty()||lower(trim(type.substr(0,type.find(';'))))=="text/html";
}
struct Writer {
    Packet& out;
    std::unordered_map<const lxb_css_rule_t*,size_t> order{};
    std::unordered_map<const lxb_css_rule_t*,std::wstring> urlBases{};
    std::function<std::wstring(Name,std::wstring_view)> resolveUrl{};
    struct FilteredRule {
        const lxb_css_rule_declaration_list_t* declarations;
        lxb_css_selector_specificity_t specificity;
    };
    MediaViewport viewport{};
    int rootFontPx=16;
    std::unordered_set<const lxb_css_rule_t*> blocked{};
    using RuleIndex=std::unordered_map<Element*,std::vector<FilteredRule>>;
    RuleIndex conditional{};
    std::array<RuleIndex,static_cast<unsigned>(GeneratedPart::Count)> generatedRules{};
    void indexSheets(lxb_html_document_t*,const SheetInputs&);
    std::unordered_map<std::string,Span> gridValues{};
    Span put(std::wstring_view);
    Span putUrl(std::wstring_view);
    Span putUrlReference(Name,const lxb_css_rule_t*);
    bool emit(Item);
};
struct Style {
    Item item{};
    bool block=false,hidden=false,listItem=false;
};
void indexFontFace(Writer& writer,Name source,size_t preludeEnd,const std::wstring* base);
Style compute(Writer&,Element*,Name,const Item&,bool embeddedObject=false);
bool matchesMedia(Name raw,MediaViewport viewport);
// The returned view borrows the HTML attributes of the image or its picture.
Name responsiveSource(lxb_dom_node_t* image,MediaViewport viewport);
void buildSnapshot(Packet& packet,lxb_html_document_t* doc,Name url,MediaViewport viewport,const SheetInputs& sheets,const FrameInputs& frames,
                   std::unordered_map<const lxb_dom_node_t*,DomNodeId>& domIds,DomNodeId& nextDomId);
} // namespace web::markup
