#pragma once
#include "markup.h"
#include <optional>

namespace web::markup {
struct Rule {
    std::string name,value;
    lxb_css_selector_specificity_t priority;
    const lxb_css_rule_t* group;
    size_t position;
    size_t order=0;
};
bool applyFlexProperty(Item& item,const Item& parent,Name key,Name value);
bool isFlexProperty(Name key);
bool isGridProperty(Name key);
bool supportsGridProperty(Name key,Name value);
bool applyGridProperty(Writer& writer,Item& item,const Item& parent,Name key,Name value);
bool isPositionProperty(Name key);
bool applyPositionProperty(Item& item,const Item& parent,Name key,Name value);
struct GeneratedPresentation {
    Item style;
    std::optional<std::wstring> content;
};
std::optional<ListStyle> listStyleValue(Name value);
std::wstring listMarker(ListStyle kind,long long number,bool suffix=true);
GeneratedPresentation generatedPresentation(const Writer& writer,Element* element,GeneratedPart part,
                                             const Item& host,long long number);
void applyTypographyProperty(const Writer& writer,Item& item,const Item& parent,Name key,Name value);
std::vector<Rule> orderedDeclarations(const Writer& writer,Element* element);
} // namespace web::markup
