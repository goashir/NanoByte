#include "css_rules.h"
#include "css_values.h"
#include <algorithm>
#include <tuple>
#include <lexbor/selectors/selectors.h>
#include <lexbor/css/selectors/pseudo.h>
#include <lexbor/dom/interfaces/character_data.h>
#include <memory>

namespace web::markup {
namespace {
lxb_status_t append(const lxb_char_t* data,size_t n,void* context){
    auto& result=*static_cast<std::string*>(context);
    if(result.size()+n>1024)return LXB_STATUS_ERROR;
    result+=str(data,n);
    return LXB_STATUS_OK;
}
struct MatchContext {const Writer& writer;std::vector<Rule>& rules;};
lxb_status_t matched(Element*,const lxb_css_rule_declaration_t* declaration,void* context,
                     lxb_css_selector_specificity_t specificity,bool weak){
    // Unparsed var() values share a single UNDEF slot across properties.
    // Only that slot needs the shadowed declarations for our cascade.
    auto& match=*static_cast<MatchContext*>(context);
    if(match.writer.blocked.contains(declaration->rule.parent))return LXB_STATUS_OK;
    if(weak&&match.writer.blocked.empty()&&declaration->type!=LXB_CSS_PROPERTY__UNDEF)return LXB_STATUS_OK;
    auto& rules=match.rules;
    if(rules.size()>=96)return LXB_STATUS_OK;
    Rule rule{{},{},specificity,declaration->rule.parent,declaration->offset.name_begin};
    if(lxb_css_property_serialize_name(declaration->u.user,declaration->type,append,&rule.name)||
       lxb_css_property_serialize(declaration->u.user,declaration->type,append,&rule.value))return LXB_STATUS_OK;
    if(rule.name.starts_with("--"))return LXB_STATUS_OK;
    if(declaration->type==LXB_CSS_PROPERTY__UNDEF&&rule.value.find("var(")==std::string::npos&&
       !isFlexProperty(rule.name)&&!isPositionProperty(rule.name)&&!isGridProperty(rule.name)&&
       !rule.name.starts_with("scroll-margin")&&!rule.name.starts_with("scroll-padding")&&
       rule.name!="list-style-image"&&rule.name!="list-style-position"&&rule.name!="list-style"&&rule.name!="scroll-behavior"&&rule.name!="scrollbar-width"&&rule.name!="scrollbar-color"&&
       !rule.name.starts_with("overscroll-behavior")&&rule.name!="overflow-x"&&rule.name!="overflow-y"&&rule.name!="aspect-ratio"&&rule.name!="text-overflow"&&rule.name!="word-break"&&rule.name!="overflow-wrap"&&rule.name!="word-wrap"&&
       rule.name!="text-shadow"&&rule.name!="box-shadow"&&!rule.name.starts_with("outline")&&rule.name!="text-decoration-style"&&rule.name!="text-decoration-color"&&rule.name!="text-decoration-thickness"&&rule.name!="text-underline-offset"&&
       rule.name!="caption-side"&&rule.name!="empty-cells"&&rule.name!="border-collapse"&&rule.name!="border-spacing"&&rule.name!="table-layout"&&rule.name!="background"&&rule.name!="background-image"&&rule.name!="background-position"&&rule.name!="background-position-x"&&rule.name!="background-position-y"&&rule.name!="background-size"&&rule.name!="background-repeat"&&rule.name!="background-attachment"&&rule.name!="background-origin"&&rule.name!="background-clip"&&rule.name!="tab-size"&&rule.name!="accent-color"&&rule.name!="user-select"&&rule.name!="-webkit-user-select"&&rule.name!="cursor"&&rule.name!="pointer-events"&&rule.name!="visibility"&&rule.name!="opacity"&&!trim(rule.value).starts_with("fit-content")&&
       trim(rule.value)!="min-content"&&trim(rule.value)!="max-content"&&
       lower(rule.value).find("calc(")==std::string::npos)return LXB_STATUS_OK;
    rules.push_back(std::move(rule));
    return LXB_STATUS_OK;
}
struct CustomValue {
    const Writer& writer;
    Name name;
    const lxb_css_rule_declaration_t* best=nullptr;
    lxb_css_selector_specificity_t priority=0;
    size_t order=0;
};
lxb_status_t customValue(Element*,const lxb_css_rule_declaration_t* declaration,void* context,
                          lxb_css_selector_specificity_t priority,bool){
    auto& match=*static_cast<CustomValue*>(context);
    if(declaration->type!=LXB_CSS_PROPERTY__CUSTOM||!declaration->u.custom||
       match.writer.blocked.contains(declaration->rule.parent))return LXB_STATUS_OK;
    const auto& name=declaration->u.custom->name;
    if(str(name.data,name.length)!=match.name)return LXB_STATUS_OK;
    const auto found=match.writer.order.find(declaration->rule.parent);
    const size_t order=found==match.writer.order.end()?0:found->second;
    if(!match.best||std::tie(priority,order,declaration->offset.name_begin)>
       std::tie(match.priority,match.order,match.best->offset.name_begin)){
        match.best=declaration;match.priority=priority;match.order=order;
    }
    return LXB_STATUS_OK;
}

const lxb_css_rule_declaration_t* findVariable(const Writer& writer,Element* element,Name key){
    if(writer.blocked.empty()&&writer.conditional.empty())
        return lxb_dom_element_style_by_name(element,bytes(key),key.size());
    CustomValue match{writer,key};
    lxb_dom_element_style_walk(element,customValue,&match,true);
    if(auto found=writer.conditional.find(element);found!=writer.conditional.end()){
        for(const auto& entry:found->second)for(auto rule=entry.declarations->first;rule;rule=rule->next){
            if(rule->type!=LXB_CSS_RULE_DECLARATION)continue;
            auto declaration=lxb_css_rule_declaration(rule);
            auto priority=entry.specificity;
            lxb_css_selector_sp_set_i(priority,declaration->important?1:0);
            customValue(element,declaration,&match,priority,false);
        }
    }
    return match.best;
}

// Expand bounded var() references inside calculations, including conditional overrides.
std::string variable(const Writer& writer,Element* element,Name expr,unsigned depth=0){
    expr=trim(expr);
    if(depth>=8||expr.size()>1024)return {};
    std::string output;
    char quote=0;
    for(size_t i=0;i<expr.size();){
        if(quote){
            if(expr[i]=='\\'&&i+1<expr.size())output+=expr[i++];
            else if(expr[i]==quote)quote=0;
            output+=expr[i++];
            continue;
        }
        if(expr[i]=='"'||expr[i]=='\''){quote=expr[i];output+=expr[i++];continue;}
        if(!expr.substr(i).starts_with("var(")){output+=expr[i++];continue;}
        size_t end=i+4,comma=Name::npos;
        unsigned level=1;
        char nestedQuote=0;
        for(;end<expr.size();++end){
            const char c=expr[end];
            if(nestedQuote){
                if(c=='\\'&&end+1<expr.size())++end;
                else if(c==nestedQuote)nestedQuote=0;
            }else if(c=='"'||c=='\'')nestedQuote=c;
            else if(c=='(')++level;
            else if(c==')'&&!--level)break;
            else if(c==','&&level==1&&comma==Name::npos)comma=end;
        }
        if(end==expr.size())return {};
        const auto key=trim(expr.substr(i+4,(comma==Name::npos?end:comma)-i-4));
        if(!key.starts_with("--")||key.size()>128)return {};
        std::string resolved;
        for(auto node=lxb_dom_interface_node(element);node;node=node->parent){
            if(node->type!=LXB_DOM_NODE_TYPE_ELEMENT)continue;
            auto e=lxb_dom_interface_element(node);
            auto declaration=findVariable(writer,e,key);
            if(!declaration||declaration->type!=LXB_CSS_PROPERTY__CUSTOM)continue;
            const auto& value=declaration->u.custom->value;
            resolved=variable(writer,e,str(value.data,value.length),depth+1);
            break;
        }
        if(resolved.empty()&&comma!=Name::npos)resolved=variable(writer,element,expr.substr(comma+1,end-comma-1),depth+1);
        if(resolved.empty()||output.size()+resolved.size()>1024)return {};
        output+=resolved;
        i=end+1;
    }
    return output;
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
// Parse a single layer before emitting anything. A slash or comma inside a
// quoted URL, a color function or a gradient is part of that component.
bool expandBackground(const Rule& source,std::vector<Rule>& output){
    const Name raw=trim(source.value);
    const auto folded=lower(raw);
    if(folded=="initial"||folded=="unset"||folded=="revert"||folded=="none"){
        output.push_back({"background","none",source.priority,source.group,source.position});
        return true;
    }
    std::array<Name,16> parts{};
    size_t count=0;
    for(size_t i=0;i<raw.size();){
        if(conditionSpace(raw[i])){++i;continue;}
        if(count==parts.size())return false;
        size_t start=i;
        if(raw[i]=='/'){parts[count++]=raw.substr(i++,1);continue;}
        char quote=0;
        unsigned level=0;
        for(;i<raw.size();++i){
            char c=raw[i];
            if(c=='\\'&&i+1<raw.size()){++i;continue;}
            if(quote){if(c==quote)quote=0;continue;}
            if(c=='\''||c=='"')quote=c;
            else if(c=='(')++level;
            else if(c==')'){if(!level)return false;--level;}
            else if(!level&&(conditionSpace(c)||c=='/'))break;
            else if(!level&&c==',')return false;
        }
        if(quote||level||i==start)return false;
        parts[count++]=raw.substr(start,i-start);
    }
    if(!count)return false;
    Name image,ink,attachment,origin,clip;
    std::string position,size,repeat;
    for(size_t i=0;i<count;++i){
        auto token=lower(parts[i]);
        if(token=="none"||cssUrl(parts[i])||token.starts_with("linear-gradient(")||
           token.starts_with("radial-gradient(")||token.starts_with("repeating-linear-gradient(")){
            if(!image.empty())return false;
            if(token.find("gradient(")!=token.npos&&!token.starts_with("url(")){
                Item check;
                if(!gradient(parts[i],check,false,0xff000000))return false;
            }
            image=parts[i];
        }else if(backgroundBoxValue(token)){
            if(origin.empty())origin=parts[i];
            else if(clip.empty())clip=parts[i];
            else return false;
        }else if(backgroundAttachmentValue(token)){
            if(!attachment.empty())return false;
            attachment=parts[i];
        }else if(backgroundRepeatValue(token)){
            if(!repeat.empty())return false;
            repeat=token;
            if(i+1<count){
                auto pair=token+" "+lower(parts[i+1]);
                if(backgroundRepeatValue(pair)){repeat=std::move(pair);++i;}
            }
        }else if(backgroundPosition(token)){
            if(!position.empty())return false;
            position=token;
            while(i+1<count&&backgroundPosition(lower(parts[i+1])))position+=" "+lower(parts[++i]);
            if(!backgroundPosition(position))return false;
            if(i+1<count&&parts[i+1]=="/"){
                if(i+2>=count)return false;
                i+=2;
                size=lower(parts[i]);
                if(size!="cover"&&size!="contain"){
                    if(!backgroundSize(size))return false;
                    if(i+1<count){
                        auto pair=size+" "+lower(parts[i+1]);
                        if(backgroundSize(pair)){size=std::move(pair);++i;}
                    }
                }
            }
        }else{
            if(!ink.empty()||color(token,0)!=color(token,1))return false;
            ink=parts[i];
        }
    }
    auto add=[&](const char* property,Name value){
        if(!value.empty())output.push_back({property,std::string(value),source.priority,source.group,source.position});
    };
    add("background","none");
    add("background-color",ink);
    add("background-image",image);
    add("background-position",position);
    add("background-size",size);
    add("background-repeat",repeat);
    add("background-attachment",attachment);
    add("background-origin",origin);
    add("background-clip",clip.empty()?origin:clip);
    return true;
}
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
    if(property=="background-position"||property=="background-position-x"||property=="background-position-y"){
        auto axis=property=="background-position"?BackgroundAxis::Both:
            property=="background-position-x"?BackgroundAxis::X:BackgroundAxis::Y;
        return value=="inherit"||value=="initial"||value=="unset"||value=="revert"||backgroundPosition(value,axis).has_value();
    }
    if(property=="background"){
        std::vector<Rule> expanded;
        return expandBackground({"background",value,0,nullptr,0},expanded);
    }
    if(property=="background-repeat")
        return value=="inherit"||value=="initial"||value=="unset"||value=="revert"||backgroundRepeatValue(value).has_value();
    if(property=="background-attachment")
        return value=="inherit"||value=="initial"||value=="unset"||value=="revert"||backgroundAttachmentValue(value).has_value();
    if(property=="background-origin"||property=="background-clip")
        return value=="inherit"||value=="initial"||value=="unset"||value=="revert"||backgroundBoxValue(value).has_value();
    if(property=="accent-color")
        return value=="auto"||value=="inherit"||value=="initial"||value=="unset"||value=="revert"||
            color(value,0)!=0||color(value,1)==0;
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
        Item item;
        return applyTextDecoration(item,Item{},value,property=="text-decoration");
    }
    if(property=="text-decoration-style")return value=="inherit"||value=="initial"||value=="unset"||
        value=="revert"||decorationStyleValue(value).has_value();
    if(property=="overflow")return value=="visible"||value=="hidden"||value=="clip"||value=="auto"||value=="scroll"||value=="inherit"||
        value=="initial"||value=="unset"||value=="revert";
    if(property=="caption-side"||property=="empty-cells")
        return value=="inherit"||value=="initial"||value=="unset"||value=="revert"||
            (property=="caption-side"?(value=="top"||value=="bottom"):(value=="show"||value=="hide"));
    if(property=="border-collapse")return value=="collapse"||value=="separate"||value=="inherit"||
        value=="initial"||value=="unset"||value=="revert";
    if(property=="border-spacing")return value=="inherit"||value=="initial"||value=="unset"||
        value=="revert"||borderSpacingValue(value,16).has_value();
    if(property=="table-layout")return value=="auto"||value=="fixed"||value=="inherit"||
        value=="initial"||value=="unset"||value=="revert";
    if(property=="display")
        return value=="block"||value=="inline"||value=="inline-block"||value=="list-item"||
               value=="none"||value=="contents"||value=="flex"||value=="inline-flex"||value=="grid"||value=="inline-grid"||
               value=="table"||value=="inline-table"||value=="table-row"||value=="table-cell"||value=="table-row-group";
    if(isGridProperty(property)){return supportsGridProperty(property,value);}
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
    return value=="inherit"||boxSizingLength(value,16).has_value();
}
struct ConditionalMatch {
    Writer::RuleIndex& index;
    const lxb_css_rule_declaration_list_t* declarations;
    size_t& budget;
};
lxb_status_t collectConditional(lxb_dom_node_t* node,lxb_css_selector_specificity_t specificity,void* context){
    auto& match=*static_cast<ConditionalMatch*>(context);
    if(!match.budget)return LXB_STATUS_STOP;
    --match.budget;
    if(node->type!=LXB_DOM_NODE_TYPE_ELEMENT)return LXB_STATUS_OK;
    auto& rules=match.index[lxb_dom_interface_element(node)];
    if(!rules.empty()&&rules.back().declarations==match.declarations)
        rules.back().specificity=std::max(rules.back().specificity,specificity);
    else if(rules.size()<96)rules.push_back({match.declarations,specificity});
    return LXB_STATUS_OK;
}

struct SelectorDeleter {
    void operator()(lxb_selectors_t* value) const{if(value)lxb_selectors_destroy(value,true);}
};

struct SheetIndex {
    Writer& writer;
    lxb_dom_node_t* root;
    Name source;
    const std::wstring* base;
    size_t& order;
    size_t& budget;
    std::unique_ptr<lxb_selectors_t,SelectorDeleter>& selectors;

    bool ensureSelectors(){
        if(!selectors){
            selectors.reset(lxb_selectors_create());
            if(selectors&&lxb_selectors_init(selectors.get())!=LXB_STATUS_OK)selectors.reset();
        }
        return bool(selectors);
    }

    void collectGenerated(const lxb_css_selector_list_t* list,const lxb_css_rule_declaration_list_t* declarations){
        for(;list&&budget;list=list->next){
            const auto* tail=list->last;
            if(!tail||tail->type!=LXB_CSS_SELECTOR_TYPE_PSEUDO_ELEMENT)continue;
            GeneratedPart part;
            switch(tail->u.pseudo.type){
            case LXB_CSS_SELECTOR_PSEUDO_ELEMENT_PLACEHOLDER:part=GeneratedPart::Placeholder;break;
            case LXB_CSS_SELECTOR_PSEUDO_ELEMENT_MARKER:part=GeneratedPart::Marker;break;
            case LXB_CSS_SELECTOR_PSEUDO_ELEMENT_BEFORE:part=GeneratedPart::Before;break;
            case LXB_CSS_SELECTOR_PSEUDO_ELEMENT_AFTER:part=GeneratedPart::After;break;
            default:continue;
            }
            if(!ensureSelectors())continue;

            // Match the originating element through Lexbor without mutating its stylesheet.
            auto host=*list;
            host.next=host.prev=nullptr;
            std::vector<lxb_css_selector_t> chain;
            for(auto* node=list->first;node;node=node->next)chain.push_back(*node);
            if(chain.empty())continue;
            chain.back().type=LXB_CSS_SELECTOR_TYPE_ANY;
            for(size_t i=0;i<chain.size();++i){
                chain[i].list=&host;
                chain[i].prev=i?&chain[i-1]:nullptr;
                chain[i].next=i+1<chain.size()?&chain[i+1]:nullptr;
            }
            host.first=&chain.front();
            host.last=&chain.back();
            ConditionalMatch match{writer.generatedRules[static_cast<unsigned>(part)],declarations,budget};
            lxb_selectors_find(selectors.get(),root,&host,collectConditional,&match);
        }
    }

    void scan(lxb_css_rule_list_t* list,bool enabled,bool nested,unsigned depth=0){
        if(!list||depth>48)return;
        for(auto rule=list->first;rule;rule=rule->next){
            if(rule->type==LXB_CSS_RULE_STYLE){
                auto style=lxb_css_rule_style(rule);
                if(auto declarations=style->declarations){
                    auto key=&declarations->rule;
                    writer.order.emplace(key,++order);
                    if(base)writer.urlBases.emplace(key,*base);
                    if(!enabled)writer.blocked.insert(key);
                    else{
                        collectGenerated(style->selector,declarations);
                        if(nested&&budget&&ensureSelectors()){
                            ConditionalMatch match{writer.conditional,declarations,budget};
                            lxb_selectors_find(selectors.get(),root,style->selector,collectConditional,&match);
                        }
                    }
                }
            }else if(rule->type==LXB_CSS_RULE_AT_RULE){
                auto at=lxb_css_rule_at(rule);
                if(at->type==LXB_CSS_AT_RULE_FONT_FACE&&enabled){
                    indexFontFace(writer,source,at->prelude_end,base);
                }else if(at->type==LXB_CSS_AT_RULE_MEDIA&&at->u.media){
                    Name prelude;
                    if(at->prelude_end>at->prelude_begin&&at->prelude_end<=source.size())
                        prelude=source.substr(at->prelude_begin,at->prelude_end-at->prelude_begin);
                    scan(at->u.media->block,enabled&&!prelude.empty()&&matchesMedia(prelude,writer.viewport),true,depth+1);
                }else if(at->type==LXB_CSS_AT_RULE__CUSTOM&&at->u.custom){
                    const auto& name=at->u.custom->name;
                    const auto& prelude=at->u.custom->prelude;
                    auto kind=lower(str(name.data,name.length));
                    if(kind=="font-face"&&enabled)indexFontFace(writer,source,at->prelude_end,base);
                    else if(kind=="supports")
                        scan(at->u.custom->block,enabled&&supportsCondition(str(prelude.data,prelude.length)),true,depth+1);
                    else if(kind=="media")
                        scan(at->u.custom->block,enabled&&matchesMedia(str(prelude.data,prelude.length),writer.viewport),true,depth+1);
                }
            }
        }
    }
};
} // namespace

void Writer::indexSheets(lxb_html_document_t* doc,const SheetInputs& inputs){
    auto sheets=doc->dom_document.css->stylesheets;
    size_t next=0,budget=64000;
    std::unique_ptr<lxb_selectors_t,SelectorDeleter> selectors;
    for(size_t i=0;i<lexbor_array_length(sheets);++i){
        auto sheet=static_cast<lxb_css_stylesheet_t*>(lexbor_array_get(sheets,i));
        if(!sheet||!sheet->root||sheet->root->type!=LXB_CSS_RULE_LIST)continue;
        std::string inlineSource;
        Name source,media;
        bool enabled=true;
        auto input=inputs.find(sheet);
        const std::wstring* base=nullptr;
        if(input!=inputs.end()){
            source=input->second.source;
            enabled=std::all_of(input->second.media.begin(),input->second.media.end(),
                [&](const auto& condition){return matchesMedia(condition,viewport);});
            base=&input->second.url;
        }else if(sheet->element){
            auto element=static_cast<lxb_dom_node_t*>(sheet->element);
            media=attr(lxb_dom_interface_element(element),"media");
            for(auto child=element->first_child;child;child=child->next)if(child->type==LXB_DOM_NODE_TYPE_TEXT){
                const auto& text=lxb_dom_interface_character_data(child)->data;
                inlineSource.append(str(text.data,text.length));
            }
            source=inlineSource;
        }
        const auto list=lxb_css_rule_list(sheet->root);
        SheetIndex index{*this,lxb_dom_interface_node(&doc->dom_document),source,base,next,budget,selectors};
        index.scan(list,enabled&&matchesMedia(media,viewport),false);
    }
}

std::optional<ListStyle> listStyleValue(Name value){
    constexpr std::pair<Name,ListStyle> styles[]={
        {"disc",ListStyle::Disc},{"circle",ListStyle::Circle},{"square",ListStyle::Square},
        {"decimal",ListStyle::Decimal},{"lower-alpha",ListStyle::LowerAlpha},
        {"upper-alpha",ListStyle::UpperAlpha},{"lower-latin",ListStyle::LowerAlpha},
        {"upper-latin",ListStyle::UpperAlpha},{"lower-roman",ListStyle::LowerRoman},
        {"upper-roman",ListStyle::UpperRoman},{"none",ListStyle::None}
    };
    for(const auto& [name,style]:styles)if(name==value)return style;
    return {};
}

std::wstring listMarker(ListStyle kind,long long number,bool suffix){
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
            return suffix?letters+L".":letters;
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
            return suffix?roman+L".":roman;
        }
        break;
    case ListStyle::Decimal:break;
    }
    return std::to_wstring(number)+(suffix?L".":L"");
}
namespace {
std::optional<std::wstring> generatedText(Name raw,Element* element,long long number){
    std::string text;
    auto hex=[](char c)->int{
        if(c>='0'&&c<='9')return c-'0';
        if(c>='A'&&c<='F')return c-'A'+10;
        if(c>='a'&&c<='f')return c-'a'+10;
        return -1;
    };
    constexpr Name whitespace=" \t\r\n\f";
    raw=trim(raw);
    if(raw.empty())return {};
    while(!raw.empty()){
        const char quote=raw.front();
        if(quote!='\''&&quote!='"'){
            const auto open=raw.find('('),close=raw.find(')');
            if(open==Name::npos||close==Name::npos||open>=close)return {};
            const auto function=lower(raw.substr(0,open));
            const auto argument=trim(raw.substr(open+1,close-open-1));
            if(function=="counter"){
                const auto comma=argument.find(',');
                if(lower(trim(argument.substr(0,comma)))!="list-item")return {};
                const auto style=comma==Name::npos?std::optional<ListStyle>{ListStyle::Decimal}:
                    listStyleValue(lower(trim(argument.substr(comma+1))));
                if(!style)return {};
                text+=utf8(listMarker(*style,number,false));
            }else if(function=="attr"){
                if(argument.empty()||argument.find_first_not_of(
                    "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-")!=Name::npos)return {};
                const auto content=attr(element,lower(argument));
                if(content.size()>markerTextLimit*4)return {};
                text+=content;
            }else return {};
            if(text.size()>markerTextLimit*4)return {};
            raw=trim(raw.substr(close+1));
            continue;
        }
        size_t i=1;
        for(;i<raw.size()&&raw[i]!=quote;++i){
            char c=raw[i];
            if(c=='\r'||c=='\n'||c=='\f')return {};
            if(c!='\\'){
                text+=c;
                continue;
            }
            if(++i==raw.size())return {};
            c=raw[i];
            if(c=='\r'||c=='\n'||c=='\f'){
                if(c=='\r'&&i+1<raw.size()&&raw[i+1]=='\n')++i;
                continue;
            }
            if(hex(c)<0){
                text+=c;
                continue;
            }
            unsigned code=0,count=0;
            while(i<raw.size()&&count<6&&hex(raw[i])>=0){
                code=code*16+unsigned(hex(raw[i++]));
                ++count;
            }
            if(i<raw.size()&&whitespace.find(raw[i])!=Name::npos){
                if(raw[i]=='\r'&&i+1<raw.size()&&raw[i+1]=='\n')++i;
                ++i;
            }
            --i;
            if(code==0||code>0x10ffff||(code>=0xd800&&code<=0xdfff))code=0xfffd;
            wchar_t characters[2]{};
            size_t length=1;
            if(code<=0xffff)characters[0]=wchar_t(code);
            else{
                code-=0x10000;
                characters[0]=wchar_t(0xd800+(code>>10));
                characters[1]=wchar_t(0xdc00+(code&0x3ff));
                length=2;
            }
            text+=utf8(std::wstring_view(characters,length));
        }
        if(i==raw.size())return {};
        raw=trim(raw.substr(i+1));
    }
    auto result=wide(text);
    if(result.size()>markerTextLimit)return {};
    return result;
}
}

GeneratedPresentation generatedPresentation(const Writer& writer,Element* element,GeneratedPart part,
                                             const Item& host,long long number){
    const auto& index=writer.generatedRules[static_cast<unsigned>(part)];
    const auto found=index.find(element);
    GeneratedPresentation result{host,{}};
    const unsigned inherited=host.color;
    const bool hint=part==GeneratedPart::Placeholder;
    if(hint)result.style.color=host.placeholderInk;
    if(found==index.end())return result;
    std::vector<Rule> typography,boxRules;
    std::tuple<lxb_css_selector_specificity_t,size_t,size_t> bestColor{},bestContent{};
    for(const auto& entry:found->second){
        auto order=writer.order.find(&entry.declarations->rule);
        for(auto* rule=entry.declarations->first;rule;rule=rule->next){
            if(rule->type!=LXB_CSS_RULE_DECLARATION)continue;
            const auto* declaration=lxb_css_rule_declaration(rule);
            std::string name;
            if(lxb_css_property_serialize_name(declaration->u.user,declaration->type,append,&name))continue;
            // Placeholder text belongs to the field, never to generated content.
            if(hint&&name!="color")continue;
            const bool textStyle=part!=GeneratedPart::Marker&&
                (name=="font-size"||name=="font-weight"||name=="font-style"||name=="letter-spacing");
            const bool boxStyle=part!=GeneratedPart::Marker&&isGeneratedBoxProperty(name);
            if(name!="color"&&name!="content"&&!textStyle&&!boxStyle)continue;
            auto priority=entry.specificity;
            lxb_css_selector_sp_set_i(priority,declaration->important?1:0);
            auto rank=std::tuple{priority,order==writer.order.end()?0:order->second,declaration->offset.name_begin};
            auto& best=name=="color"?bestColor:bestContent;
            if(!textStyle&&!boxStyle&&rank<best)continue;
            std::string raw;
            if(lxb_css_property_serialize(declaration->u.user,declaration->type,append,&raw))continue;
            if(raw.find("var(")!=std::string::npos)raw=variable(writer,element,raw);
            const auto value=lower(trim(raw));
            if(textStyle||boxStyle){
                auto& rules=textStyle?typography:boxRules;
                if(rules.size()<96)
                    rules.push_back({std::move(name),value,priority,&entry.declarations->rule,
                        declaration->offset.name_begin,std::get<1>(rank)});
                continue;
            }
            if(name=="content"){
                if(value=="normal"||value=="inherit"||value=="initial"||value=="unset"||value=="revert")
                    result.content.reset();
                else if(value=="none"){
                    if(part==GeneratedPart::Marker)result.content=std::wstring{};
                    else result.content.reset();
                }
                else if(auto text=generatedText(raw,element,number))result.content=std::move(*text);
                else continue;
                best=rank;
                continue;
            }
            unsigned candidate=color(value,0,inherited);
            if(hint&&value=="revert")candidate=host.placeholderInk;
            else if(value=="inherit"||value=="unset"||value=="revert")candidate=inherited;
            else if(value=="initial")candidate=0xff000000;
            else if(!candidate&&color(value,1,inherited)!=0)continue;
            result.style.color=candidate;
            best=rank;
        }
    }
    if(result.content&&part!=GeneratedPart::Marker){
        result.style.background=0;
        result.style.width=result.style.height={};
        result.style.flags&=~(BorderBox|AutoLeft|AutoRight);
        result.style.border=3;
        result.style.borderColor=result.style.color;
        result.style.borderRadius=0;
        result.style.borderRadiusPercent=false;
        result.style.outline={};
        for(auto& padding:result.style.padding)padding=BoxLength{0};
        for(auto& margin:result.style.margin)margin=BoxLength{0};
        std::stable_sort(typography.begin(),typography.end(),[](const Rule& a,const Rule& b){
            return std::tuple{a.name!="font-size",a.priority,a.order,a.position}<
                   std::tuple{b.name!="font-size",b.priority,b.order,b.position};
        });
        for(const auto& rule:typography)applyTypographyProperty(writer,result.style,host,rule.name,rule.value);
        std::stable_sort(boxRules.begin(),boxRules.end(),[](const Rule& a,const Rule& b){
            return std::tie(a.priority,a.order,a.position)<std::tie(b.priority,b.order,b.position);
        });
        for(const auto& rule:boxRules)applyGeneratedBoxProperty(result,host,rule.name,rule.value);
        if(!result.borderVisible)result.style.border=0;
    }
    return result;
}

std::vector<Rule> orderedDeclarations(const Writer& writer,Element* e){
    // Lexbor supplies matches and specificity, including inline and !important
    // declarations. The style pass resolves inheritance and relative values.
    std::vector<Rule> found,rules;
    MatchContext context{writer,found};
    lxb_dom_element_style_walk(e,matched,&context,true);
    if(auto extra=writer.conditional.find(e);extra!=writer.conditional.end()){
        for(const auto& entry:extra->second){
            for(auto rule=entry.declarations->first;rule;rule=rule->next){
                if(rule->type!=LXB_CSS_RULE_DECLARATION)continue;
                const auto declaration=lxb_css_rule_declaration(rule);
                auto specificity=entry.specificity;
                lxb_css_selector_sp_set_i(specificity,declaration->important?1:0);
                matched(e,declaration,&context,specificity,false);
            }
        }
    }
    for(auto& rule:found){
        if(rule.value.find("var(")!=std::string::npos)rule.value=variable(writer,e,rule.value);
        if(rule.value.empty())continue;
        if(rule.name=="font")expandFont(rule,rules);
        else if(rule.name=="background")expandBackground(rule,rules);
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
