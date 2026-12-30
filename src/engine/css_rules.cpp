#include "css_rules.h"
#include "css_values.h"
#include <algorithm>
#include <tuple>

namespace web::markup {
namespace {
lxb_status_t append(const lxb_char_t* data,size_t n,void* context){
    auto& result=*static_cast<std::string*>(context);
    if(result.size()+n>1024)return LXB_STATUS_ERROR;
    result+=str(data,n);
    return LXB_STATUS_OK;
}
lxb_status_t matched(Element*,const lxb_css_rule_declaration_t* declaration,void* context,
                     lxb_css_selector_specificity_t specificity,bool weak){
    // Unparsed var() values share a single UNDEF slot across properties.
    // Only that slot needs the shadowed declarations for our cascade.
    if(weak&&declaration->type!=LXB_CSS_PROPERTY__UNDEF)return LXB_STATUS_OK;
    auto& rules=*static_cast<std::vector<Rule>*>(context);
    if(rules.size()>=96)return LXB_STATUS_OK;
    Rule rule{{},{},specificity,declaration->rule.parent,declaration->offset.name_begin};
    if(lxb_css_property_serialize_name(declaration->u.user,declaration->type,append,&rule.name)||
       lxb_css_property_serialize(declaration->u.user,declaration->type,append,&rule.value))return LXB_STATUS_OK;
    if(rule.name.starts_with("--"))return LXB_STATUS_OK;
    if(declaration->type==LXB_CSS_PROPERTY__UNDEF&&!trim(rule.value).starts_with("var(")&&!isFlexProperty(rule.name)&&!isPositionProperty(rule.name))return LXB_STATUS_OK;
    rules.push_back(std::move(rule));
    return LXB_STATUS_OK;
}
// Whole-value var() references, including inherited custom properties and
// fallbacks. A short chain limit prevents cycles from expanding indefinitely.
std::string variable(Element* element,Name expr,unsigned depth=0){
    expr=trim(expr);
    if(!expr.starts_with("var("))return std::string(expr);
    if(depth>=8||!expr.ends_with(')'))return {};
    expr=expr.substr(4,expr.size()-5);
    auto comma=expr.find(',');
    auto key=trim(expr.substr(0,comma));
    if(!key.starts_with("--")||key.size()>128)return {};
    for(auto node=lxb_dom_interface_node(element);node;node=node->parent){
        if(node->type!=LXB_DOM_NODE_TYPE_ELEMENT)continue;
        auto e=lxb_dom_interface_element(node);
        auto decl=lxb_dom_element_style_by_name(e,bytes(key),key.size());
        if(!decl||decl->type!=LXB_CSS_PROPERTY__CUSTOM)continue;
        auto& value=decl->u.custom->value;
        if(value.length>1024)return {};
        auto resolved=variable(e,str(value.data,value.length),depth+1);
        if(!resolved.empty())return resolved;
        break;
    }
    return comma==expr.npos?std::string{}:variable(element,expr.substr(comma+1),depth+1);
}
void expandFont(const Rule& rule,std::vector<Rule>& out){
    Name rest=trim(rule.value),weight="normal",stretch="normal",style="normal";
    std::string variant="normal";
    auto word=[&]{
        auto end=rest.find_first_of(" \t\r\n/");
        auto part=rest.substr(0,end);
        rest=end==rest.npos?Name{}:trim(rest.substr(end));
        return part;
    };
    while(!rest.empty()){
        auto token=word();
        if(token=="normal")continue;
        if(token=="italic"||token=="oblique"){style=token;continue;}
        if(token!="normal"&&parseFontVariant(token,variantAllGroups)){
            if(variant=="normal")variant=std::string(token);
            else variant+=" "+std::string(token);
            continue;
        }
        if(token=="bold"||token=="bolder"||token=="lighter"||fontWeightValue(token)){weight=token;continue;}
        if(token=="ultra-condensed"||token=="extra-condensed"||token=="condensed"||token=="semi-condensed"||
           token=="semi-expanded"||token=="expanded"||token=="extra-expanded"||token=="ultra-expanded"){
            stretch=token;continue;
        }
        if(!fontSizeKeyword(token)&&!token.ends_with("px")&&!token.ends_with("em")&&!token.ends_with("rem")&&
           !token.ends_with("pt")&&!token.ends_with('%'))return;
        Name lineHeight="normal";
        if(rest.starts_with('/')){
            rest=trim(rest.substr(1));
            auto end=rest.find_first_of(" \t\r\n");
            lineHeight=rest.substr(0,end);
            rest=end==rest.npos?Name{}:trim(rest.substr(end));
            if(lineHeight.empty())return;
        }
        if(rest.empty())return;
        auto add=[&](const char* key,Name value){
            out.push_back({key,std::string(value),rule.priority,rule.group,rule.position});
        };
        add("font-weight",weight);add("font-stretch",stretch);add("font-style",style);add("font-variant",variant);add("font-size",token);
        add("line-height",lineHeight);add("font-family",rest);
        return;
    }
}

bool conditionSpace(char value){return value==' '||value=='\t'||value=='\r'||value=='\n'||value=='\f';}
size_t conditionOperator(Name condition,Name operation){
    unsigned depth=0;
    char quote=0;
    for(size_t i=0;i+operation.size()<=condition.size();++i){
        auto value=condition[i];
        if(quote){if(value==quote)quote=0;continue;}
        if(value=='\''||value=='"'){quote=value;continue;}
        if(value=='('){++depth;continue;}
        if(value==')'){if(depth)--depth;continue;}
        if(!depth&&condition.substr(i,operation.size())==operation&&i&&
           i+operation.size()<condition.size()&&conditionSpace(condition[i-1])&&
           conditionSpace(condition[i+operation.size()]))return i;
    }
    return Name::npos;
}
bool supportsCondition(Name condition,unsigned depth=0){
    if(depth>16)return false;
    condition=trim(condition);
    auto folded=lower(condition);
    condition=folded;
    if(auto split=conditionOperator(condition,"or");split!=condition.npos)
        return supportsCondition(condition.substr(0,split),depth+1)||
               supportsCondition(condition.substr(split+2),depth+1);
    if(auto split=conditionOperator(condition,"and");split!=condition.npos)
        return supportsCondition(condition.substr(0,split),depth+1)&&
               supportsCondition(condition.substr(split+3),depth+1);
    if(condition.starts_with("not "))return !supportsCondition(condition.substr(4),depth+1);
    if(condition.size()>=2&&condition.front()=='('&&condition.back()==')')
        return supportsCondition(condition.substr(1,condition.size()-2),depth+1);
    auto colon=condition.find(':');
    if(colon==condition.npos)return false;
    auto property=lower(trim(condition.substr(0,colon)));
    auto value=lower(trim(condition.substr(colon+1)));
    if(property=="color"||property=="background-color"||property=="border-color")
        return value=="inherit"||value=="initial"||value=="unset"||value=="revert"||
            color(value,0x01020304u)!=0x01020304u;
    if(property=="text-align")return value=="left"||value=="right"||value=="center"||value=="justify"||
        value=="start"||value=="end"||value=="inherit"||value=="initial"||value=="unset"||value=="revert";
    if(property=="font-weight")return value=="normal"||value=="bold"||value=="bolder"||value=="lighter"||
        value=="inherit"||value=="initial"||value=="unset"||value=="revert"||fontWeightValue(value).has_value();
    if(property=="font-stretch")return value=="inherit"||value=="initial"||value=="unset"||value=="revert"||
        fontStretchValue(value).has_value();
    if(property=="font-style")return value=="normal"||value=="italic"||value=="oblique"||
        value=="inherit"||value=="initial"||value=="unset"||value=="revert";
    if(property=="font-size")return fontSizeValue(value,16).has_value();
    if(property=="text-transform")return value=="none"||value=="capitalize"||value=="uppercase"||value=="lowercase"||
        value=="inherit"||value=="initial"||value=="unset"||value=="revert";
    if(property=="white-space")return value=="inherit"||value=="initial"||value=="unset"||value=="revert"||
        whiteSpaceValue(value).has_value();
    if(property=="font-variant")return value=="inherit"||value=="initial"||value=="unset"||value=="revert"||
        parseFontVariant(value,variantAllGroups).has_value();
    if(property=="font-variant-caps")return value=="inherit"||value=="initial"||value=="unset"||value=="revert"||
        parseFontVariant(value,variantCapsGroup).has_value();
    if(property=="font-variant-ligatures")return value=="inherit"||value=="initial"||value=="unset"||value=="revert"||
        parseFontVariant(value,variantLigaturesGroups).has_value();
    if(property=="font-variant-numeric")return value=="inherit"||value=="initial"||value=="unset"||value=="revert"||
        parseFontVariant(value,variantNumericGroups).has_value();
    if(property=="font-variant-east-asian")return value=="inherit"||value=="initial"||value=="unset"||value=="revert"||
        parseFontVariant(value,variantEastAsianGroups).has_value();
    if(property=="font-variant-position")return value=="inherit"||value=="initial"||value=="unset"||value=="revert"||
        parseFontVariant(value,variantPositionGroup).has_value();
    if(property=="font-variant-alternates")return value=="inherit"||value=="initial"||value=="unset"||value=="revert"||
        parseFontVariant(value,variantAlternatesGroup).has_value();
    if(property=="letter-spacing")return value=="normal"||value=="inherit"||value=="initial"||
        value=="unset"||value=="revert"||spacingLength(value,16).has_value();
    if(property=="word-spacing")return value=="normal"||value=="inherit"||value=="initial"||
        value=="unset"||value=="revert"||spacingLength(value,16).has_value();
    if(property=="line-height")return value=="normal"||value=="inherit"||value=="initial"||
        value=="unset"||value=="revert"||lineHeightValue(value,16).has_value();
    if(property=="text-decoration"||property=="text-decoration-line"){
        if(value=="none"||value=="inherit"||value=="initial"||value=="unset"||value=="revert")return true;
        bool underline=false,strike=false,overline=false;
        while(!value.empty()){
            auto split=value.find_first_of(" \t\r\n\f");
            auto word=value.substr(0,split);
            if(word=="underline")underline=true;
            else if(word=="line-through")strike=true;
            else if(word=="overline")overline=true;
            else return false;
            if(split==value.npos)break;
            value=trim(value.substr(split));
        }
        return underline||strike||overline;
    }
    if(property=="overflow")return value=="visible"||value=="hidden"||value=="clip"||value=="auto"||value=="scroll"||value=="inherit"||
        value=="initial"||value=="unset"||value=="revert";
    if(property=="display")
        return value=="block"||value=="inline"||value=="inline-block"||value=="list-item"||
               value=="none"||value=="contents"||value=="flex"||value=="inline-flex";
    if(isPositionProperty(property)){Item item;return applyPositionProperty(item,Item{},property,value);}
    if(isFlexProperty(property)){Item item;return applyFlexProperty(item,Item{},property,value);}
    static constexpr Name lengths[]={"width","height","min-width","max-width","min-height","max-height",
                                     "inline-size","block-size","min-inline-size","max-inline-size",
                                     "min-block-size","max-block-size"};
    if(property=="border-radius"){
        auto radius=boxLength(value,16);
        return value=="inherit"||(radius&&(radius->unit==SizeUnit::Pixels||radius->unit==SizeUnit::Percent));
    }
    if(std::find(std::begin(lengths),std::end(lengths),property)==std::end(lengths))return false;
    return value=="inherit"||boxLength(value,16).has_value();
}
void indexRuleList(Writer& writer,lxb_css_rule_list_t* list,size_t& order,
                   const std::wstring* base,unsigned depth=0){
    if(!list||depth>64)return;
    for(auto rule=list->first;rule;rule=rule->next){
        lxb_css_rule_list_t* nested=nullptr;
        lxb_css_rule_declaration_list_t* declarations=nullptr;
        if(rule->type==LXB_CSS_RULE_STYLE){
            auto style=lxb_css_rule_style(rule);
            declarations=style->declarations;
            nested=style->child;
        }else if(rule->type==LXB_CSS_RULE_BAD_STYLE){
            auto style=lxb_css_rule_bad_style(rule);
            declarations=style->declarations;
            nested=style->child;
        }else if(rule->type==LXB_CSS_RULE_AT_RULE){
            auto at=lxb_css_rule_at(rule);
            if(at->type==LXB_CSS_AT_RULE__UNDEF&&at->u.undef)nested=at->u.undef->block;
            else if(at->type==LXB_CSS_AT_RULE__CUSTOM&&at->u.custom){
                auto name=lower(str(at->u.custom->name.data,at->u.custom->name.length));
                if(name!="supports"||supportsCondition(str(at->u.custom->prelude.data,
                                                            at->u.custom->prelude.length)))
                    nested=at->u.custom->block;
            }
            else if(at->type==LXB_CSS_AT_RULE_MEDIA&&at->u.media)nested=at->u.media->block;
        }
        if(declarations){
            auto key=&declarations->rule;
            writer.order.emplace(key,++order);
            if(base)writer.urlBases.emplace(key,*base);
        }
        indexRuleList(writer,nested,order,base,depth+1);
    }
}
} // namespace

void Writer::indexSheets(lxb_html_document_t* doc,
                         const std::unordered_map<const lxb_css_stylesheet_t*,std::wstring>& bases){
    auto sheets=doc->dom_document.css->stylesheets;
    size_t next=0;
    for(size_t i=0;i<lexbor_array_length(sheets);++i){
        auto sheet=static_cast<lxb_css_stylesheet_t*>(lexbor_array_get(sheets,i));
        if(!sheet||!sheet->root||sheet->root->type!=LXB_CSS_RULE_LIST)continue;
        auto base=bases.find(sheet);
        indexRuleList(*this,lxb_css_rule_list(sheet->root),next,base==bases.end()?nullptr:&base->second);
    }
}

std::vector<Rule> orderedDeclarations(const Writer& writer,Element* e){
    // Lexbor supplies matches and specificity, including inline and !important
    // declarations. The style pass resolves inheritance and relative values.
    std::vector<Rule> found,rules;
    lxb_dom_element_style_walk(e,matched,&found,true);
    for(auto& rule:found){
        if(trim(rule.value).starts_with("var("))rule.value=variable(e,rule.value);
        if(rule.value.empty())continue;
        if(rule.name=="font")expandFont(rule,rules);
        else rules.push_back(std::move(rule));
    }
    // Shorthands and deferred var() values can have a different property ID
    // from a competing longhand. Break ties in document and declaration order.
    for(auto& rule:rules)
        if(auto it=writer.order.find(rule.group);it!=writer.order.end())rule.order=it->second;
    std::stable_sort(rules.begin(),rules.end(),[](auto& a,auto& b){
        return std::tie(a.priority,a.order,a.position)<std::tie(b.priority,b.order,b.position);
    });
    return rules;
}
} // namespace web::markup
