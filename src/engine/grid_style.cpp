#include "css_rules.h"
#include "css_grid.h"
#include <algorithm>

namespace web::markup {
namespace {
using Member=Span GridStyle::*;
constexpr std::pair<Name,Member> fields[]={
    {"grid-template-columns",&GridStyle::columns},{"grid-template-rows",&GridStyle::rows},
    {"grid-auto-columns",&GridStyle::autoColumns},{"grid-auto-rows",&GridStyle::autoRows},
    {"grid-template-areas",&GridStyle::areas},{"grid-column-start",&GridStyle::columnStart},
    {"grid-column-end",&GridStyle::columnEnd},{"grid-row-start",&GridStyle::rowStart},{"grid-row-end",&GridStyle::rowEnd}
};
std::optional<FlexAlign> justify(Name value){
    if(value=="auto")return FlexAlign::Auto;
    if(value=="normal"||value=="stretch")return FlexAlign::Stretch;
    if(value=="start"||value=="self-start"||value=="left")return FlexAlign::Start;
    if(value=="end"||value=="self-end"||value=="right")return FlexAlign::End;
    if(value=="center")return FlexAlign::Center;
    return {};
}
bool flow(Name value,bool& column,bool& dense){
    column=dense=false;
    bool direction=false;
    auto parts=cssComponents(value);
    if(parts.empty()||parts.size()>2)return false;
    for(auto part:parts){
        if(part=="dense"&&!dense)dense=true;
        else if((part=="row"||part=="column")&&!direction){
            direction=true;column=part=="column";
        }else return false;
    }
    return true;
}
struct Template {
    std::string rows,columns,areas,autoRows,autoColumns;
    bool column=false,dense=false;
};
std::optional<Template> gridTemplate(Name key,Name value,int font){
    Template result;
    if(value=="none")return result;
    const auto sides=cssComponents(value,'/');
    if(sides.size()!=2||sides[0].empty()||sides[1].empty())return {};
    if(key=="grid"){
        for(size_t i=0;i<2;++i){
            auto parts=cssComponents(sides[i]);
            auto autoFlow=std::find(parts.begin(),parts.end(),"auto-flow");
            if(autoFlow==parts.end())continue;
            result.column=i==1;
            std::string sizes;
            for(auto part:parts)if(part=="dense")result.dense=true;
            else if(part!="auto-flow"){if(!sizes.empty())sizes+=' ';sizes+=part;}
            if(!parseGridTracks(sizes,font)||!parseGridTracks(sides[1-i],font))return {};
            if(i==0){result.autoRows=sizes;result.columns=sides[1];}
            else {result.autoColumns=sizes;result.rows=sides[0];}
            return result;
        }
    }
    auto rows=cssComponents(sides[0]);
    bool pendingSize=false;
    for(auto token:rows){
        if(token.starts_with('"')||token.starts_with('\'')){
            if(pendingSize)result.rows+=" auto";
            if(!result.areas.empty())result.areas+=' ';
            result.areas+=token;pendingSize=true;
        }else{
            if(!result.rows.empty())result.rows+=' ';
            result.rows+=token;
            if(!token.starts_with('['))pendingSize=false;
        }
    }
    if(pendingSize)result.rows+=" auto";
    result.columns=sides[1];
    if(!parseGridAreas(result.areas)||!parseGridTracks(result.rows,font)||!parseGridTracks(result.columns,font))
        return {};
    return result;
}
}

bool isGridProperty(Name key){
    for(const auto& field:fields)if(field.first==key)return true;
    return key=="grid"||key=="grid-template"||key=="grid-auto-flow"||key=="grid-area"||
        key=="grid-row"||key=="grid-column"||key=="justify-self"||key=="justify-items";
}

bool supportsGridProperty(Name key,Name value){
    if(value=="inherit"||value=="initial"||value=="unset"||value=="revert")return true;
    for(const auto& [property,member]:fields)if(property==key){
        if(member==&GridStyle::areas)return bool(parseGridAreas(value));
        if(property.ends_with("-start")||property.ends_with("-end"))return bool(parseGridLine(value));
        return bool(parseGridTracks(value,16));
    }
    if(key=="justify-items"||key=="justify-self")return bool(justify(value));
    if(key=="grid-auto-flow"){bool column=false,dense=false;return flow(value,column,dense);}
    if(key=="grid"||key=="grid-template")return bool(gridTemplate(key,value,16));
    auto parts=cssComponents(value,'/');
    if(parts.empty()||parts.size()>(key=="grid-area"?4u:2u))return false;
    return std::all_of(parts.begin(),parts.end(),[](Name part){return !part.empty()&&bool(parseGridLine(part));});
}

bool applyGridProperty(Writer& writer,Item& item,const Item& parent,Name key,Name value){
    if(value.size()>1024||!supportsGridProperty(key,value))return false;
    const GridStyle initial;
    const bool inherit=value=="inherit",reset=inherit||value=="initial"||value=="unset"||value=="revert";
    const auto& source=inherit?parent.grid:initial;
    auto& grid=item.grid;
    auto save=[&](Name text){
        if(text.empty()||text=="none")return Span{};
        auto [found,inserted]=writer.gridValues.try_emplace(std::string(text));
        if(inserted)found->second=writer.put(wide(text));
        return found->second;
    };
    for(const auto& [property,member]:fields)if(property==key){
        grid.*member=reset?source.*member:save(value);
        return true;
    }
    if(key=="justify-items"||key=="justify-self"){
        auto member=key=="justify-items"?&GridStyle::justifyItems:&GridStyle::justifySelf;
        grid.*member=reset?source.*member:*justify(value);
        return true;
    }
    if(key=="grid-auto-flow"){
        if(reset){grid.columnFlow=source.columnFlow;grid.dense=source.dense;}
        else flow(value,grid.columnFlow,grid.dense);
        return true;
    }
    if(key=="grid"||key=="grid-template"){
        auto spec=reset?std::optional<Template>(Template{}):gridTemplate(key,value,item.size);
        if(!spec)return false;
        grid.columns=reset?source.columns:save(spec->columns);
        grid.rows=reset?source.rows:save(spec->rows);
        grid.areas=reset?source.areas:save(spec->areas);
        if(key=="grid"){
            grid.autoColumns=reset?source.autoColumns:save(spec->autoColumns);
            grid.autoRows=reset?source.autoRows:save(spec->autoRows);
            grid.columnFlow=reset?source.columnFlow:spec->column;
            grid.dense=reset?source.dense:spec->dense;
        }
        return true;
    }
    if(reset){
        if(key=="grid-area"){grid.area=source.area;grid.columnStart=source.columnStart;grid.columnEnd=source.columnEnd;
            grid.rowStart=source.rowStart;grid.rowEnd=source.rowEnd;}
        else if(key=="grid-row"){grid.rowStart=source.rowStart;grid.rowEnd=source.rowEnd;}
        else {grid.columnStart=source.columnStart;grid.columnEnd=source.columnEnd;}
        return true;
    }
    auto parts=cssComponents(value,'/');
    auto named=[](Name token){
        auto line=parseGridLine(token);
        return line&&!line->name.empty()&&!line->line&&!line->span;
    };
    if(key=="grid-area"){
        const bool areaName=parts.size()==1&&named(parts[0]);
        grid.area=areaName?save(parts[0]):Span{};
        grid.rowStart=areaName?Span{}:save(parts[0]);
        grid.columnStart=parts.size()>1?save(parts[1]):Span{};
        grid.rowEnd=parts.size()>2?save(parts[2]):Span{};
        grid.columnEnd=parts.size()>3?save(parts[3]):Span{};
    }else{
        auto start=key=="grid-row"?&GridStyle::rowStart:&GridStyle::columnStart;
        auto end=key=="grid-row"?&GridStyle::rowEnd:&GridStyle::columnEnd;
        grid.*start=save(parts[0]);
        grid.*end=save(parts.size()>1?parts[1]:named(parts[0])?parts[0]:Name("auto"));
    }
    return true;
}
} // namespace web::markup
