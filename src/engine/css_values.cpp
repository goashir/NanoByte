#include "css_values.h"
#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdlib>
#include <initializer_list>

namespace web::markup {
int length(Name raw,int em,int fallback){
    std::string s(trim(raw));
    char* end=nullptr;
    auto n=std::strtod(s.c_str(),&end);
    if(end==s.c_str()||!std::isfinite(n))return fallback;
    Name unit=trim(end);
    if(unit=="em")n*=em;
    else if(unit=="rem")n*=16;
    else if(unit=="pt")n*=4./3;
    else if(unit=="%")n*=em/100.;
    else if(unit!="px"&&!unit.empty())return fallback;
    return int(std::round(std::clamp(n,0.,8192.)));
}
std::optional<int> fontSizeValue(Name raw,int parent){
    const auto normalized=lower(trim(raw));
    raw=normalized;
    if(raw=="inherit"||raw=="unset")return std::clamp(parent,6,128);
    if(raw=="initial"||raw=="revert")return 16;
    constexpr Name keywords[]={"xx-small","x-small","small","medium","large","x-large","xx-large","xxx-large"};
    constexpr int sizes[]={9,10,13,16,18,24,32,48};
    if(auto found=std::find(std::begin(keywords),std::end(keywords),raw);found!=std::end(keywords))
        return sizes[found-std::begin(keywords)];
    if(raw=="smaller"||raw=="larger"){
        unsigned nearest=0;
        for(unsigned i=1;i<std::size(sizes);++i)
            if(std::abs(sizes[i]-parent)<std::abs(sizes[nearest]-parent))nearest=i;
        if(raw=="smaller")return nearest? sizes[nearest-1]:std::max(6,int(std::round(parent/1.2)));
        return nearest+1<std::size(sizes)?sizes[nearest+1]:std::min(128,int(std::round(parent*1.2)));
    }
    int value=length(raw,parent,-1);
    if(value<0)return {};
    return std::clamp(value,6,128);
}
bool fontSizeKeyword(Name raw){
    const auto normalized=lower(trim(raw));
    raw=normalized;
    return raw=="xx-small"||raw=="x-small"||raw=="small"||raw=="medium"||raw=="large"||
           raw=="x-large"||raw=="xx-large"||raw=="xxx-large"||raw=="smaller"||raw=="larger";
}
std::optional<WhiteSpaceMode> whiteSpaceValue(Name raw){
    const auto normalized=lower(trim(raw));
    raw=normalized;
    if(raw=="normal")return WhiteSpaceMode::Normal;
    if(raw=="nowrap")return WhiteSpaceMode::NoWrap;
    if(raw=="pre")return WhiteSpaceMode::Pre;
    if(raw=="pre-wrap")return WhiteSpaceMode::PreWrap;
    if(raw=="pre-line")return WhiteSpaceMode::PreLine;
    if(raw=="break-spaces")return WhiteSpaceMode::BreakSpaces;
    return {};
}
std::optional<unsigned> fontWeightValue(Name raw){
    raw=trim(raw);
    unsigned weight=0;
    auto [end,error]=std::from_chars(raw.data(),raw.data()+raw.size(),weight);
    if(error!=std::errc{}||end!=raw.data()+raw.size()||weight<1||weight>1000)return {};
    return weight;
}
std::optional<unsigned> fontStretchValue(Name raw){
    const auto normalized=lower(trim(raw));
    raw=normalized;
    constexpr Name keywords[]={"ultra-condensed","extra-condensed","condensed","semi-condensed",
                               "normal","semi-expanded","expanded","extra-expanded","ultra-expanded"};
    if(auto found=std::find(std::begin(keywords),std::end(keywords),raw);found!=std::end(keywords))
        return unsigned(found-std::begin(keywords))+1;
    std::string value(raw);
    char* end=nullptr;
    double percent=std::strtod(value.c_str(),&end);
    if(end==value.c_str()||!std::isfinite(percent)||trim(end)!="%")return {};
    if(percent<50.||percent>200.)return {};
    constexpr double widths[]={50.,62.5,75.,87.5,100.,112.5,125.,150.,200.};
    unsigned nearest=0;
    for(unsigned i=1;i<std::size(widths);++i)
        if(std::abs(widths[i]-percent)<std::abs(widths[nearest]-percent))nearest=i;
    return nearest+1;
}
std::optional<FontVariantCaps> fontVariantCapsValue(Name raw){
    const auto normalized=lower(trim(raw));
    raw=normalized;
    if(raw=="normal")return FontVariantCaps::Normal;
    if(raw=="small-caps")return FontVariantCaps::SmallCaps;
    if(raw=="all-small-caps")return FontVariantCaps::AllSmallCaps;
    if(raw=="petite-caps")return FontVariantCaps::PetiteCaps;
    if(raw=="all-petite-caps")return FontVariantCaps::AllPetiteCaps;
    if(raw=="unicase")return FontVariantCaps::Unicase;
    if(raw=="titling-caps")return FontVariantCaps::TitlingCaps;
    return {};
}

std::optional<FontVariantState> parseFontVariant(Name raw,unsigned allowed){
    const auto normalized=lower(trim(raw));
    raw=normalized;
    FontVariantState result;
    if(raw=="normal")return result;
    auto set=[&](unsigned group,bool enabled,std::initializer_list<FontVariantFeature> features){
        if(!(allowed&group)||(result.seen&group))return false;
        result.seen|=group;
        for(auto feature:features){
            const auto bit=fontVariantFeatureBit(feature);
            if(enabled){result.on|=bit;result.off&=~bit;}
            else{result.off|=bit;result.on&=~bit;}
        }
        return true;
    };
    while(!raw.empty()){
        auto split=raw.find_first_of(" \t\r\n\f");
        auto word=raw.substr(0,split);
        if(auto caps=fontVariantCapsValue(word);caps&&*caps!=FontVariantCaps::Normal){
            if(!(allowed&variantCapsGroup)||(result.seen&variantCapsGroup))return {};
            result.seen|=variantCapsGroup;
            result.caps=*caps;
        }else if(word=="none"){
            if(!(allowed&variantLigaturesGroups)||(result.seen&variantLigaturesGroups))return {};
            result.seen|=variantLigaturesGroups;
            for(unsigned i=0;i<5;++i)result.off|=std::uint64_t(1)<<i;
        }else if(word=="common-ligatures"){
            if(!set(variantCommonLigaturesGroup,true,{FontVariantFeature::StandardLigatures,FontVariantFeature::ContextualLigatures}))return {};
        }else if(word=="no-common-ligatures"){
            if(!set(variantCommonLigaturesGroup,false,{FontVariantFeature::StandardLigatures,FontVariantFeature::ContextualLigatures}))return {};
        }else if(word=="discretionary-ligatures"){
            if(!set(variantDiscretionaryLigaturesGroup,true,{FontVariantFeature::DiscretionaryLigatures}))return {};
        }else if(word=="no-discretionary-ligatures"){
            if(!set(variantDiscretionaryLigaturesGroup,false,{FontVariantFeature::DiscretionaryLigatures}))return {};
        }else if(word=="historical-ligatures"){
            if(!set(variantHistoricalLigaturesGroup,true,{FontVariantFeature::HistoricalLigatures}))return {};
        }else if(word=="no-historical-ligatures"){
            if(!set(variantHistoricalLigaturesGroup,false,{FontVariantFeature::HistoricalLigatures}))return {};
        }else if(word=="contextual"){
            if(!set(variantContextualGroup,true,{FontVariantFeature::ContextualAlternates}))return {};
        }else if(word=="no-contextual"){
            if(!set(variantContextualGroup,false,{FontVariantFeature::ContextualAlternates}))return {};
        }else if(word=="lining-nums"){
            if(!set(variantFigureGroup,true,{FontVariantFeature::LiningNumbers}))return {};
        }else if(word=="oldstyle-nums"){
            if(!set(variantFigureGroup,true,{FontVariantFeature::OldstyleNumbers}))return {};
        }else if(word=="proportional-nums"){
            if(!set(variantNumberSpacingGroup,true,{FontVariantFeature::ProportionalNumbers}))return {};
        }else if(word=="tabular-nums"){
            if(!set(variantNumberSpacingGroup,true,{FontVariantFeature::TabularNumbers}))return {};
        }else if(word=="diagonal-fractions"){
            if(!set(variantFractionGroup,true,{FontVariantFeature::DiagonalFractions}))return {};
        }else if(word=="stacked-fractions"){
            if(!set(variantFractionGroup,true,{FontVariantFeature::StackedFractions}))return {};
        }else if(word=="ordinal"){
            if(!set(variantOrdinalGroup,true,{FontVariantFeature::Ordinal}))return {};
        }else if(word=="slashed-zero"){
            if(!set(variantSlashedZeroGroup,true,{FontVariantFeature::SlashedZero}))return {};
        }else if(word=="jis78"){
            if(!set(variantEastAsianGroup,true,{FontVariantFeature::Jis78}))return {};
        }else if(word=="jis83"){
            if(!set(variantEastAsianGroup,true,{FontVariantFeature::Jis83}))return {};
        }else if(word=="jis90"){
            if(!set(variantEastAsianGroup,true,{FontVariantFeature::Jis90}))return {};
        }else if(word=="jis04"){
            if(!set(variantEastAsianGroup,true,{FontVariantFeature::Jis04}))return {};
        }else if(word=="simplified"){
            if(!set(variantEastAsianGroup,true,{FontVariantFeature::Simplified}))return {};
        }else if(word=="traditional"){
            if(!set(variantEastAsianGroup,true,{FontVariantFeature::Traditional}))return {};
        }else if(word=="full-width"){
            if(!set(variantEastAsianWidthGroup,true,{FontVariantFeature::FullWidth}))return {};
        }else if(word=="proportional-width"){
            if(!set(variantEastAsianWidthGroup,true,{FontVariantFeature::ProportionalWidth}))return {};
        }else if(word=="ruby"){
            if(!set(variantRubyGroup,true,{FontVariantFeature::Ruby}))return {};
        }else if(word=="sub"){
            if(!set(variantPositionGroup,true,{FontVariantFeature::Subscript}))return {};
        }else if(word=="super"){
            if(!set(variantPositionGroup,true,{FontVariantFeature::Superscript}))return {};
        }else if(word=="historical-forms"){
            if(!set(variantAlternatesGroup,true,{FontVariantFeature::HistoricalForms}))return {};
        }else return {};
        if(split==raw.npos)break;
        raw=trim(raw.substr(split));
    }
    return result;
}

std::optional<BoxLength> boxLength(Name raw,int em,bool negative){
    raw=trim(raw);
    if(raw.starts_with("calc("))return calculatedLength(raw,em);
    if(raw.empty())return {};
    if(raw.front()=='+'){
        raw.remove_prefix(1);
        if(raw.empty()||raw.front()=='-')return {};
    }
    if(raw=="auto"||raw=="none"||raw=="initial"||raw=="unset"||raw=="revert")return BoxLength{};
    double value=0;
    auto [end,error]=std::from_chars(raw.data(),raw.data()+raw.size(),value);
    if(error!=std::errc{}||!std::isfinite(value)||(!negative&&value<0))return {};
    Name unit(end,raw.data()+raw.size()-end);
    auto type=SizeUnit::Pixels;
    if(unit=="%")type=SizeUnit::Percent;
    else if(unit=="vw")type=SizeUnit::ViewWidth;
    else if(unit=="vh")type=SizeUnit::ViewHeight;
    else if(unit=="em")value*=em;
    else if(unit=="rem")value*=16;
    else if(unit=="pt")value*=4./3;
    else if(unit!="px"&&(!unit.empty()||value!=0))return {};
    return BoxLength{float(std::clamp(value,-8192.,8192.)),type};
}
std::optional<std::pair<BoxLength,BoxLength>> borderSpacingValue(Name raw,int em){
    raw=trim(raw);
    size_t split=0;
    int depth=0;
    for(;split<raw.size();++split){
        const char c=raw[split];
        if(c=='(')++depth;
        else if(c==')')--depth;
        else if(!depth&&Name(" \t\r\n\f").find(c)!=Name::npos)break;
    }
    if(depth!=0)return {};
    const auto first=boxLength(raw.substr(0,split),em);
    const auto remaining=trim(raw.substr(split));
    const auto second=remaining.empty()?first:boxLength(remaining,em);
    const auto length=[](const std::optional<BoxLength>& value){
        return value&&value->unit!=SizeUnit::Auto&&value->unit!=SizeUnit::Percent&&value->percent==0;
    };
    if(!length(first)||!length(second))return {};
    return std::pair{*first,*second};
}

std::optional<BoxLength> boxSizingLength(Name raw,int em){
    if(raw=="min-content"||raw=="max-content"||raw=="fit-content"){
        BoxLength value;
        value.intrinsic=raw=="min-content"?IntrinsicSize::Minimum:
            raw=="max-content"?IntrinsicSize::Maximum:IntrinsicSize::Fit;
        return value;
    }
    if(raw.starts_with("fit-content(")&&raw.ends_with(')')){
        auto value=boxLength(raw.substr(12,raw.size()-13),em);
        if(!value||value->unit==SizeUnit::Auto)return {};
        value->intrinsic=IntrinsicSize::Fit;
        return value;
    }
    return boxLength(raw,em);
}
std::optional<float> spacingLength(Name raw,int em){
    raw=trim(raw);
    std::string value(raw);
    char* end=nullptr;
    double amount=std::strtod(value.c_str(),&end);
    if(end==value.c_str()||!std::isfinite(amount))return {};
    Name unit=trim(end);
    if(unit=="em")amount*=em;
    else if(unit=="rem")amount*=16;
    else if(unit=="pt")amount*=4./3;
    else if(unit!="px"&&!(unit.empty()&&amount==0))return {};
    return float(std::clamp(amount,-256.,256.));
}
std::optional<std::pair<LineHeightKind,float>> lineHeightValue(Name raw,int em){
    raw=trim(raw);
    std::string value(raw);
    char* end=nullptr;
    double amount=std::strtod(value.c_str(),&end);
    if(end==value.c_str()||!std::isfinite(amount)||amount<=0)return {};
    Name unit=trim(end);
    if(unit.empty())return std::pair{LineHeightKind::Number,float(std::min(amount,512.))};
    if(unit=="em")amount*=em;
    else if(unit=="rem")amount*=16;
    else if(unit=="pt")amount*=4./3;
    else if(unit=="%")amount*=em/100.;
    else if(unit!="px")return {};
    return std::pair{LineHeightKind::Length,float(std::min(amount,8192.))};
}
} // namespace web::markup
