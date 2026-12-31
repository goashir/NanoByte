#pragma once
#include "markup.h"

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
unsigned markerColor(const Writer& writer,Element* element,unsigned inherited);
std::vector<Rule> orderedDeclarations(const Writer& writer,Element* element);
} // namespace web::markup
