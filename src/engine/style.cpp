#include "markup.h"
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <tuple>
#include <optional>

namespace web::markup {
namespace {
Name trim(Name s){
    auto first=s.find_first_not_of(" \t\r\n\f");
    if(first==s.npos)return {};
    return s.substr(first,s.find_last_not_of(" \t\r\n\f")-first+1);
}
int length(Name raw,int em,int fallback=0){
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
constexpr unsigned variantCapsGroup=1u<<0,variantCommonLigaturesGroup=1u<<1,
    variantDiscretionaryLigaturesGroup=1u<<2,variantHistoricalLigaturesGroup=1u<<3,
    variantContextualGroup=1u<<4,variantFigureGroup=1u<<5,variantNumberSpacingGroup=1u<<6,
    variantFractionGroup=1u<<7,variantOrdinalGroup=1u<<8,variantSlashedZeroGroup=1u<<9,
    variantEastAsianGroup=1u<<10,variantEastAsianWidthGroup=1u<<11,variantRubyGroup=1u<<12,
    variantPositionGroup=1u<<13,variantAlternatesGroup=1u<<14;
constexpr unsigned variantLigaturesGroups=variantCommonLigaturesGroup|variantDiscretionaryLigaturesGroup|
    variantHistoricalLigaturesGroup|variantContextualGroup;
constexpr unsigned variantNumericGroups=variantFigureGroup|variantNumberSpacingGroup|variantFractionGroup|
    variantOrdinalGroup|variantSlashedZeroGroup;
constexpr unsigned variantEastAsianGroups=variantEastAsianGroup|variantEastAsianWidthGroup|variantRubyGroup;
constexpr unsigned variantAllGroups=variantCapsGroup|variantLigaturesGroups|variantNumericGroups|
    variantEastAsianGroups|variantPositionGroup|variantAlternatesGroup;
constexpr std::uint64_t variantLigatureFeatures=(std::uint64_t(1)<<5)-1;
constexpr std::uint64_t variantNumericFeatures=((std::uint64_t(1)<<13)-1)^((std::uint64_t(1)<<5)-1);
constexpr std::uint64_t variantEastAsianFeatures=((std::uint64_t(1)<<22)-1)^((std::uint64_t(1)<<13)-1);
constexpr std::uint64_t variantPositionFeatures=((std::uint64_t(1)<<24)-1)^((std::uint64_t(1)<<22)-1);
constexpr std::uint64_t variantAlternatesFeatures=std::uint64_t(1)<<unsigned(FontVariantFeature::HistoricalForms);
struct FontVariantState {
    FontVariantCaps caps=FontVariantCaps::Normal;
    std::uint64_t on=0,off=0;
    unsigned seen=0;
};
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
std::optional<BoxLength> boxLength(Name raw,int em){
    if(raw=="auto"||raw=="none"||raw=="initial"||raw=="unset"||raw=="revert")return BoxLength{};
    double value=0;
    auto [end,error]=std::from_chars(raw.data(),raw.data()+raw.size(),value);
    if(error!=std::errc{}||!std::isfinite(value)||value<0)return {};
    Name unit(end,raw.data()+raw.size()-end);
    auto type=SizeUnit::Pixels;
    if(unit=="%")type=SizeUnit::Percent;
    else if(unit=="vw")type=SizeUnit::ViewWidth;
    else if(unit=="vh")type=SizeUnit::ViewHeight;
    else if(unit=="em")value*=em;
    else if(unit=="rem")value*=16;
    else if(unit=="pt")value*=4./3;
    else if(unit!="px"&&(!unit.empty()||value!=0))return {};
    return BoxLength{float(std::min(value,8192.)),type};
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
using LinearSrgb=std::array<double,3>;
struct UnmappedColor{LinearSrgb linearSrgb{};double alpha=1.;bool valid=false;};
double srgbToLinear(double value){
    const double magnitude=std::abs(value);
    return magnitude<=.04045?value/12.92:
        std::copysign(std::pow((magnitude+.055)/1.055,2.4),value);
}
double linearToSrgb(double value){
    const double magnitude=std::abs(value);
    return magnitude>.0031308?
        std::copysign(1.055*std::pow(magnitude,1./2.4)-.055,value):12.92*value;
}
LinearSrgb linearSrgbToXyzD65(const LinearSrgb& rgb){
    return {506752./1228815.*rgb[0]+87881./245763.*rgb[1]+12673./70218.*rgb[2],
            87098./409605.*rgb[0]+175762./245763.*rgb[1]+12673./175545.*rgb[2],
            7918./409605.*rgb[0]+87881./737289.*rgb[1]+1001167./1053270.*rgb[2]};
}
LinearSrgb xyzD65ToLinearSrgb(const LinearSrgb& xyz){
    return {(12831./3959.)*xyz[0]-(329./214.)*xyz[1]-(1974./3959.)*xyz[2],
            (-851781./878810.)*xyz[0]+(1648619./878810.)*xyz[1]+(36519./878810.)*xyz[2],
            (705./12673.)*xyz[0]-(2585./12673.)*xyz[1]+(705./667.)*xyz[2]};
}
LinearSrgb xyzD65ToD50(const LinearSrgb& xyz){
    return {1.0479297925449969*xyz[0]+.022946870601609652*xyz[1]-.05019226628920524*xyz[2],
            .02962780877005599*xyz[0]+.9904344267538799*xyz[1]-.017073799063418826*xyz[2],
            -.009243040646204504*xyz[0]+.015055191490298152*xyz[1]+.7518742814281371*xyz[2]};
}
LinearSrgb xyzD50ToD65(const LinearSrgb& xyz){
    return {.955473421488075*xyz[0]-.02309845494876471*xyz[1]+.06325924320057072*xyz[2],
            -.0283697093338637*xyz[0]+1.0099953980813041*xyz[1]+.021041441191917323*xyz[2],
            .012314014864481998*xyz[0]-.020507649298898964*xyz[1]+1.330365926242124*xyz[2]};
}
LinearSrgb linearP3ToXyzD65(const LinearSrgb& rgb){
    return {608311./1250200.*rgb[0]+189793./714400.*rgb[1]+198249./1000160.*rgb[2],
            35783./156275.*rgb[0]+247089./357200.*rgb[1]+198249./2500400.*rgb[2],
            32229./714400.*rgb[1]+5220557./5000800.*rgb[2]};
}
LinearSrgb xyzD65ToLinearP3(const LinearSrgb& xyz){
    return {446124./178915.*xyz[0]-333277./357830.*xyz[1]-72051./178915.*xyz[2],
            -14852./17905.*xyz[0]+63121./35810.*xyz[1]+423./17905.*xyz[2],
            11844./330415.*xyz[0]-50337./660830.*xyz[1]+316169./330415.*xyz[2]};
}
LinearSrgb linearA98ToXyzD65(const LinearSrgb& rgb){
    return {573536./994567.*rgb[0]+263643./1420810.*rgb[1]+187206./994567.*rgb[2],
            591459./1989134.*rgb[0]+6239551./9945670.*rgb[1]+374412./4972835.*rgb[2],
            53769./1989134.*rgb[0]+351524./4972835.*rgb[1]+4929758./4972835.*rgb[2]};
}
LinearSrgb xyzD65ToLinearA98(const LinearSrgb& xyz){
    return {1829569./896150.*xyz[0]-506331./896150.*xyz[1]-308931./896150.*xyz[2],
            -851781./878810.*xyz[0]+1648619./878810.*xyz[1]+36519./878810.*xyz[2],
            16779./1248040.*xyz[0]-147721./1248040.*xyz[1]+1266979./1248040.*xyz[2]};
}
LinearSrgb linearProPhotoToXyzD50(const LinearSrgb& rgb){
    return {.79776664490064230*rgb[0]+.13518129740053308*rgb[1]+.03134773412839220*rgb[2],
            .28807482881940130*rgb[0]+.71183523424187300*rgb[1]+.00008993693872564*rgb[2],
            .82510460251046020*rgb[2]};
}
LinearSrgb xyzD50ToLinearProPhoto(const LinearSrgb& xyz){
    return {1.34578688164715830*xyz[0]-.25557208737979464*xyz[1]-.05110186497554526*xyz[2],
            -.54463070512490190*xyz[0]+1.50824774284514680*xyz[1]+.02052744743642139*xyz[2],
            1.21196754563894520*xyz[2]};
}
LinearSrgb linearRec2020ToXyzD65(const LinearSrgb& rgb){
    return {63426534./99577255.*rgb[0]+20160776./139408157.*rgb[1]+47086771./278816314.*rgb[2],
            26158966./99577255.*rgb[0]+472592308./697040785.*rgb[1]+8267143./139408157.*rgb[2],
            19567812./697040785.*rgb[1]+295819943./278816314.*rgb[2]};
}
LinearSrgb xyzD65ToLinearRec2020(const LinearSrgb& xyz){
    return {30757411./17917100.*xyz[0]-6372589./17917100.*xyz[1]-4539589./17917100.*xyz[2],
            -19765991./29648200.*xyz[0]+47925759./29648200.*xyz[1]+467509./29648200.*xyz[2],
            792561./44930125.*xyz[0]-1921689./44930125.*xyz[1]+42328811./44930125.*xyz[2]};
}
LinearSrgb linearSrgbToOklab(const LinearSrgb& rgb){
    const double l=std::cbrt(.4122214708*rgb[0]+.5363325363*rgb[1]+.0514459929*rgb[2]);
    const double m=std::cbrt(.2119034982*rgb[0]+.6806995451*rgb[1]+.1073969566*rgb[2]);
    const double s=std::cbrt(.0883024619*rgb[0]+.2817188376*rgb[1]+.6299787005*rgb[2]);
    return {.2104542553*l+.7936177850*m-.0040720468*s,
            1.9779984951*l-2.4285922050*m+.4505937099*s,
            .0259040371*l+.7827717662*m-.8086757660*s};
}
LinearSrgb oklabToLinearSrgb(double lightness,double a,double b){
    const double l=lightness+.3963377774*a+.2158037573*b;
    const double m=lightness-.1055613458*a-.0638541728*b;
    const double s=lightness-.0894841775*a-1.2914855480*b;
    const double l3=l*l*l,m3=m*m*m,s3=s*s*s;
    return {4.0767416621*l3-3.3077115913*m3+.2309699292*s3,
            -1.2684380046*l3+2.6097574011*m3-.3413193965*s3,
            -.0041960863*l3-.7034186147*m3+1.7076147010*s3};
}
struct PolarSrgb{double hue=0.,first=0.,second=0.;bool hueMissing=false;};
LinearSrgb linearSrgbToLab(const LinearSrgb& rgb){
    const LinearSrgb xyzD50=xyzD65ToD50(linearSrgbToXyzD65(rgb));
    constexpr double epsilon=216./24389.,kappa=24389./27.;
    constexpr double whiteX=.3457/.3585,whiteZ=(1.-.3457-.3585)/.3585;
    const double fxValue=xyzD50[0]/whiteX,fyValue=xyzD50[1],fzValue=xyzD50[2]/whiteZ;
    const double fx=fxValue>epsilon?std::cbrt(fxValue):(kappa*fxValue+16.)/116.;
    const double fy=fyValue>epsilon?std::cbrt(fyValue):(kappa*fyValue+16.)/116.;
    const double fz=fzValue>epsilon?std::cbrt(fzValue):(kappa*fzValue+16.)/116.;
    return {116.*fy-16.,500.*(fx-fy),200.*(fy-fz)};
}
LinearSrgb labToLinearSrgb(double lightness,double a,double b){
    constexpr double epsilon=216./24389.,kappa=24389./27.;
    const double fy=(lightness+16.)/116.,fx=fy+a/500.,fz=fy-b/200.;
    const double fx3=fx*fx*fx,fy3=fy*fy*fy,fz3=fz*fz*fz;
    const double x=fx3>epsilon?fx3:(116.*fx-16.)/kappa;
    const double y=lightness>kappa*epsilon?fy3:lightness/kappa;
    const double z=fz3>epsilon?fz3:(116.*fz-16.)/kappa;
    constexpr double d50x=.3457/.3585,d50z=(1.-.3457-.3585)/.3585;
    return xyzD65ToLinearSrgb(xyzD50ToD65({x*d50x,y,z*d50z}));
}
PolarSrgb linearSrgbToLch(const LinearSrgb& rgb){
    const auto lab=linearSrgbToLab(rgb);
    const double chroma=std::hypot(lab[1],lab[2]);
    double hue=std::atan2(lab[2],lab[1])*180./3.14159265358979323846;
    if(hue<0.)hue+=360.;
    return {hue,lab[0],chroma,chroma<=.0015};
}
LinearSrgb lchToLinearSrgb(double hue,double lightness,double chroma){
    const double radians=hue*3.14159265358979323846/180.;
    return labToLinearSrgb(lightness,chroma*std::cos(radians),chroma*std::sin(radians));
}
PolarSrgb linearSrgbToOklch(const LinearSrgb& rgb){
    const auto lab=linearSrgbToOklab(rgb);
    const double chroma=std::hypot(lab[1],lab[2]);
    double hue=std::atan2(lab[2],lab[1])*180./3.14159265358979323846;
    if(hue<0.)hue+=360.;
    return {hue,lab[0],chroma,chroma<=.000004};
}
LinearSrgb oklchToLinearSrgb(double hue,double lightness,double chroma){
    const double radians=hue*3.14159265358979323846/180.;
    return oklabToLinearSrgb(lightness,chroma*std::cos(radians),chroma*std::sin(radians));
}
PolarSrgb srgbToHsl(const LinearSrgb& rgb){
    const double maximum=std::max({rgb[0],rgb[1],rgb[2]});
    const double minimum=std::min({rgb[0],rgb[1],rgb[2]});
    const double delta=maximum-minimum,lightness=(maximum+minimum)*.5;
    PolarSrgb result{};
    result.second=lightness;
    result.hueMissing=delta<=1e-12;
    if(!result.hueMissing){
        if(maximum==rgb[0])result.hue=60.*std::fmod((rgb[1]-rgb[2])/delta,6.);
        else if(maximum==rgb[1])result.hue=60.*((rgb[2]-rgb[0])/delta+2.);
        else result.hue=60.*((rgb[0]-rgb[1])/delta+4.);
        if(result.hue<0.)result.hue+=360.;
        result.first=delta/(1.-std::abs(2.*lightness-1.));
    }
    return result;
}
PolarSrgb srgbToHwb(const LinearSrgb& rgb){
    const double maximum=std::max({rgb[0],rgb[1],rgb[2]});
    const double minimum=std::min({rgb[0],rgb[1],rgb[2]});
    const auto hsl=srgbToHsl(rgb);
    return {hsl.hue,minimum,1.-maximum,hsl.hueMissing};
}
LinearSrgb hslToSrgb(double hue,double saturation,double lightness){
    hue=std::fmod(hue,360.);
    if(hue<0.)hue+=360.;
    saturation=std::clamp(saturation,0.,1.);
    lightness=std::clamp(lightness,0.,1.);
    const double chroma=(1.-std::abs(2.*lightness-1.))*saturation;
    const double x=chroma*(1.-std::abs(std::fmod(hue/60.,2.)-1.));
    const double match=lightness-chroma*.5;
    LinearSrgb rgb{};
    if(hue<60.)rgb={chroma,x,0.};
    else if(hue<120.)rgb={x,chroma,0.};
    else if(hue<180.)rgb={0.,chroma,x};
    else if(hue<240.)rgb={0.,x,chroma};
    else if(hue<300.)rgb={x,0.,chroma};
    else rgb={chroma,0.,x};
    for(auto& channel:rgb)channel+=match;
    return rgb;
}
LinearSrgb hwbToSrgb(double hue,double whiteness,double blackness){
    whiteness=std::clamp(whiteness,0.,1.);
    blackness=std::clamp(blackness,0.,1.);
    if(whiteness+blackness>=1.){
        const double gray=whiteness/(whiteness+blackness);
        return {gray,gray,gray};
    }
    auto rgb=hslToSrgb(hue,1.,.5);
    for(auto& channel:rgb)channel=channel*(1.-whiteness-blackness)+whiteness;
    return rgb;
}
bool inSrgbGamut(const LinearSrgb& rgb){
    return std::all_of(rgb.begin(),rgb.end(),[](double value){
        return std::isfinite(value)&&value>=0.&&value<=1.;
    });
}
LinearSrgb clipToSrgbGamut(const LinearSrgb& rgb){
    LinearSrgb clipped=rgb;
    for(auto& channel:clipped)channel=std::clamp(channel,0.,1.);
    return clipped;
}
double deltaEOK(const LinearSrgb& first,const LinearSrgb& second){
    const auto a=linearSrgbToOklab(first),b=linearSrgbToOklab(second);
    return std::hypot(std::hypot(a[0]-b[0],a[1]-b[1]),a[2]-b[2]);
}
// Keep in-gamut colors intact; reduce chroma along constant OKLCH hue/lightness otherwise.
LinearSrgb mapToSrgbGamut(const LinearSrgb& rgb){
    if(inSrgbGamut(rgb))return rgb;
    const auto lab=linearSrgbToOklab(rgb);
    if(lab[0]>=1.)return {1.,1.,1.};
    if(lab[0]<=0.)return {0.,0.,0.};
    const double chroma=std::hypot(lab[1],lab[2]);
    if(!std::isfinite(chroma)||chroma<1e-12)return clipToSrgbGamut(rgb);
    const double hueA=lab[1]/chroma,hueB=lab[2]/chroma;
    constexpr double jnd=.02,epsilon=.0001;
    auto clipped=clipToSrgbGamut(rgb);
    if(deltaEOK(rgb,clipped)<jnd)return clipped;
    double low=0.,high=chroma;
    bool lowIsInGamut=true;
    while(high-low>epsilon){
        const double candidate=(low+high)*.5;
        const auto current=oklabToLinearSrgb(lab[0],candidate*hueA,candidate*hueB);
        if(lowIsInGamut&&inSrgbGamut(current)){
            low=candidate;
            continue;
        }
        clipped=clipToSrgbGamut(current);
        const double difference=deltaEOK(current,clipped);
        if(difference<jnd){
            if(jnd-difference<epsilon)return clipped;
            lowIsInGamut=false;
            low=candidate;
        }else high=candidate;
    }
    return clipped;
}
unsigned color(Name raw,unsigned fallback,unsigned currentColor=0xff000000,unsigned depth=0,
               UnmappedColor* unmapped=nullptr){
    const auto normalized=lower(trim(raw));
    Name s=normalized;
    if(depth>16)return fallback;
    if(s=="currentcolor"){
        if(unmapped){
            unmapped->linearSrgb={srgbToLinear(double((currentColor>>16)&255u)/255.),
                                  srgbToLinear(double((currentColor>>8)&255u)/255.),
                                  srgbToLinear(double(currentColor&255u)/255.)};
            unmapped->alpha=double((currentColor>>24)&255u)/255.;
            unmapped->valid=true;
        }
        return currentColor;
    }
    if(s.starts_with("color-mix(")){
        const auto open=s.find('(');
        if(open==s.npos||s.back()!=')')return fallback;
        unsigned nesting=0;
        for(size_t i=open;i<s.size();++i){
            if(s[i]=='(')++nesting;
            else if(s[i]==')'){
                if(!nesting)return fallback;
                if(--nesting==0&&i+1!=s.size())return fallback;
            }
        }
        if(nesting)return fallback;
        const auto splitTopLevel=[](Name input,std::vector<Name>& parts){
            size_t start=0;
            unsigned nesting=0;
            for(size_t i=0;i<input.size();++i){
                if(input[i]=='(')++nesting;
                else if(input[i]==')'){
                    if(!nesting)return false;
                    --nesting;
                }else if(input[i]==','&&!nesting){
                    parts.push_back(trim(input.substr(start,i-start)));
                    start=i+1;
                }
            }
            if(nesting)return false;
            parts.push_back(trim(input.substr(start)));
            return std::all_of(parts.begin(),parts.end(),[](Name part){return !part.empty();});
        };
        std::vector<Name> parts;
        if(!splitTopLevel(s.substr(open+1,s.size()-open-2),parts)||parts.empty())return fallback;
        Name space="oklab";
        Name hueMethod="shorter";
        const Name method=parts.front();
        if(method.size()>2&&method.substr(0,2)=="in"&&
           (method[2]==' '||method[2]=='\t'||method[2]=='\r'||method[2]=='\n'||method[2]=='\f')){
            const Name methodValue=trim(method.substr(2));
            const auto separator=methodValue.find_first_of(" \t\r\n\f");
            space=separator==Name::npos?methodValue:methodValue.substr(0,separator);
            if(space!="srgb"&&space!="srgb-linear"&&space!="oklab"&&space!="lab"&&
               space!="hsl"&&space!="hwb"&&space!="lch"&&space!="oklch"&&
               space!="display-p3"&&space!="display-p3-linear"&&space!="a98-rgb"&&
               space!="prophoto-rgb"&&space!="rec2020"&&space!="xyz"&&
               space!="xyz-d50"&&space!="xyz-d65")
                return fallback;
            if(separator!=Name::npos){
                const Name interpolation=trim(methodValue.substr(separator));
                const auto hueSeparator=interpolation.find_first_of(" \t\r\n\f");
                if(hueSeparator==Name::npos||trim(interpolation.substr(hueSeparator))!="hue")return fallback;
                const Name direction=interpolation.substr(0,hueSeparator);
                if(direction!="shorter"&&direction!="longer"&&direction!="increasing"&&direction!="decreasing")
                    return fallback;
                if(space!="hsl"&&space!="hwb"&&space!="lch"&&space!="oklch")return fallback;
                hueMethod=direction;
            }
            parts.erase(parts.begin());
        }
        if(parts.empty()||parts.size()>64)return fallback;
        struct MixColor{LinearSrgb components{};double alpha=1.,weight=0.;bool hasWeight=false,hueMissing=false;};
        std::vector<MixColor> colors;
        colors.reserve(parts.size());
        double specifiedTotal=0.;
        size_t missingWeights=0;
        constexpr unsigned invalid=0x01020304u;
        const auto parseWeight=[](Name token)->std::optional<double>{
            if(!token.ends_with('%'))return {};
            token.remove_suffix(1);
            if(token.empty())return {};
            std::string input(token);
            char* end=nullptr;
            const double value=std::strtod(input.c_str(),&end);
            if(end!=input.c_str()+input.size()||!std::isfinite(value)||value<0.||value>100.)return {};
            return value;
        };
        for(Name part:parts){
            size_t firstSpace=Name::npos,lastSpace=Name::npos;
            unsigned parentheses=0;
            for(size_t i=0;i<part.size();++i){
                if(part[i]=='(')++parentheses;
                else if(part[i]==')'){
                    if(!parentheses)return fallback;
                    --parentheses;
                }else if(!parentheses&&(part[i]==' '||part[i]=='\t'||part[i]=='\r'||part[i]=='\n'||part[i]=='\f')){
                    if(firstSpace==Name::npos)firstSpace=i;
                    lastSpace=i;
                }
            }
            if(parentheses)return fallback;
            Name colorText=part;
            double weight=0.;
            bool hasWeight=false;
            if(firstSpace!=Name::npos){
                if(auto parsed=parseWeight(trim(part.substr(0,firstSpace)))){
                    weight=*parsed;
                    hasWeight=true;
                    colorText=trim(part.substr(firstSpace+1));
                }
            }
            if(!hasWeight&&lastSpace!=Name::npos){
                const Name possible=trim(part.substr(lastSpace+1));
                if(auto parsed=parseWeight(possible)){
                    weight=*parsed;
                    hasWeight=true;
                    colorText=trim(part.substr(0,lastSpace));
                }
            }
            UnmappedColor source{};
            const unsigned packed=color(colorText,invalid,currentColor,depth+1,&source);
            if(packed==invalid)return fallback;
            const double alpha=source.valid?source.alpha:double((packed>>24)&255u)/255.;
            LinearSrgb encoded={double((packed>>16)&255u)/255.,double((packed>>8)&255u)/255.,double(packed&255u)/255.};
            LinearSrgb linear=source.valid?source.linearSrgb:
                LinearSrgb{srgbToLinear(encoded[0]),srgbToLinear(encoded[1]),srgbToLinear(encoded[2])};
            LinearSrgb components{};
            bool hueMissing=false;
            if(space=="srgb")components=encoded;
            else if(space=="srgb-linear")components=linear;
            else if(space=="oklab")components=linearSrgbToOklab(linear);
            else if(space=="hsl"){
                const auto polar=srgbToHsl(encoded);
                components={polar.hue,polar.first,polar.second};
                hueMissing=polar.hueMissing;
            }else if(space=="hwb"){
                const auto polar=srgbToHwb(encoded);
                components={polar.hue,polar.first,polar.second};
                hueMissing=polar.hueMissing;
            }else if(space=="lab")components=linearSrgbToLab(linear);
            else if(space=="lch"){
                const auto polar=linearSrgbToLch(linear);
                components={polar.hue,polar.first,polar.second};
                hueMissing=polar.hueMissing;
            }else if(space=="display-p3"||space=="display-p3-linear"){
                components=xyzD65ToLinearP3(linearSrgbToXyzD65(linear));
                if(space=="display-p3")
                    for(auto& value:components)value=linearToSrgb(value);
            }else if(space=="a98-rgb"){
                components=xyzD65ToLinearA98(linearSrgbToXyzD65(linear));
                for(auto& value:components)value=std::copysign(std::pow(std::abs(value),256./563.),value);
            }else if(space=="prophoto-rgb"){
                components=xyzD50ToLinearProPhoto(xyzD65ToD50(linearSrgbToXyzD65(linear)));
                for(auto& value:components){
                    const double magnitude=std::abs(value);
                    value=magnitude>=1./512.?std::copysign(std::pow(magnitude,1./1.8),value):16.*value;
                }
            }else if(space=="rec2020"){
                components=xyzD65ToLinearRec2020(linearSrgbToXyzD65(linear));
                for(auto& value:components)value=std::copysign(std::pow(std::abs(value),1./2.4),value);
            }else if(space=="xyz-d50")components=xyzD65ToD50(linearSrgbToXyzD65(linear));
            else if(space=="xyz"||space=="xyz-d65")components=linearSrgbToXyzD65(linear);
            else{
                const auto polar=linearSrgbToOklch(linear);
                components={polar.hue,polar.first,polar.second};
                hueMissing=polar.hueMissing;
            }
            colors.push_back({components,alpha,weight,hasWeight,hueMissing});
            if(hasWeight)specifiedTotal+=weight;
            else ++missingWeights;
        }
        if(missingWeights==colors.size()){
            for(auto& entry:colors)entry.weight=100./double(colors.size());
        }else if(missingWeights){
            const double fill=std::max(0.,100.-specifiedTotal)/double(missingWeights);
            for(auto& entry:colors)if(!entry.hasWeight)entry.weight=fill;
        }
        double total=0.;
        for(const auto& entry:colors)total+=entry.weight;
        const double alphaMultiplier=std::min(total/100.,1.);
        if(total>100.){
            for(auto& entry:colors)entry.weight*=100./total;
        }
        if(total<=0.){
            for(auto& entry:colors)entry.weight=1.;
        }
        const bool polar=space=="hsl"||space=="hwb"||space=="lch"||space=="oklch";
        const auto mixPair=[&](const MixColor& first,const MixColor& second,double progress){
            MixColor mixed{};
            mixed.weight=first.weight+second.weight;
            mixed.alpha=first.alpha*(1.-progress)+second.alpha*progress;
            mixed.hueMissing=first.hueMissing&&second.hueMissing;
            size_t firstInterpolated=0;
            if(polar){
                double h1=first.components[0],h2=second.components[0];
                if(first.hueMissing&&!second.hueMissing)h1=h2;
                else if(!first.hueMissing&&second.hueMissing)h2=h1;
                else if(first.hueMissing&&second.hueMissing)h1=h2=0.;
                const double delta=h2-h1;
                if(hueMethod=="shorter"){
                    if(delta>180.)h1+=360.;
                    else if(delta< -180.)h2+=360.;
                }else if(hueMethod=="longer"){
                    if(delta>0.&&delta<180.)h1+=360.;
                    else if(delta> -180.&&delta<=0.)h2+=360.;
                }else if(hueMethod=="increasing"){
                    if(h2<h1)h2+=360.;
                }else if(hueMethod=="decreasing"){
                    if(h1<h2)h1+=360.;
                }
                mixed.components[0]=std::fmod(h1+(h2-h1)*progress,360.);
                if(mixed.components[0]<0.)mixed.components[0]+=360.;
                firstInterpolated=1;
            }
            // Hue stays angular; the remaining components use premultiplied alpha.
            for(size_t channel=firstInterpolated;channel<3;++channel){
                const double premultiplied=first.components[channel]*first.alpha*(1.-progress)+
                                           second.components[channel]*second.alpha*progress;
                mixed.components[channel]=mixed.alpha>0.?premultiplied/mixed.alpha:premultiplied;
            }
            if(polar){
                if(space=="hsl")mixed.hueMissing=mixed.hueMissing||mixed.components[1]<=1e-12||
                    mixed.components[2]<=0.||mixed.components[2]>=1.;
                else if(space=="hwb")mixed.hueMissing=mixed.hueMissing||mixed.components[1]+mixed.components[2]>=1.-1e-12;
                else if(space=="lch")mixed.hueMissing=mixed.hueMissing||mixed.components[2]<=.0015;
                else mixed.hueMissing=mixed.hueMissing||mixed.components[2]<=.000004;
            }
            return mixed;
        };
        MixColor mixed=colors.front();
        for(size_t i=1;i<colors.size();++i){
            const double combined=mixed.weight+colors[i].weight;
            mixed=mixPair(mixed,colors[i],combined>0.?colors[i].weight/combined:.5);
        }
        const double alpha=std::clamp(mixed.alpha*alphaMultiplier,0.,1.);
        LinearSrgb encoded{};
        LinearSrgb linear{};
        if(space=="srgb"){
            encoded=mixed.components;
            linear={srgbToLinear(encoded[0]),srgbToLinear(encoded[1]),srgbToLinear(encoded[2])};
        }else if(space=="hsl"){
            encoded=hslToSrgb(mixed.components[0],mixed.components[1],mixed.components[2]);
            linear={srgbToLinear(encoded[0]),srgbToLinear(encoded[1]),srgbToLinear(encoded[2])};
        }else if(space=="hwb"){
            encoded=hwbToSrgb(mixed.components[0],mixed.components[1],mixed.components[2]);
            linear={srgbToLinear(encoded[0]),srgbToLinear(encoded[1]),srgbToLinear(encoded[2])};
        }else if(space=="lch"){
            linear=lchToLinearSrgb(mixed.components[0],mixed.components[1],mixed.components[2]);
        }else if(space=="oklch"){
            linear=oklchToLinearSrgb(mixed.components[0],mixed.components[1],mixed.components[2]);
        }else if(space=="display-p3"||space=="display-p3-linear"){
            LinearSrgb p3=mixed.components;
            if(space=="display-p3")
                for(auto& value:p3)value=srgbToLinear(value);
            linear=xyzD65ToLinearSrgb(linearP3ToXyzD65(p3));
        }else if(space=="a98-rgb"){
            LinearSrgb a98=mixed.components;
            for(auto& value:a98)value=std::copysign(std::pow(std::abs(value),563./256.),value);
            linear=xyzD65ToLinearSrgb(linearA98ToXyzD65(a98));
        }else if(space=="prophoto-rgb"){
            LinearSrgb prophoto=mixed.components;
            for(auto& value:prophoto){
                const double magnitude=std::abs(value);
                value=magnitude<=16./512.?value/16.:std::copysign(std::pow(magnitude,1.8),value);
            }
            const auto xyzD65=xyzD50ToD65(linearProPhotoToXyzD50(prophoto));
            linear=xyzD65ToLinearSrgb(xyzD65);
        }else if(space=="rec2020"){
            LinearSrgb rec2020=mixed.components;
            for(auto& value:rec2020)value=std::copysign(std::pow(std::abs(value),2.4),value);
            linear=xyzD65ToLinearSrgb(linearRec2020ToXyzD65(rec2020));
        }else if(space=="xyz"||space=="xyz-d65"||space=="xyz-d50"){
            const auto xyz=space=="xyz-d50"?xyzD50ToD65(mixed.components):mixed.components;
            linear=xyzD65ToLinearSrgb(xyz);
        }else{
            linear=space=="srgb-linear"?mixed.components:
                space=="lab"?labToLinearSrgb(mixed.components[0],mixed.components[1],mixed.components[2]):
                oklabToLinearSrgb(mixed.components[0],mixed.components[1],mixed.components[2]);
        }
        const auto resolvedLinear=linear;
        linear=mapToSrgbGamut(linear);
        for(size_t channel=0;channel<3;++channel)encoded[channel]=linearToSrgb(linear[channel]);
        auto byte=[](double value){return unsigned(std::round(std::clamp(value,0.,1.)*255.));};
        if(unmapped){
            unmapped->linearSrgb=resolvedLinear;
            unmapped->alpha=alpha;
            unmapped->valid=true;
        }
        return (unsigned(std::round(alpha*255.))<<24)|(byte(encoded[0])<<16)|
               (byte(encoded[1])<<8)|byte(encoded[2]);
    }
    if(s.starts_with('#')){
        s.remove_prefix(1);
        unsigned value=0;
        auto [end,error]=std::from_chars(s.data(),s.data()+s.size(),value,16);
        if(error!=std::errc{}||end!=s.data()+s.size())return fallback;
        if(s.size()==3||s.size()==4){
            unsigned expand=0;
            for(size_t i=0;i<s.size();i++)expand=expand*256+17*((value>>((s.size()-1-i)*4))&15);
            value=expand;
        }
        if(s.size()==3||s.size()==6)return 0xff000000|value;
        if(s.size()==4||s.size()==8)return (value>>8)|(value<<24);
    }
    if(s.starts_with("hsl(")||s.starts_with("hsla(")){
        auto open=s.find('('),close=s.find(')',open+1);
        if(close==s.npos||!trim(s.substr(close+1)).empty())return fallback;
        auto body=s.substr(open+1,close-open-1);
        std::vector<Name> parts;
        unsigned commas=0,slashes=0;
        for(size_t at=0;at<body.size();){
            if(body[at]==' '||body[at]=='\t'||body[at]=='\r'||body[at]=='\n'||body[at]=='\f'){++at;continue;}
            if(body[at]==','){++commas;++at;continue;}
            if(body[at]=='/'){++slashes;++at;continue;}
            auto start=at;
            while(at<body.size()&&body[at]!=' '&&body[at]!='\t'&&body[at]!='\r'&&body[at]!='\n'&&
                  body[at]!='\f'&&body[at]!=','&&body[at]!='/')++at;
            parts.push_back(body.substr(start,at-start));
        }
        if(parts.size()<3||parts.size()>4||slashes>1||(commas&&slashes)||
           (commas&&commas!=parts.size()-1)||(parts.size()==4&&!commas&&!slashes))return fallback;
        double hue=0,saturation=0,lightness=0,alpha=1;
        if(parts[0]!="none"){
            std::string input(parts[0]);
            char* end=nullptr;
            hue=std::strtod(input.c_str(),&end);
            if(end==input.c_str()||!std::isfinite(hue))return fallback;
            Name unit=trim(end);
            if(unit=="rad")hue*=180./3.14159265358979323846;
            else if(unit=="grad")hue*=.9;
            else if(unit=="turn")hue*=360.;
            else if(unit!="deg"&&!unit.empty())return fallback;
        }
        auto percentOrNumber=[](Name raw,double& result){
            if(raw=="none"){result=0;return true;}
            std::string input(raw);
            char* end=nullptr;
            double value=std::strtod(input.c_str(),&end);
            if(end==input.c_str()||!std::isfinite(value))return false;
            Name unit=trim(end);
            if(unit!="%"&&!unit.empty())return false;
            result=std::clamp(value,0.,100.);
            return true;
        };
        if(!percentOrNumber(parts[1],saturation)||!percentOrNumber(parts[2],lightness))return fallback;
        if(parts.size()==4&&parts[3]!="none"){
            std::string input(parts[3]);
            char* end=nullptr;
            double value=std::strtod(input.c_str(),&end);
            if(end==input.c_str()||!std::isfinite(value))return fallback;
            Name unit=trim(end);
            if(unit=="%")value/=100.;
            else if(!unit.empty())return fallback;
            alpha=std::clamp(value,0.,1.);
        }else if(parts.size()==4)alpha=0;
        hue=std::fmod(hue,360.);
        if(hue<0)hue+=360.;
        const double h=hue/60.,saturationUnit=saturation/100.,lightnessUnit=lightness/100.;
        const double chroma=(1.-std::abs(2.*lightnessUnit-1.))*saturationUnit;
        const double x=chroma*(1.-std::abs(std::fmod(h,2.)-1.));
        double red=0,green=0,blue=0;
        if(h<1.){red=chroma;green=x;}
        else if(h<2.){red=x;green=chroma;}
        else if(h<3.){green=chroma;blue=x;}
        else if(h<4.){green=x;blue=chroma;}
        else if(h<5.){red=x;blue=chroma;}
        else{red=chroma;blue=x;}
        const double match=lightnessUnit-chroma/2.;
        auto channel=[&](double value){return unsigned(std::round(std::clamp(value+match,0.,1.)*255.));};
        return (unsigned(std::round(alpha*255.))<<24)|(channel(red)<<16)|(channel(green)<<8)|channel(blue);
    }
    if(s.starts_with("hwb(")){
        const auto open=s.find('('),close=s.find(')',open+1);
        if(close==s.npos||!trim(s.substr(close+1)).empty())return fallback;
        const auto body=s.substr(open+1,close-open-1);
        std::vector<Name> parts;
        bool slash=false;
        for(size_t at=0;at<body.size();){
            if(body[at]==' '||body[at]=='\t'||body[at]=='\r'||body[at]=='\n'||body[at]=='\f'){
                ++at;
                continue;
            }
            if(body[at]==',')return fallback;
            if(body[at]=='/'){
                if(slash||parts.size()!=3)return fallback;
                slash=true;
                ++at;
                continue;
            }
            const auto start=at;
            while(at<body.size()&&body[at]!=' '&&body[at]!='\t'&&body[at]!='\r'&&
                  body[at]!='\n'&&body[at]!='\f'&&body[at]!='/'&&body[at]!=',')++at;
            if(start==at)return fallback;
            parts.push_back(body.substr(start,at-start));
            if(parts.size()>(slash?4u:3u))return fallback;
        }
        if(parts.size()!=3+(slash?1u:0u))return fallback;
        struct Component{double value=0;bool percent=false,missing=false;};
        auto number=[](Name token,bool allowPercent,bool allowNone)->std::optional<Component>{
            if(token=="none"){
                if(!allowNone)return {};
                return Component{0.,false,true};
            }
            const bool percent=token.ends_with('%');
            if(percent){
                if(!allowPercent)return {};
                token.remove_suffix(1);
            }
            if(token.empty())return {};
            for(char c:token)if(!((c>='0'&&c<='9')||c=='+'||c=='-'||c=='.'||c=='e'||c=='E'))return {};
            std::string input(token);
            char* end=nullptr;
            const double value=std::strtod(input.c_str(),&end);
            if(end==input.c_str()||end!=input.c_str()+input.size()||!std::isfinite(value))return {};
            return Component{value,percent,false};
        };
        Name hueToken=parts[0];
        double hue=0,unitScale=1.;
        if(hueToken!="none"){
            if(hueToken.ends_with("grad")){hueToken.remove_suffix(4);unitScale=.9;}
            else if(hueToken.ends_with("turn")){hueToken.remove_suffix(4);unitScale=360.;}
            else if(hueToken.ends_with("deg"))hueToken.remove_suffix(3);
            else if(hueToken.ends_with("rad")){hueToken.remove_suffix(3);unitScale=180./3.14159265358979323846;}
            auto parsed=number(hueToken,false,false);
            if(!parsed)return fallback;
            hue=parsed->value*unitScale;
        }
        if(!std::isfinite(hue))return fallback;
        hue=std::fmod(hue,360.);
        if(hue<0)hue+=360.;
        auto white=number(parts[1],true,true),black=number(parts[2],true,true);
        if(!white||!black)return fallback;
        double alpha=1.;
        if(slash){
            auto parsed=number(parts[3],true,true);
            if(!parsed)return fallback;
            alpha=std::clamp(parsed->missing?0.:parsed->percent?parsed->value/100.:parsed->value,0.,1.);
        }
        const double w=white->value/100.,b=black->value/100.,sum=w+b;
        std::array<double,3> rgb{};
        if(sum>=1.){
            const double scale=std::max(std::abs(w),std::abs(b));
            const double gray=scale? (w/scale)/(w/scale+b/scale):0.;
            rgb={gray,gray,gray};
        }else{
            const double h=hue/60.,x=1.-std::abs(std::fmod(h,2.)-1.);
            std::array<double,3> pure{};
            if(h<1.)pure={1.,x,0.};
            else if(h<2.)pure={x,1.,0.};
            else if(h<3.)pure={0.,1.,x};
            else if(h<4.)pure={0.,x,1.};
            else if(h<5.)pure={x,0.,1.};
            else pure={1.,0.,x};
            for(size_t i=0;i<rgb.size();++i)rgb[i]=pure[i]*(1.-w-b)+w;
        }
        auto channel=[](double value){return unsigned(std::round(std::clamp(value,0.,1.)*255.));};
        return (unsigned(std::round(alpha*255.))<<24)|(channel(rgb[0])<<16)|
               (channel(rgb[1])<<8)|channel(rgb[2]);
    }
    if(s.starts_with("color(")){
        const auto open=s.find('('),close=s.find(')',open+1);
        if(close==s.npos||!trim(s.substr(close+1)).empty())return fallback;
        const auto body=s.substr(open+1,close-open-1);
        std::vector<Name> parts;
        bool slash=false;
        for(size_t at=0;at<body.size();){
            if(body[at]==' '||body[at]=='\t'||body[at]=='\r'||body[at]=='\n'||body[at]=='\f'){
                ++at;
                continue;
            }
            if(body[at]==',')return fallback;
            if(body[at]=='/'){
                if(slash||parts.size()!=4)return fallback;
                slash=true;
                ++at;
                continue;
            }
            const auto start=at;
            while(at<body.size()&&body[at]!=' '&&body[at]!='\t'&&body[at]!='\r'&&
                  body[at]!='\n'&&body[at]!='\f'&&body[at]!='/'&&body[at]!=',')++at;
            if(start==at)return fallback;
            parts.push_back(body.substr(start,at-start));
            if(parts.size()>(slash?5u:4u))return fallback;
        }
        if(parts.size()!=4+(slash?1u:0u))return fallback;
        const Name space=parts[0];
        const bool isSrgb=space=="srgb",isSrgbLinear=space=="srgb-linear";
        const bool isP3=space=="display-p3",isP3Linear=space=="display-p3-linear";
        const bool isA98=space=="a98-rgb",isProPhoto=space=="prophoto-rgb";
        const bool isRec2020=space=="rec2020";
        const bool isXyzD50=space=="xyz-d50",isXyz=space=="xyz"||space=="xyz-d65";
        if(!(isSrgb||isSrgbLinear||isP3||isP3Linear||isA98||isProPhoto||isRec2020||isXyzD50||isXyz))
            return fallback;
        struct Component{double value=0;bool percent=false,missing=false;};
        auto number=[](Name token)->std::optional<Component>{
            if(token=="none")return Component{0.,false,true};
            const bool percent=token.ends_with('%');
            if(percent)token.remove_suffix(1);
            if(token.empty())return {};
            for(char c:token)if(!((c>='0'&&c<='9')||c=='+'||c=='-'||c=='.'||c=='e'||c=='E'))return {};
            std::string input(token);
            char* end=nullptr;
            const double value=std::strtod(input.c_str(),&end);
            if(end==input.c_str()||end!=input.c_str()+input.size()||!std::isfinite(value))return {};
            return Component{value,percent,false};
        };
        std::array<double,3> channels{};
        for(size_t i=0;i<channels.size();++i){
            auto component=number(parts[i+1]);
            if(!component)return fallback;
            channels[i]=component->missing?0.:component->percent?component->value/100.:component->value;
            channels[i]=std::clamp(channels[i],-1e6,1e6);
        }
        double alpha=1.;
        if(slash){
            auto component=number(parts[4]);
            if(!component)return fallback;
            alpha=std::clamp(component->missing?0.:component->percent?component->value/100.:component->value,0.,1.);
        }
        auto byte=[](double value){return unsigned(std::round(std::clamp(value,0.,1.)*255.));};
        std::array<double,3> encoded{};
        if(isSrgb)encoded=channels;
        else if(isSrgbLinear||isP3||isP3Linear||isA98||isProPhoto||isRec2020||isXyzD50||isXyz){
            std::array<double,3> linear=channels;
            if(isSrgbLinear){
                encoded={linearToSrgb(linear[0]),linearToSrgb(linear[1]),linearToSrgb(linear[2])};
            }else if(isXyzD50||isXyz){
                linear=xyzD65ToLinearSrgb(isXyzD50?xyzD50ToD65(channels):channels);
                encoded={linearToSrgb(linear[0]),linearToSrgb(linear[1]),linearToSrgb(linear[2])};
            }else{
                if(isP3){
                    for(auto& value:linear)value=srgbToLinear(value);
                }else if(isA98){
                    for(auto& value:linear)value=std::copysign(std::pow(std::abs(value),563./256.),value);
                }else if(isProPhoto){
                    for(auto& value:linear){
                        const double magnitude=std::abs(value);
                        value=magnitude<=16./512.?value/16.:std::copysign(std::pow(magnitude,1.8),value);
                    }
                }else if(isRec2020){
                    for(auto& value:linear)value=std::copysign(std::pow(std::abs(value),2.4),value);
                }
                LinearSrgb xyz{};
                if(isP3||isP3Linear)xyz=linearP3ToXyzD65(linear);
                else if(isA98)xyz=linearA98ToXyzD65(linear);
                else if(isProPhoto)xyz=xyzD50ToD65(linearProPhotoToXyzD50(linear));
                else xyz=linearRec2020ToXyzD65(linear);
                linear=xyzD65ToLinearSrgb(xyz);
                encoded={linearToSrgb(linear[0]),linearToSrgb(linear[1]),linearToSrgb(linear[2])};
            }
        }
        LinearSrgb linear={srgbToLinear(encoded[0]),srgbToLinear(encoded[1]),srgbToLinear(encoded[2])};
        if(unmapped){
            unmapped->linearSrgb=linear;
            unmapped->alpha=alpha;
            unmapped->valid=true;
        }
        linear=mapToSrgbGamut(linear);
        encoded={linearToSrgb(linear[0]),linearToSrgb(linear[1]),linearToSrgb(linear[2])};
        return (unsigned(std::round(alpha*255.))<<24)|(byte(encoded[0])<<16)|
               (byte(encoded[1])<<8)|byte(encoded[2]);
    }
    const bool isLab=s.starts_with("lab("),isLch=s.starts_with("lch("),
               isOklab=s.starts_with("oklab("),isOklch=s.starts_with("oklch(");
    if(isLab||isLch||isOklab||isOklch){
        const auto open=s.find('('),close=s.find(')',open+1);
        if(close==s.npos||!trim(s.substr(close+1)).empty())return fallback;
        const auto body=s.substr(open+1,close-open-1);
        std::vector<Name> parts;
        bool slash=false;
        for(size_t at=0;at<body.size();){
            if(body[at]==' '||body[at]=='\t'||body[at]=='\r'||body[at]=='\n'||body[at]=='\f'){
                ++at;
                continue;
            }
            if(body[at]==',')return fallback;
            if(body[at]=='/'){
                if(slash||parts.size()!=3)return fallback;
                slash=true;
                ++at;
                continue;
            }
            const auto start=at;
            while(at<body.size()&&body[at]!=' '&&body[at]!='\t'&&body[at]!='\r'&&
                  body[at]!='\n'&&body[at]!='\f'&&body[at]!='/'&&body[at]!=',')++at;
            if(start==at)return fallback;
            parts.push_back(body.substr(start,at-start));
            if(parts.size()>(slash?4u:3u))return fallback;
        }
        if(parts.size()!=3+(slash?1u:0u))return fallback;
        auto number=[](Name token,double percentScale,bool allowPercent,bool allowNone)->std::optional<double>{
            if(token=="none"){
                if(!allowNone)return {};
                return 0.;
            }
            bool percent=token.ends_with('%');
            if(percent){
                if(!allowPercent)return {};
                token.remove_suffix(1);
            }
            if(token.empty())return {};
            for(char c:token)if(!((c>='0'&&c<='9')||c=='+'||c=='-'||c=='.'||c=='e'||c=='E'))return {};
            std::string input(token);
            char* end=nullptr;
            double value=std::strtod(input.c_str(),&end);
            if(end==input.c_str()||end!=input.c_str()+input.size()||!std::isfinite(value))return {};
            return percent?value*percentScale/100.:value;
        };
        const double lightnessScale=(isOklab||isOklch)?1.:100.;
        auto lightness=number(parts[0],lightnessScale,true,true);
        if(!lightness)return fallback;
        *lightness=std::clamp(*lightness,0.,lightnessScale);
        double a=0,b=0;
        if(isLch||isOklch){
            const double chromaScale=isOklch ? .4 : 150.;
            auto chroma=number(parts[1],chromaScale,true,true);
            if(!chroma)return fallback;
            *chroma=std::clamp(*chroma,0.,1e6);
            Name hueToken=parts[2];
            double hue=0,unitScale=1.;
            if(hueToken!="none"){
                if(hueToken.ends_with("grad")){hueToken.remove_suffix(4);unitScale=.9;}
                else if(hueToken.ends_with("turn")){hueToken.remove_suffix(4);unitScale=360.;}
                else if(hueToken.ends_with("deg"))hueToken.remove_suffix(3);
                else if(hueToken.ends_with("rad")){hueToken.remove_suffix(3);unitScale=180./3.14159265358979323846;}
                auto parsed=number(hueToken,1.,false,false);
                if(!parsed)return fallback;
                hue=*parsed*unitScale;
            }
            if(!std::isfinite(hue))return fallback;
            hue=std::fmod(hue,360.);
            if(hue<0)hue+=360.;
            const auto radians=hue*3.14159265358979323846/180.;
            a=*chroma*std::cos(radians);
            b=*chroma*std::sin(radians);
        }else{
            const double axisScale=isOklab ? .4 : 125.;
            auto first=number(parts[1],axisScale,true,true);
            auto second=number(parts[2],axisScale,true,true);
            if(!first||!second)return fallback;
            a=std::clamp(*first,-1e6,1e6);
            b=std::clamp(*second,-1e6,1e6);
        }
        double alpha=1.;
        if(slash){
            auto parsed=number(parts[3],1.,true,true);
            if(!parsed)return fallback;
            alpha=std::clamp(*parsed,0.,1.);
        }
        LinearSrgb linear{};
        if(isOklab||isOklch){
            // Oklab is D65-based, so convert its rectangular coordinates directly.
            const double l=*lightness+.3963377773761749*a+.2158037573099136*b;
            const double m=*lightness-.1055613458156586*a-.0638541728258133*b;
            const double sn=*lightness-.0894841775298119*a-1.2914855480194092*b;
            const double l3=l*l*l,m3=m*m*m,s3=sn*sn*sn;
            const LinearSrgb xyz={1.2268798758459243*l3-.5578149944602171*m3+.2813910456659647*s3,
                                  -.0405757452148008*l3+1.1122868032803170*m3-.0717110580655164*s3,
                                  -.0763729366746601*l3-.4214933324022432*m3+1.5869240198367816*s3};
            linear={(12831./3959.)*xyz[0]-(329./214.)*xyz[1]-(1974./3959.)*xyz[2],
                    (-851781./878810.)*xyz[0]+(1648619./878810.)*xyz[1]+(36519./878810.)*xyz[2],
                    (705./12673.)*xyz[0]-(2585./12673.)*xyz[1]+(705./667.)*xyz[2]};
        }else{
            linear=labToLinearSrgb(*lightness,a,b);
        }
        const auto mapped=mapToSrgbGamut(linear);
        auto encode=[](double value){
            return unsigned(std::round(std::clamp(linearToSrgb(value),0.,1.)*255.));
        };
        return (unsigned(std::round(alpha*255.))<<24)|(encode(mapped[0])<<16)|
               (encode(mapped[1])<<8)|encode(mapped[2]);
    }
    if(s.starts_with("rgb(")||s.starts_with("rgba(")){
        const auto open=s.find('('),close=s.find(')',open+1);
        if(close==s.npos||!trim(s.substr(close+1)).empty())return fallback;
        const auto body=s.substr(open+1,close-open-1);
        const bool legacy=body.find(',')!=Name::npos;
        if(legacy&&body.find('/')!=Name::npos)return fallback;
        std::vector<Name> parts;
        bool slash=false;
        if(legacy){
            size_t start=0;
            while(start<=body.size()){
                auto comma=body.find(',',start);
                auto end=comma==Name::npos?body.size():comma;
                auto part=trim(body.substr(start,end-start));
                if(part.empty()||part.find_first_of(" \t\r\n\f")!=Name::npos)return fallback;
                parts.push_back(part);
                if(comma==Name::npos)break;
                start=comma+1;
            }
        }else{
            for(size_t at=0;at<body.size();){
                if(body[at]==' '||body[at]=='\t'||body[at]=='\r'||body[at]=='\n'||body[at]=='\f'){
                    ++at;
                    continue;
                }
                if(body[at]=='/'){
                    if(slash||parts.size()!=3)return fallback;
                    slash=true;
                    ++at;
                    continue;
                }
                const auto start=at;
                while(at<body.size()&&body[at]!=' '&&body[at]!='\t'&&body[at]!='\r'&&
                      body[at]!='\n'&&body[at]!='\f'&&body[at]!='/')++at;
                if(start==at)return fallback;
                parts.push_back(body.substr(start,at-start));
                if(parts.size()>(slash?4u:3u))return fallback;
            }
        }
        if(!legacy&&slash&&parts.size()!=4)return fallback;
        if(parts.size()<3||parts.size()>4)return fallback;
        struct Component{double value=0;bool percent=false,missing=false;};
        auto parse=[](Name token,bool allowNone)->std::optional<Component>{
            if(token=="none"){
                if(!allowNone)return {};
                return Component{0,false,true};
            }
            const bool percent=token.ends_with('%');
            if(percent)token.remove_suffix(1);
            if(token.empty())return {};
            size_t at=0;
            if(token[at]=='+'||token[at]=='-')++at;
            size_t digits=0;
            while(at<token.size()&&token[at]>='0'&&token[at]<='9'){++at;++digits;}
            if(at<token.size()&&token[at]=='.'){
                ++at;
                while(at<token.size()&&token[at]>='0'&&token[at]<='9'){++at;++digits;}
            }
            if(!digits)return {};
            if(at<token.size()&&(token[at]=='e'||token[at]=='E')){
                ++at;
                if(at<token.size()&&(token[at]=='+'||token[at]=='-'))++at;
                const auto exponentStart=at;
                while(at<token.size()&&token[at]>='0'&&token[at]<='9')++at;
                if(at==exponentStart)return {};
            }
            if(at!=token.size())return {};
            std::string input(token);
            char* end=nullptr;
            double value=std::strtod(input.c_str(),&end);
            if(end==input.c_str()||end!=input.c_str()+input.size()||!std::isfinite(value))return {};
            return Component{value,percent,false};
        };
        std::array<Component,3> channels{};
        for(size_t i=0;i<channels.size();++i){
            auto component=parse(parts[i],!legacy);
            if(!component)return fallback;
            channels[i]=*component;
            if(legacy&&i&&channels[i].percent!=channels[0].percent)return fallback;
        }
        auto byte=[](Component component){
            auto value=component.percent?component.value*255./100.:component.value;
            return unsigned(std::round(std::clamp(value,0.,255.)));
        };
        double alpha=1.;
        if(parts.size()==4){
            auto component=parse(parts[3],!legacy);
            if(!component)return fallback;
            alpha=component->missing?0.:component->percent?component->value/100.:component->value;
        }
        return (unsigned(std::round(std::clamp(alpha,0.,1.)*255.))<<24)|
               (byte(channels[0])<<16)|(byte(channels[1])<<8)|byte(channels[2]);
    }
    static constexpr std::pair<Name,int> systemColors[]={
        {"accentcolor",COLOR_HIGHLIGHT},{"accentcolortext",COLOR_HIGHLIGHTTEXT},
        {"activetext",COLOR_HOTLIGHT},{"buttonborder",COLOR_WINDOWTEXT},
        {"buttonface",COLOR_BTNFACE},{"buttontext",COLOR_BTNTEXT},
        {"canvas",COLOR_WINDOW},{"canvastext",COLOR_WINDOWTEXT},
        {"field",COLOR_WINDOW},{"fieldtext",COLOR_WINDOWTEXT},
        {"graytext",COLOR_GRAYTEXT},{"highlight",COLOR_HIGHLIGHT},
        {"highlighttext",COLOR_HIGHLIGHTTEXT},{"linktext",COLOR_HOTLIGHT},
        {"mark",COLOR_HIGHLIGHT},{"marktext",COLOR_HIGHLIGHTTEXT},
        {"selecteditem",COLOR_HIGHLIGHT},{"selecteditemtext",COLOR_HIGHLIGHTTEXT},
        {"visitedtext",COLOR_HOTLIGHT},
        {"activeborder",COLOR_WINDOWTEXT},{"activecaption",COLOR_WINDOW},
        {"appworkspace",COLOR_WINDOW},{"background",COLOR_WINDOW},
        {"buttonhighlight",COLOR_BTNFACE},{"buttonshadow",COLOR_BTNFACE},
        {"captiontext",COLOR_WINDOWTEXT},{"inactiveborder",COLOR_WINDOWTEXT},
        {"inactivecaption",COLOR_WINDOW},{"inactivecaptiontext",COLOR_GRAYTEXT},
        {"infobackground",COLOR_WINDOW},{"infotext",COLOR_WINDOWTEXT},
        {"menu",COLOR_WINDOW},{"menutext",COLOR_WINDOWTEXT},{"scrollbar",COLOR_WINDOW},
        {"threeddarkshadow",COLOR_WINDOWTEXT},{"threedface",COLOR_BTNFACE},
        {"threedhighlight",COLOR_WINDOWTEXT},{"threedlightshadow",COLOR_WINDOWTEXT},
        {"threedshadow",COLOR_WINDOWTEXT},{"window",COLOR_WINDOW},
        {"windowframe",COLOR_WINDOWTEXT},{"windowtext",COLOR_WINDOWTEXT}
    };
    for(auto [name,index]:systemColors)if(s==name){
        const COLORREF value=GetSysColor(index);
        return 0xff000000u|(unsigned(GetRValue(value))<<16)|
               (unsigned(GetGValue(value))<<8)|unsigned(GetBValue(value));
    }
    static constexpr std::pair<Name,unsigned> named[]={
        {"aliceblue",0xf0f8ff},{"antiquewhite",0xfaebd7},{"aqua",0x00ffff},{"aquamarine",0x7fffd4},
        {"azure",0xf0ffff},{"beige",0xf5f5dc},{"bisque",0xffe4c4},{"black",0x000000},
        {"blanchedalmond",0xffebcd},{"blue",0x0000ff},{"blueviolet",0x8a2be2},{"brown",0xa52a2a},
        {"burlywood",0xdeb887},{"cadetblue",0x5f9ea0},{"chartreuse",0x7fff00},{"chocolate",0xd2691e},
        {"coral",0xff7f50},{"cornflowerblue",0x6495ed},{"cornsilk",0xfff8dc},{"crimson",0xdc143c},
        {"cyan",0x00ffff},{"darkblue",0x00008b},{"darkcyan",0x008b8b},{"darkgoldenrod",0xb8860b},
        {"darkgray",0xa9a9a9},{"darkgreen",0x006400},{"darkgrey",0xa9a9a9},{"darkkhaki",0xbdb76b},
        {"darkmagenta",0x8b008b},{"darkolivegreen",0x556b2f},{"darkorange",0xff8c00},{"darkorchid",0x9932cc},
        {"darkred",0x8b0000},{"darksalmon",0xe9967a},{"darkseagreen",0x8fbc8f},{"darkslateblue",0x483d8b},
        {"darkslategray",0x2f4f4f},{"darkslategrey",0x2f4f4f},{"darkturquoise",0x00ced1},{"darkviolet",0x9400d3},
        {"deeppink",0xff1493},{"deepskyblue",0x00bfff},{"dimgray",0x696969},{"dimgrey",0x696969},
        {"dodgerblue",0x1e90ff},{"firebrick",0xb22222},{"floralwhite",0xfffaf0},{"forestgreen",0x228b22},
        {"fuchsia",0xff00ff},{"gainsboro",0xdcdcdc},{"ghostwhite",0xf8f8ff},{"gold",0xffd700},
        {"goldenrod",0xdaa520},{"gray",0x808080},{"green",0x008000},{"greenyellow",0xadff2f},
        {"grey",0x808080},{"honeydew",0xf0fff0},{"hotpink",0xff69b4},{"indianred",0xcd5c5c},
        {"indigo",0x4b0082},{"ivory",0xfffff0},{"khaki",0xf0e68c},{"lavender",0xe6e6fa},
        {"lavenderblush",0xfff0f5},{"lawngreen",0x7cfc00},{"lemonchiffon",0xfffacd},{"lightblue",0xadd8e6},
        {"lightcoral",0xf08080},{"lightcyan",0xe0ffff},{"lightgoldenrodyellow",0xfafad2},{"lightgray",0xd3d3d3},
        {"lightgreen",0x90ee90},{"lightgrey",0xd3d3d3},{"lightpink",0xffb6c1},{"lightsalmon",0xffa07a},
        {"lightseagreen",0x20b2aa},{"lightskyblue",0x87cefa},{"lightslategray",0x778899},{"lightslategrey",0x778899},
        {"lightsteelblue",0xb0c4de},{"lightyellow",0xffffe0},{"lime",0x00ff00},{"limegreen",0x32cd32},
        {"linen",0xfaf0e6},{"magenta",0xff00ff},{"maroon",0x800000},{"mediumaquamarine",0x66cdaa},
        {"mediumblue",0x0000cd},{"mediumorchid",0xba55d3},{"mediumpurple",0x9370db},{"mediumseagreen",0x3cb371},
        {"mediumslateblue",0x7b68ee},{"mediumspringgreen",0x00fa9a},{"mediumturquoise",0x48d1cc},{"mediumvioletred",0xc71585},
        {"midnightblue",0x191970},{"mintcream",0xf5fffa},{"mistyrose",0xffe4e1},{"moccasin",0xffe4b5},
        {"navajowhite",0xffdead},{"navy",0x000080},{"oldlace",0xfdf5e6},{"olive",0x808000},
        {"olivedrab",0x6b8e23},{"orange",0xffa500},{"orangered",0xff4500},{"orchid",0xda70d6},
        {"palegoldenrod",0xeee8aa},{"palegreen",0x98fb98},{"paleturquoise",0xafeeee},{"palevioletred",0xdb7093},
        {"papayawhip",0xffefd5},{"peachpuff",0xffdab9},{"peru",0xcd853f},{"pink",0xffc0cb},
        {"plum",0xdda0dd},{"powderblue",0xb0e0e6},{"purple",0x800080},{"rebeccapurple",0x663399},
        {"red",0xff0000},{"rosybrown",0xbc8f8f},{"royalblue",0x4169e1},{"saddlebrown",0x8b4513},
        {"salmon",0xfa8072},{"sandybrown",0xf4a460},{"seagreen",0x2e8b57},{"seashell",0xfff5ee},
        {"sienna",0xa0522d},{"silver",0xc0c0c0},{"skyblue",0x87ceeb},{"slateblue",0x6a5acd},
        {"slategray",0x708090},{"slategrey",0x708090},{"snow",0xfffafa},{"springgreen",0x00ff7f},
        {"steelblue",0x4682b4},{"tan",0xd2b48c},{"teal",0x008080},{"thistle",0xd8bfd8},
        {"tomato",0xff6347},{"turquoise",0x40e0d0},{"violet",0xee82ee},{"wheat",0xf5deb3},
        {"white",0xffffff},{"whitesmoke",0xf5f5f5},{"yellow",0xffff00},{"yellowgreen",0x9acd32}
    };
    for(auto [name,value]:named)if(s==name)return 0xff000000|value;
    return s=="transparent"?0:fallback;
}
struct GradientStops {
    std::array<unsigned,gradientStopLimit> colors{};
    std::array<float,gradientStopLimit> positions{};
    unsigned count=0;
};
bool parseGradientStops(const std::vector<Name>& parts,size_t first,GradientStops& stops,unsigned currentColor){
    if(parts.size()<first+2||parts.size()>first+gradientStopLimit)return false;
    stops.count=unsigned(parts.size()-first);
    std::array<bool,gradientStopLimit> specified{};
    auto stop=[&](Name part,unsigned& result,float& position,bool& hasPosition){
        Name colorPart=part;
        unsigned depth=0;
        size_t split=Name::npos;
        for(size_t i=0;i<part.size();++i){
            if(part[i]=='(')++depth;
            else if(part[i]==')'&&depth)--depth;
            else if(!depth&&(part[i]==' '||part[i]=='\t'))split=i;
        }
        if(split!=Name::npos){
            auto suffix=trim(part.substr(split));
            if(suffix.ends_with('%')){
                auto number=suffix.substr(0,suffix.size()-1);
                double percent=0;
                auto parsed=std::from_chars(number.data(),number.data()+number.size(),percent);
                if(parsed.ec!=std::errc{}||parsed.ptr!=number.data()+number.size()||
                   !std::isfinite(percent)||percent<0||percent>100)return false;
                position=float(percent/100.);
                hasPosition=true;
                colorPart=trim(part.substr(0,split));
            }
        }
        constexpr unsigned invalid=0x01020304;
        result=color(colorPart,invalid,currentColor);
        return result!=invalid;
    };
    for(size_t i=0;i<stops.count;++i)
        if(!stop(parts[first+i],stops.colors[i],stops.positions[i],specified[i]))return false;
    if(!specified[0]){stops.positions[0]=0.f;specified[0]=true;}
    if(!specified[stops.count-1]){stops.positions[stops.count-1]=1.f;specified[stops.count-1]=true;}
    for(size_t i=1;i<stops.count;){
        if(specified[i]){
            stops.positions[i]=std::max(stops.positions[i],stops.positions[i-1]);
            ++i;
            continue;
        }
        const size_t start=i-1;
        size_t end=i;
        while(end<stops.count&&!specified[end])++end;
        if(end==stops.count)return false;
        stops.positions[end]=std::max(stops.positions[end],stops.positions[start]);
        const float span=stops.positions[end]-stops.positions[start];
        const auto gaps=float(end-start);
        for(size_t j=i;j<end;++j)
            stops.positions[j]=stops.positions[start]+span*float(j-start)/gaps;
        i=end+1;
    }
    return true;
}
bool linearGradient(Name raw,Item& item,bool clearColor,unsigned currentColor){
    auto normalized=lower(trim(raw));
    Name expression=normalized;
    constexpr Name linearPrefix="linear-gradient(",repeatingPrefix="repeating-linear-gradient(";
    bool repeating=expression.starts_with(repeatingPrefix);
    auto prefix=repeating?repeatingPrefix:linearPrefix;
    if(!expression.starts_with(prefix)||!expression.ends_with(')'))return false;
    auto body=expression.substr(prefix.size(),expression.size()-prefix.size()-1);
    std::vector<Name> parts;
    size_t start=0;
    unsigned depth=0;
    for(size_t i=0;i<body.size();++i){
        if(body[i]=='(')++depth;
        else if(body[i]==')'&&depth)--depth;
        else if(body[i]==','&&!depth){parts.push_back(trim(body.substr(start,i-start)));start=i+1;}
    }
    parts.push_back(trim(body.substr(start)));
    size_t first=0;
    float angle=180.f;
    GradientDirection direction=GradientDirection::Angle;
    if(parts.empty())return false;
    if(parts[0].starts_with("to ")){
        if(parts[0]=="to top")angle=0.f;
        else if(parts[0]=="to right")angle=90.f;
        else if(parts[0]=="to bottom")angle=180.f;
        else if(parts[0]=="to left")angle=270.f;
        else if(parts[0]=="to top right"||parts[0]=="to right top")direction=GradientDirection::TopRight;
        else if(parts[0]=="to bottom right"||parts[0]=="to right bottom")direction=GradientDirection::BottomRight;
        else if(parts[0]=="to bottom left"||parts[0]=="to left bottom")direction=GradientDirection::BottomLeft;
        else if(parts[0]=="to top left"||parts[0]=="to left top")direction=GradientDirection::TopLeft;
        else return false;
        first=1;
    }else{
        Name token=parts[0];
        double scale=1.;
        size_t suffix=0;
        if(token.ends_with("deg"))suffix=3;
        else if(token.ends_with("grad")){suffix=4;scale=.9;}
        else if(token.ends_with("rad")){suffix=3;scale=180./3.14159265358979323846;}
        else if(token.ends_with("turn")){suffix=4;scale=360.;}
        if(suffix){
            auto number=token.substr(0,token.size()-suffix);
            double value=0;
            auto parsed=std::from_chars(number.data(),number.data()+number.size(),value);
            if(parsed.ec!=std::errc{}||parsed.ptr!=number.data()+number.size()||!std::isfinite(value))return false;
            angle=float(std::fmod(std::fmod(value*scale,360.)+360.,360.));
            first=1;
        }else{
            double value=0;
            auto parsed=std::from_chars(token.data(),token.data()+token.size(),value);
            if(parsed.ec==std::errc{}&&parsed.ptr==token.data()+token.size()&&value==0.){
                angle=0.f;
                first=1;
            }
        }
    }
    GradientStops stops;
    if(!parseGradientStops(parts,first,stops,currentColor))return false;
    if(repeating&&(stops.positions[0]!=0.f||stops.positions[stops.count-1]!=1.f))return false;
    item.backgroundKind=BackgroundKind::LinearGradient;
    if(clearColor)item.background=0;
    item.gradientColors=stops.colors;
    item.gradientPositions=stops.positions;
    item.gradientStopCount=stops.count;
    item.gradientAngle=angle;
    item.gradientDirection=direction;
    item.gradientRepeating=repeating;
    item.backgroundImage={};
    return true;
}
std::optional<Name> cssUrl(Name raw){
    raw=trim(raw);
    auto normalized=lower(raw);
    if(!normalized.starts_with("url(")||!normalized.ends_with(')'))return {};
    auto reference=trim(raw.substr(4,raw.size()-5));
    if(reference.empty())return {};
    if(reference.front()=='\''||reference.front()=='"'){
        if(reference.size()<2||reference.back()!=reference.front())return {};
        reference=reference.substr(1,reference.size()-2);
        if(reference.empty())return {};
    }else if(reference.find_first_of(" \t\r\n\f\"'()")!=Name::npos)return {};
    return reference;
}
struct BackgroundPosition {float x=.5f,y=.5f,offsetX=0.f,offsetY=0.f;bool fromRight=false,fromBottom=false;};
std::optional<BackgroundPosition> backgroundPosition(Name raw){
    std::array<Name,4> parts{};
    size_t count=0,pos=0;
    while(pos<raw.size()){
        while(pos<raw.size()&&(raw[pos]==' '||raw[pos]=='\t'||raw[pos]=='\r'||raw[pos]=='\n'||raw[pos]=='\f'))++pos;
        if(pos==raw.size())break;
        if(count==parts.size())return {};
        auto start=pos;
        while(pos<raw.size()&&raw[pos]!=' '&&raw[pos]!='\t'&&raw[pos]!='\r'&&raw[pos]!='\n'&&raw[pos]!='\f')++pos;
        parts[count++]=raw.substr(start,pos-start);
    }
    if(!count)return {};
    enum class Axis {Any,Horizontal,Vertical};
    auto offset=[](Name token)->std::optional<float>{
        Name number=token;
        if(token.ends_with("px"))number=token.substr(0,token.size()-2);
        double pixels=0;
        auto parsed=std::from_chars(number.data(),number.data()+number.size(),pixels);
        if(parsed.ec!=std::errc{}||parsed.ptr!=number.data()+number.size()||!std::isfinite(pixels))return {};
        if(!token.ends_with("px")&&pixels!=0.)return {};
        return float(std::clamp(pixels,-8192.,8192.));
    };
    auto value=[&](Name token)->std::optional<std::tuple<float,float,Axis>>{
        if(token=="left"||token=="top")return std::tuple{0.f,0.f,token=="left"?Axis::Horizontal:Axis::Vertical};
        if(token=="right"||token=="bottom")return std::tuple{1.f,0.f,token=="right"?Axis::Horizontal:Axis::Vertical};
        if(token=="center")return std::tuple{.5f,0.f,Axis::Any};
        if(token.ends_with('%')){
            auto number=token.substr(0,token.size()-1);
            double percent=0;
            auto parsed=std::from_chars(number.data(),number.data()+number.size(),percent);
            if(parsed.ec!=std::errc{}||parsed.ptr!=number.data()+number.size()||!std::isfinite(percent))return {};
            return std::tuple{float(std::clamp(percent/100.,-10.,10.)),0.f,Axis::Any};
        }
        if(auto pixels=offset(token))return std::tuple{0.f,*pixels,Axis::Any};
        return {};
    };
    auto edge=[](Name token)->std::optional<std::pair<Axis,bool>>{
        if(token=="left")return std::pair{Axis::Horizontal,false};
        if(token=="right")return std::pair{Axis::Horizontal,true};
        if(token=="top")return std::pair{Axis::Vertical,false};
        if(token=="bottom")return std::pair{Axis::Vertical,true};
        return {};
    };
    if(count>=3){
        BackgroundPosition result;
        bool haveX=false,haveY=false;
        for(size_t i=0;i<count;++i){
            auto side=edge(parts[i]);
            if(!side)return {};
            float pixels=0.f;
            if(i+1<count)if(auto parsed=offset(parts[i+1])){pixels=*parsed;++i;}
            auto [axis,fromEnd]=*side;
            if(axis==Axis::Horizontal){
                if(haveX)return {};
                result.x=fromEnd?1.f:0.f;result.fromRight=fromEnd;result.offsetX=pixels;haveX=true;
            }else{
                if(haveY)return {};
                result.y=fromEnd?1.f:0.f;result.fromBottom=fromEnd;result.offsetY=pixels;haveY=true;
            }
        }
        if(!haveX||!haveY)return {};
        return result;
    }
    auto first=value(parts[0]);
    if(!first)return {};
    auto [firstPosition,firstOffset,firstAxis]=*first;
    auto setX=[](BackgroundPosition& result,float position,float pixels){result.x=position;result.offsetX=pixels;};
    auto setY=[](BackgroundPosition& result,float position,float pixels){result.y=position;result.offsetY=pixels;};
    auto secondValue=[&](BackgroundPosition result,float x,float offsetX,float y,float offsetY){
        setX(result,x,offsetX);setY(result,y,offsetY);return result;
    };
    if(count==1){
        if(firstAxis==Axis::Vertical)return secondValue({},.5f,0.f,firstPosition,firstOffset);
        return secondValue({},firstPosition,firstOffset,.5f,0.f);
    }
    auto second=value(parts[1]);
    if(!second)return {};
    auto [secondPosition,secondOffset,secondAxis]=*second;
    if(firstAxis==Axis::Vertical&&secondAxis!=Axis::Vertical)
        return secondValue({},secondPosition,secondOffset,firstPosition,firstOffset);
    if(firstAxis!=Axis::Vertical&&secondAxis==Axis::Horizontal&&firstAxis==Axis::Any)
        return secondValue({},secondPosition,secondOffset,firstPosition,firstOffset);
    if(firstAxis!=Axis::Vertical&&secondAxis!=Axis::Horizontal)
        return secondValue({},firstPosition,firstOffset,secondPosition,secondOffset);
    return {};
}
bool radialGradient(Name raw,Item& item,bool clearColor,unsigned currentColor){
    auto expression=lower(trim(raw));
    constexpr Name prefix="radial-gradient(";
    if(!expression.starts_with(prefix)||!expression.ends_with(')'))return false;
    auto body=expression.substr(prefix.size(),expression.size()-prefix.size()-1);
    std::vector<Name> parts;
    size_t start=0;
    unsigned depth=0;
    for(size_t i=0;i<body.size();++i){
        if(body[i]=='(')++depth;
        else if(body[i]==')'&&depth)--depth;
        else if(body[i]==','&&!depth){parts.push_back(trim(body.substr(start,i-start)));start=i+1;}
    }
    parts.push_back(trim(body.substr(start)));
    if(parts.size()<3)return false;
    bool ellipse=parts[0].starts_with("ellipse");
    Name shape=ellipse?Name("ellipse"):Name("circle");
    if(!parts[0].starts_with(shape))return false;
    Name options=trim(parts[0].substr(shape.size()));
    float radiusX=0.f,radiusY=0.f;
    bool explicitRadius=false;
    BackgroundPosition center{};
    auto parseRadius=[](Name value)->std::optional<float>{
        if(value.ends_with("px"))value.remove_suffix(2);
        else if(value!="0")return {};
        double pixels=0;
        auto parsed=std::from_chars(value.data(),value.data()+value.size(),pixels);
        if(parsed.ec!=std::errc{}||parsed.ptr!=value.data()+value.size()||!std::isfinite(pixels)||pixels<=0||pixels>8192)return {};
        return float(pixels);
    };
    if(!options.empty()){
        Name radiusToken,positionToken;
        if(options.starts_with("at "))positionToken=trim(options.substr(3));
        else if(auto at=options.find(" at ");at!=Name::npos){
            radiusToken=trim(options.substr(0,at));
            positionToken=trim(options.substr(at+4));
        }else radiusToken=options;
        if(!radiusToken.empty()){
            std::array<Name,2> radii{};
            size_t count=0,pos=0;
            while(pos<radiusToken.size()){
                while(pos<radiusToken.size()&&(radiusToken[pos]==' '||radiusToken[pos]=='\t'))++pos;
                if(pos==radiusToken.size())break;
                if(count==radii.size())return false;
                auto begin=pos;
                while(pos<radiusToken.size()&&radiusToken[pos]!=' '&&radiusToken[pos]!='\t')++pos;
                radii[count++]=radiusToken.substr(begin,pos-begin);
            }
            if((ellipse&&count!=2)||(!ellipse&&count!=1))return false;
            auto first=parseRadius(radii[0]);
            if(!first)return false;
            radiusX=*first;
            if(ellipse){
                auto second=parseRadius(radii[1]);
                if(!second)return false;
                radiusY=*second;
            }else radiusY=radiusX;
            explicitRadius=true;
        }
        if(!positionToken.empty()){
            auto parsed=backgroundPosition(positionToken);
            if(!parsed)return false;
            center=*parsed;
        }
    }
    GradientStops stops;
    if(!parseGradientStops(parts,1,stops,currentColor))return false;
    item.backgroundKind=BackgroundKind::RadialGradient;
    if(clearColor)item.background=0;
    item.gradientColors=stops.colors;
    item.gradientPositions=stops.positions;
    item.gradientStopCount=stops.count;
    item.gradientRepeating=false;
    item.radialCenterX=center.x;
    item.radialCenterY=center.y;
    item.radialOffsetX=center.offsetX;
    item.radialOffsetY=center.offsetY;
    item.radialFromRight=center.fromRight;
    item.radialFromBottom=center.fromBottom;
    item.radialRadiusX=radiusX;
    item.radialRadiusY=radiusY;
    item.radialExplicitRadius=explicitRadius;
    item.radialEllipse=ellipse;
    item.backgroundImage={};
    return true;
}
bool gradient(Name raw,Item& item,bool clearColor,unsigned currentColor){
    auto expression=lower(trim(raw));
    if(expression.starts_with("radial-gradient("))return radialGradient(raw,item,clearColor,currentColor);
    return linearGradient(raw,item,clearColor,currentColor);
}
std::optional<std::pair<BoxLength,BoxLength>> backgroundSize(Name raw){
    std::array<Name,2> parts{};
    size_t count=0,pos=0;
    while(pos<raw.size()){
        while(pos<raw.size()&&(raw[pos]==' '||raw[pos]=='\t'||raw[pos]=='\r'||raw[pos]=='\n'||raw[pos]=='\f'))++pos;
        if(pos==raw.size())break;
        if(count==parts.size())return {};
        auto start=pos;
        while(pos<raw.size()&&raw[pos]!=' '&&raw[pos]!='\t'&&raw[pos]!='\r'&&raw[pos]!='\n'&&raw[pos]!='\f')++pos;
        parts[count++]=raw.substr(start,pos-start);
    }
    if(!count)return {};
    auto length=[](Name value)->std::optional<BoxLength>{
        if(value=="auto")return BoxLength{};
        double number=0;
        auto parsed=std::from_chars(value.data(),value.data()+value.size(),number);
        if(parsed.ec!=std::errc{}||parsed.ptr==value.data()||!std::isfinite(number)||number<0)return {};
        auto unit=Name(parsed.ptr,value.data()+value.size()-parsed.ptr);
        SizeUnit kind=SizeUnit::Pixels;
        if(unit=="%")kind=SizeUnit::Percent;
        else if(unit!="px"&&!(unit.empty()&&number==0))return {};
        if(kind==SizeUnit::Percent)number=std::min(number,1000.);
        else number=std::min(number,8192.);
        return BoxLength{float(number),kind};
    };
    auto width=length(parts[0]);
    auto height=count==2?length(parts[1]):std::optional<BoxLength>{BoxLength{}};
    if(!width||!height)return {};
    return std::pair{*width,*height};
}
struct Rule {
    std::string name,value;
    lxb_css_selector_specificity_t priority;
    const lxb_css_rule_t* group;
    size_t position;
    size_t order=0;
};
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
    if(declaration->type==LXB_CSS_PROPERTY__UNDEF&&!trim(rule.value).starts_with("var("))return LXB_STATUS_OK;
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
void flag(Item& item,unsigned bit,bool active){
    if(active)item.flags|=bit;else item.flags&=~bit;
}
void sides(Item& item,const Item& parent,Name property,Name value,bool margin){
    int* result=margin?item.margin:item.padding;
    auto put=[&](int side,Name part){
        const bool inherit=part=="inherit";
        result[side]=inherit?(margin?parent.margin[side]:parent.padding[side]):length(part,item.size);
        if(margin&&(side==1||side==3)){
            const unsigned bit=side==1?AutoRight:AutoLeft;
            flag(item,bit,inherit?bool(parent.flags&bit):part=="auto");
        }
    };
    if(auto p=property.find('-');p!=property.npos){
        const auto axis=property.substr(p+1);
        const int start=item.flags&Rtl?1:3;
        const int end=4-start;
        if(axis=="inline-start")put(start,value);
        else if(axis=="inline-end")put(end,value);
        else if(axis=="block-start")put(0,value);
        else if(axis=="block-end")put(2,value);
        else if(axis=="inline"||axis=="block"){
            auto space=value.find_first_of(" \t");
            auto first=value.substr(0,space);
            auto second=space==value.npos?first:trim(value.substr(space));
            if(second.find_first_of(" \t")!=second.npos)return;
            put(axis=="inline"?start:0,first);
            put(axis=="inline"?end:2,second);
        }else{
            constexpr Name names[]={"top","right","bottom","left"};
            for(int i=0;i<4;++i)if(axis==names[i])put(i,value);
        }
        return;
    }
    Name values[4]{};
    int n=0;
    while(!value.empty()&&n<4){
        auto space=value.find_first_of(" \t");
        values[n++]=value.substr(0,space);
        if(space==value.npos)break;
        value=trim(value.substr(space));
    }
    if(!n)return;
    put(0,values[0]);put(1,values[n>1?1:0]);
    put(2,values[n>2?2:0]);put(3,values[n>3?3:n>1?1:0]);
}
}
namespace {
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
    if(property=="overflow")return value=="visible"||value=="hidden"||value=="clip"||value=="inherit"||
        value=="initial"||value=="unset"||value=="revert";
    if(property=="display")
        return value=="block"||value=="inline"||value=="inline-block"||value=="list-item"||
               value=="none"||value=="contents";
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
}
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
Style compute(Writer& writer,Element* e,Name tag,const Item& parent){
    Style result;
    auto& item=result.item;
    item.flags=parent.flags&(Bold|Italic|Underline|Rtl|Center|Right|Left|AutoDirection|AlignEnd|Justify|LinkNewContext|FormNewContext|NoValidate);
    item.strikeThrough=parent.strikeThrough;
    item.overline=parent.overline;
    item.letterSpacing=parent.letterSpacing;
    item.wordSpacing=parent.wordSpacing;
    item.lineHeightKind=parent.lineHeightKind;
    item.lineHeight=parent.lineHeight;
    item.size=parent.size;item.color=parent.color;item.font=parent.font;item.link=parent.link;item.linkId=parent.linkId;
    item.fontWeight=parent.fontWeight;
    item.fontStretch=parent.fontStretch;
    item.fontStyle=parent.fontStyle;
    item.textTransform=parent.textTransform;
    item.whiteSpace=parent.whiteSpace;
    item.fontVariantCaps=parent.fontVariantCaps;
    item.fontFeatureOn=parent.fontFeatureOn;
    item.fontFeatureOff=parent.fontFeatureOff;
    item.labelFor=parent.labelFor;
    item.implicitLabel=parent.implicitLabel;
    auto dir=lower(attr(e,"dir"));
    if(dir=="rtl"||dir=="ltr"){
        item.flags&=~AutoDirection;
        flag(item,Rtl,dir=="rtl");
    }else if(dir=="auto")item.flags|=AutoDirection;
    if(lxb_dom_element_has_attribute(e,bytes("hidden"),6))result.hidden=true;
    static constexpr Name blocks[]={"html","body","main","article","section","nav","aside","header","footer",
        "div","p","pre","ul","ol","li","blockquote","form","fieldset","legend","hr","table","tr","th","td","caption","input","textarea","select","button","figure","figcaption","details","summary","address"};
    result.block=std::find(std::begin(blocks),std::end(blocks),tag)!=std::end(blocks);
    if(tag=="img"){
        result.block=false;
        auto dimension=[&](Name key){
            auto raw=attr(e,key);
            unsigned value=0;
            auto [end,error]=std::from_chars(raw.data(),raw.data()+raw.size(),value);
            return error==std::errc{}&&end==raw.data()+raw.size()&&value<=8192?
                BoxLength{float(value),SizeUnit::Pixels}:BoxLength{};
        };
        item.width=dimension("width");
        item.height=dimension("height");
    }
    item.listStyle=parent.listStyle;
    result.listItem=tag=="li";
    if(tag=="ol"||tag=="ul"||tag=="menu"){
        item.listStyle=tag=="ol"?ListStyle::Decimal:ListStyle::Disc;
        const auto type=attr(e,"type");
        if(type=="a")item.listStyle=ListStyle::LowerAlpha;
        else if(type=="A")item.listStyle=ListStyle::UpperAlpha;
        else if(type=="i")item.listStyle=ListStyle::LowerRoman;
        else if(type=="I")item.listStyle=ListStyle::UpperRoman;
        else if(type=="circle")item.listStyle=ListStyle::Circle;
        else if(type=="square")item.listStyle=ListStyle::Square;
        item.margin[0]=item.margin[2]=8;
        result.block=true;
    }
    if(tag=="table")item.flags|=Table;
    if(tag=="tr")item.flags|=TableRow;
    if(tag=="td"||tag=="th"){
        item.flags|=TableCell;
        std::fill_n(item.padding,4,3);
        if(tag=="th"){
            item.flags&=~(Left|Right|AlignEnd);
            item.flags|=Bold|Center;
        }
    }
    if(tag=="caption"){
        item.flags&=~(Left|Right|AlignEnd);
        item.flags|=Center;
        item.margin[2]=4;
    }
    if(tag=="input"||tag=="textarea"||tag=="select"||tag=="button"){
        item.flags|=BorderBox;
        item.border=1;
        item.borderColor=0xff85828a;
        item.background=0xfffaf9fc;
        std::fill_n(item.padding,4,5);
        item.width={tag=="textarea"?320.f:220.f,SizeUnit::Pixels};
        item.height={tag=="textarea"?84.f:32.f,SizeUnit::Pixels};
        if(tag=="input"){
            const auto type=lower(attr(e,"type"));
            if(type=="checkbox"||type=="radio"){
                item.width={18,SizeUnit::Pixels};
                item.height={18,SizeUnit::Pixels};
                std::fill_n(item.padding,4,0);
            }else if(type=="range"){
                item.width={180,SizeUnit::Pixels};
                item.height={24,SizeUnit::Pixels};
                item.border=0;
                item.background=0;
                std::fill_n(item.padding,4,0);
            }else if(type=="button"||type=="submit"||type=="reset"){
                item.flags&=~(Left|Right|AlignEnd);
                item.flags|=Center|Bold;
                item.width={100,SizeUnit::Pixels};
                item.background=0xffeeeaf4;
            }
        }
        if(tag=="button"){
            item.flags&=~(Left|Right|AlignEnd);
            item.flags|=Center|Bold;
            item.width={100,SizeUnit::Pixels};
            item.background=0xffeeeaf4;
        }
    }
    if(tag=="textarea")item.whiteSpace=WhiteSpaceMode::PreWrap;
    if(tag=="body")std::fill_n(item.margin,4,8);
    if(tag=="p"||tag=="pre"||tag=="blockquote")item.margin[0]=item.margin[2]=8;
    if(tag.size()==2&&tag[0]=='h'&&tag[1]>='1'&&tag[1]<='6'){
        constexpr int sizes[]={32,24,20,16,14,12};
        result.block=true;item.size=sizes[tag[1]-'1'];item.flags|=Bold;
        item.margin[0]=14;item.margin[2]=8;
    }
    if(tag=="strong"||tag=="b")item.flags|=Bold;
    if(tag=="em"||tag=="i"){
        item.flags|=Italic;
        item.fontStyle=FontStyle::Italic;
    }
    if(tag=="pre")item.whiteSpace=WhiteSpaceMode::Pre;
    if(tag=="code"||tag=="pre")item.font=writer.put(L"Consolas");
    if(tag=="u")item.flags|=Underline;
    if(tag=="a"&&!attr(e,"href").empty()){item.color=0xff255ec4;item.flags|=Underline;}
    if(tag=="hr"){item.border=1;item.borderColor=0xffbbbbbb;}
    // Lexbor matches selectors and resolves competing declarations including
    // inline rules and !important. Resolve inherited and relative values here.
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
    // Resolve direction before applying logical properties in cascade order.
    for(const auto& rule:rules)if(rule.name=="direction"){
        const auto value=lower(trim(rule.value));
        if(value=="rtl"||value=="ltr"){
            item.flags&=~AutoDirection;
            flag(item,Rtl,value=="rtl");
        }else if(value=="inherit"||value=="unset"){
            item.flags=(item.flags&~(Rtl|AutoDirection))|(parent.flags&(Rtl|AutoDirection));
        }else if(value=="initial"){
            item.flags&=~(Rtl|AutoDirection);
        }
    }
    if(tag=="ol"||tag=="ul"||tag=="menu")item.padding[item.flags&Rtl?1:3]=40;
    for(auto& rule:rules)if(rule.name=="font-size")
        if(auto size=fontSizeValue(rule.value,parent.size))item.size=*size;
    // Resolve color before other declarations because currentColor refers to
    // the element's final color regardless of declaration order.
    for(auto& rule:rules)if(rule.name=="color"){
        const auto value=lower(trim(rule.value));
        item.color=value=="initial"?0xff000000:color(value,parent.color,parent.color);
    }
    auto copyVariantFeatures=[&](std::uint64_t mask,const Item& source){
        item.fontFeatureOn=(item.fontFeatureOn&~mask)|(source.fontFeatureOn&mask);
        item.fontFeatureOff=(item.fontFeatureOff&~mask)|(source.fontFeatureOff&mask);
    };
    auto applyVariantFeatures=[&](std::uint64_t mask,const FontVariantState& state){
        item.fontFeatureOn=(item.fontFeatureOn&~mask)|(state.on&mask);
        item.fontFeatureOff=(item.fontFeatureOff&~mask)|(state.off&mask);
    };
    for(auto& rule:rules){
        Name key=rule.name;
        auto normalized=lower(trim(rule.value));
        Name value=normalized;
        if(key=="color")continue;
        if(key=="display"){
            if(value=="none")result.hidden=true;
            else if(value=="list-item"){result.block=true;result.listItem=true;}
            else if(value=="inline"||value=="inline-block"){result.block=false;result.listItem=false;}
            else if(value=="block"){result.block=true;result.listItem=false;}
            else if(value!="contents")result.block=true;
        }else if(key=="background-image"){
            if(value=="none"){item.backgroundKind=BackgroundKind::Solid;item.backgroundImage={};}
            else if(value.starts_with("linear-gradient(")||value.starts_with("repeating-linear-gradient(")||
                    value.starts_with("radial-gradient("))gradient(rule.value,item,false,item.color);
            else if(auto reference=cssUrl(rule.value)){
                auto image=writer.putUrlReference(*reference,rule.group);
                if(image.length){item.backgroundKind=BackgroundKind::Solid;item.backgroundImage=image;}
            }
        }
        else if(key=="background"&&(value.starts_with("linear-gradient(")||value.starts_with("repeating-linear-gradient(")||
                                     value.starts_with("radial-gradient("))){
            if(gradient(rule.value,item,true,item.color)){
                item.backgroundRepeat=BackgroundRepeat::Both;
                item.backgroundSize=BackgroundSize::Auto;
                item.backgroundWidth=item.backgroundHeight={};
                item.backgroundPositionX=item.backgroundPositionY=0.f;
                item.backgroundOffsetX=item.backgroundOffsetY=0.f;
                item.backgroundFromRight=item.backgroundFromBottom=false;
            }
        }
        else if(key=="background"&&value.starts_with("url(")){
            if(auto reference=cssUrl(rule.value)){
                auto image=writer.putUrlReference(*reference,rule.group);
                if(image.length){
                    item.backgroundKind=BackgroundKind::Solid;item.background=0;item.backgroundImage=image;
                    item.backgroundRepeat=BackgroundRepeat::Both;item.backgroundSize=BackgroundSize::Auto;
                    item.backgroundWidth=item.backgroundHeight={};
                    item.backgroundPositionX=item.backgroundPositionY=0.f;
                    item.backgroundOffsetX=item.backgroundOffsetY=0.f;
                    item.backgroundFromRight=item.backgroundFromBottom=false;
                }
            }
        }
        else if(key=="background-repeat"){
            if(value=="repeat")item.backgroundRepeat=BackgroundRepeat::Both;
            else if(value=="repeat-x")item.backgroundRepeat=BackgroundRepeat::Horizontal;
            else if(value=="repeat-y")item.backgroundRepeat=BackgroundRepeat::Vertical;
            else if(value=="no-repeat")item.backgroundRepeat=BackgroundRepeat::None;
            else if(value=="inherit")item.backgroundRepeat=parent.backgroundRepeat;
            else if(value=="initial"||value=="unset"||value=="revert")item.backgroundRepeat=BackgroundRepeat::Both;
        }
        else if(key=="background-position"){
            if(value=="inherit"){
                item.backgroundPositionX=parent.backgroundPositionX;
                item.backgroundPositionY=parent.backgroundPositionY;
                item.backgroundOffsetX=parent.backgroundOffsetX;
                item.backgroundOffsetY=parent.backgroundOffsetY;
                item.backgroundFromRight=parent.backgroundFromRight;
                item.backgroundFromBottom=parent.backgroundFromBottom;
            }else if(value=="initial"||value=="unset"||value=="revert"){
                item.backgroundPositionX=item.backgroundPositionY=0.f;
                item.backgroundOffsetX=item.backgroundOffsetY=0.f;
                item.backgroundFromRight=item.backgroundFromBottom=false;
            }
            else if(auto position=backgroundPosition(value)){
                item.backgroundPositionX=position->x;
                item.backgroundPositionY=position->y;
                item.backgroundOffsetX=position->offsetX;
                item.backgroundOffsetY=position->offsetY;
                item.backgroundFromRight=position->fromRight;
                item.backgroundFromBottom=position->fromBottom;
            }
        }
        else if(key=="background-size"){
            if(value=="contain")item.backgroundSize=BackgroundSize::Contain;
            else if(value=="cover")item.backgroundSize=BackgroundSize::Cover;
            else if(value=="auto"||value=="initial"||value=="unset"||value=="revert"){
                item.backgroundSize=BackgroundSize::Auto;
                item.backgroundWidth=item.backgroundHeight={};
            }
            else if(value=="inherit"){
                item.backgroundSize=parent.backgroundSize;
                item.backgroundWidth=parent.backgroundWidth;
                item.backgroundHeight=parent.backgroundHeight;
            }
            else if(auto size=backgroundSize(value)){
                item.backgroundSize=BackgroundSize::Explicit;
                item.backgroundWidth=size->first;
                item.backgroundHeight=size->second;
            }
        }
        else if(key=="background-color")item.background=color(value,item.background,item.color);
        else if(key=="background"&&value=="none"){
            item.backgroundKind=BackgroundKind::Solid;
            item.background=0;
            item.backgroundImage={};
            item.backgroundRepeat=BackgroundRepeat::Both;
            item.backgroundSize=BackgroundSize::Auto;
            item.backgroundWidth=item.backgroundHeight={};
            item.backgroundPositionX=item.backgroundPositionY=0.f;
            item.backgroundOffsetX=item.backgroundOffsetY=0.f;
            item.backgroundFromRight=item.backgroundFromBottom=false;
        }
        else if(key=="background"){
            item.backgroundKind=BackgroundKind::Solid;
            item.background=color(value,item.background,item.color);
            item.backgroundImage={};
            item.backgroundRepeat=BackgroundRepeat::Both;
            item.backgroundSize=BackgroundSize::Auto;
            item.backgroundWidth=item.backgroundHeight={};
            item.backgroundPositionX=item.backgroundPositionY=0.f;
            item.backgroundOffsetX=item.backgroundOffsetY=0.f;
            item.backgroundFromRight=item.backgroundFromBottom=false;
        }
        else if(key=="object-fit"){
            if(value=="contain")item.objectFit=ObjectFit::Contain;
            else if(value=="cover")item.objectFit=ObjectFit::Cover;
            else if(value=="fill"||value=="initial"||value=="unset"||value=="revert")item.objectFit=ObjectFit::Fill;
        }else if(key=="object-position"){
            if(value=="inherit"){
                item.objectPositionX=parent.objectPositionX;
                item.objectPositionY=parent.objectPositionY;
                item.objectOffsetX=parent.objectOffsetX;
                item.objectOffsetY=parent.objectOffsetY;
                item.objectFromRight=parent.objectFromRight;
                item.objectFromBottom=parent.objectFromBottom;
            }else if(value=="initial"||value=="unset"||value=="revert"){
                item.objectPositionX=item.objectPositionY=.5f;
                item.objectOffsetX=item.objectOffsetY=0.f;
                item.objectFromRight=item.objectFromBottom=false;
            }else if(auto position=backgroundPosition(value)){
                item.objectPositionX=position->x;
                item.objectPositionY=position->y;
                item.objectOffsetX=position->offsetX;
                item.objectOffsetY=position->offsetY;
                item.objectFromRight=position->fromRight;
                item.objectFromBottom=position->fromBottom;
            }
        }
        else if(key=="font-weight"){
            if(value=="inherit"||value=="unset"){
                item.fontWeight=parent.fontWeight;
                flag(item,Bold,bool(parent.flags&Bold));
            }else if(value=="normal"||value=="initial"||value=="revert"){
                item.fontWeight=400;
                flag(item,Bold,false);
            }else if(value=="bold"){
                item.fontWeight=700;
                flag(item,Bold,false);
            }else if(value=="bolder"||value=="lighter"){
                unsigned parentWeight=parent.fontWeight;
                if(parent.flags&Bold)parentWeight=std::max(parentWeight,700u);
                if(value=="bolder")item.fontWeight=parentWeight<=350?400:parentWeight<=550?700:900;
                else item.fontWeight=parentWeight<=550?100:parentWeight<=750?400:parentWeight<=900?700:900;
                flag(item,Bold,false);
            }else if(auto weight=fontWeightValue(value)){
                item.fontWeight=*weight;
                flag(item,Bold,false);
            }
        }
        else if(key=="font-stretch"){
            if(value=="inherit"||value=="unset")item.fontStretch=parent.fontStretch;
            else if(value=="initial"||value=="revert")item.fontStretch=5;
            else if(auto stretch=fontStretchValue(value))item.fontStretch=*stretch;
        }
        else if(key=="font-variant"){
            if(value=="inherit"||value=="unset"){
                item.fontVariantCaps=parent.fontVariantCaps;
                item.fontFeatureOn=parent.fontFeatureOn;
                item.fontFeatureOff=parent.fontFeatureOff;
            }else if(value=="initial"||value=="revert"){
                item.fontVariantCaps=FontVariantCaps::Normal;
                item.fontFeatureOn=item.fontFeatureOff=0;
            }else if(auto variant=parseFontVariant(value,variantAllGroups)){
                item.fontVariantCaps=variant->caps;
                item.fontFeatureOn=variant->on;
                item.fontFeatureOff=variant->off;
            }
        }else if(key=="font-variant-caps"){
            if(value=="inherit"||value=="unset")item.fontVariantCaps=parent.fontVariantCaps;
            else if(value=="initial"||value=="revert")item.fontVariantCaps=FontVariantCaps::Normal;
            else if(auto variant=parseFontVariant(value,variantCapsGroup))item.fontVariantCaps=variant->caps;
        }else if(key=="font-variant-ligatures"||key=="font-variant-numeric"||
                 key=="font-variant-east-asian"||key=="font-variant-position"||key=="font-variant-alternates"){
            unsigned groups=0;
            std::uint64_t mask=0;
            if(key=="font-variant-ligatures"){groups=variantLigaturesGroups;mask=variantLigatureFeatures;}
            else if(key=="font-variant-numeric"){groups=variantNumericGroups;mask=variantNumericFeatures;}
            else if(key=="font-variant-east-asian"){groups=variantEastAsianGroups;mask=variantEastAsianFeatures;}
            else if(key=="font-variant-position"){groups=variantPositionGroup;mask=variantPositionFeatures;}
            else{groups=variantAlternatesGroup;mask=variantAlternatesFeatures;}
            if(value=="inherit"||value=="unset")copyVariantFeatures(mask,parent);
            else if(value=="initial"||value=="revert")applyVariantFeatures(mask,{});
            else if(auto variant=parseFontVariant(value,groups))applyVariantFeatures(mask,*variant);
        }
        else if(key=="font-style"){
            if(value=="inherit"||value=="unset")item.fontStyle=parent.fontStyle;
            else if(value=="normal"||value=="initial"||value=="revert")item.fontStyle=FontStyle::Normal;
            else if(value=="italic")item.fontStyle=FontStyle::Italic;
            else if(value=="oblique")item.fontStyle=FontStyle::Oblique;
            flag(item,Italic,item.fontStyle!=FontStyle::Normal);
        }
        else if(key=="text-transform"){
            if(value=="inherit"||value=="unset")item.textTransform=parent.textTransform;
            else if(value=="initial"||value=="revert"||value=="none")item.textTransform=TextTransform::None;
            else if(value=="capitalize")item.textTransform=TextTransform::Capitalize;
            else if(value=="uppercase")item.textTransform=TextTransform::Uppercase;
            else if(value=="lowercase")item.textTransform=TextTransform::Lowercase;
        }
        else if(key=="font-family"){
            auto name=trim(Name(rule.value).substr(0,rule.value.find(',')));
            if(name.size()>=2&&(name.front()=='"'||name.front()=='\'')){name.remove_prefix(1);name.remove_suffix(1);}
            if(name=="sans-serif")name="Segoe UI";
            if(name=="serif")name="Times New Roman";
            if(name=="monospace")name="Consolas";
            item.font=writer.put(wide(name.substr(0,80)));
        }else if(key=="letter-spacing"){
            if(value=="inherit"||value=="unset")item.letterSpacing=parent.letterSpacing;
            else if(value=="normal"||value=="initial"||value=="revert")item.letterSpacing=0;
            else if(auto spacing=spacingLength(value,item.size))item.letterSpacing=*spacing;
        }else if(key=="word-spacing"){
            if(value=="inherit"||value=="unset")item.wordSpacing=parent.wordSpacing;
            else if(value=="normal"||value=="initial"||value=="revert")item.wordSpacing=0;
            else if(auto spacing=spacingLength(value,item.size))item.wordSpacing=*spacing;
        }else if(key=="line-height"){
            if(value=="inherit"||value=="unset"){
                item.lineHeightKind=parent.lineHeightKind;
                item.lineHeight=parent.lineHeight;
            }else if(value=="normal"||value=="initial"||value=="revert"){
                item.lineHeightKind=LineHeightKind::Normal;
                item.lineHeight=0;
            }else if(auto height=lineHeightValue(value,item.size)){
                item.lineHeightKind=height->first;
                item.lineHeight=height->second;
            }
        }else if(key=="text-decoration"||key=="text-decoration-line"){
            if(value=="inherit"){
                flag(item,Underline,bool(parent.flags&Underline));
                item.strikeThrough=parent.strikeThrough;
                item.overline=parent.overline;
            }else if(value=="none"||value=="initial"||value=="unset"||value=="revert"){
                flag(item,Underline,false);
                item.strikeThrough=false;
                item.overline=false;
            }else{
                bool underline=false,strike=false,overline=false,supported=true;
                auto remaining=Name(value);
                while(!remaining.empty()){
                    auto split=remaining.find_first_of(" \t\r\n\f");
                    auto word=remaining.substr(0,split);
                    if(word=="underline")underline=true;
                    else if(word=="line-through")strike=true;
                    else if(word=="overline")overline=true;
                    else{supported=false;break;}
                    if(split==remaining.npos)break;
                    remaining=trim(remaining.substr(split));
                }
                if(supported&&(underline||strike||overline)){
                    flag(item,Underline,underline);
                    item.strikeThrough=strike;
                    item.overline=overline;
                }
            }
        }
        else if(key=="text-align"){
            constexpr unsigned align=Left|Right|Center|AlignEnd|Justify;
            item.flags&=~align;
            if(value=="inherit"||value=="unset")item.flags|=parent.flags&align;
            if(value=="justify")item.flags|=Justify;
            if(value=="end")item.flags|=AlignEnd;
            if(value=="right")item.flags|=Right;
            if(value=="left")item.flags|=Left;
            if(value=="center")item.flags|=Center;
        }else if(key=="white-space"){
            if(value=="inherit"||value=="unset")item.whiteSpace=parent.whiteSpace;
            else if(value=="initial"||value=="revert")item.whiteSpace=WhiteSpaceMode::Normal;
            else if(auto mode=whiteSpaceValue(value))item.whiteSpace=*mode;
        }
        else if(key=="list-style-type"||key=="list-style"){
            constexpr std::pair<Name,ListStyle> styles[]={
                {"disc",ListStyle::Disc},{"circle",ListStyle::Circle},{"square",ListStyle::Square},
                {"decimal",ListStyle::Decimal},{"lower-alpha",ListStyle::LowerAlpha},
                {"upper-alpha",ListStyle::UpperAlpha},{"lower-latin",ListStyle::LowerAlpha},
                {"upper-latin",ListStyle::UpperAlpha},{"lower-roman",ListStyle::LowerRoman},
                {"upper-roman",ListStyle::UpperRoman},{"none",ListStyle::None}
            };
            auto word=value.substr(0,value.find_first_of(" \t"));
            for(auto [name,marker]:styles)if(word==name){item.listStyle=marker;break;}
            if(value=="initial")item.listStyle=ListStyle::Disc;
            else if(value=="inherit"||value=="unset")item.listStyle=parent.listStyle;
        }
        else if(key=="box-sizing")flag(item,BorderBox,value=="border-box");
        else if(key=="width"||key=="height"||key=="min-width"||key=="max-width"||
                key=="min-height"||key=="max-height"||key=="inline-size"||key=="block-size"||
                key=="min-inline-size"||key=="max-inline-size"||key=="min-block-size"||key=="max-block-size"){
            BoxLength Item::* member=&Item::width;
            if(key=="height"||key=="block-size")member=&Item::height;
            else if(key=="min-width"||key=="min-inline-size")member=&Item::minWidth;
            else if(key=="max-width"||key=="max-inline-size")member=&Item::maxWidth;
            else if(key=="min-height"||key=="min-block-size")member=&Item::minHeight;
            else if(key=="max-height"||key=="max-block-size")member=&Item::maxHeight;
            if(value=="inherit")item.*member=parent.*member;
            else if(auto size=boxLength(value,item.size))item.*member=*size;
        }
        else if(key=="margin"||key.starts_with("margin-"))sides(item,parent,key,value,true);
        else if(key=="padding"||key.starts_with("padding-"))sides(item,parent,key,value,false);
        else if(key=="border-radius"){
            if(value=="inherit"){
                item.borderRadius=parent.borderRadius;
                item.borderRadiusPercent=parent.borderRadiusPercent;
            }else if(value=="initial"||value=="unset"||value=="revert"){
                item.borderRadius=0;
                item.borderRadiusPercent=false;
            }else if(auto radius=boxLength(value,item.size);
                     radius&&(radius->unit==SizeUnit::Pixels||radius->unit==SizeUnit::Percent)){
                item.borderRadius=std::clamp(radius->value,0.f,4096.f);
                item.borderRadiusPercent=radius->unit==SizeUnit::Percent;
            }
        }
        else if(key=="overflow"){
            if(value=="inherit")item.overflowClip=parent.overflowClip;
            else if(value=="hidden"||value=="clip")item.overflowClip=true;
            else if(value=="visible"||value=="auto"||value=="scroll"||
                    value=="initial"||value=="unset"||value=="revert")item.overflowClip=false;
        }
        else if(key=="border-color")item.borderColor=color(value,item.color,item.color);
        else if(key=="border-width")item.border=length(value,item.size);
        else if(key=="border"){
            if(value=="none")item.border=0;
            else while(!value.empty()){
                auto pos=value.find(' ');
                auto part=value.substr(0,pos);
                item.border=length(part,item.size,item.border);
                item.borderColor=color(part,item.borderColor,item.color);
                if(pos==value.npos)break;
                value=trim(value.substr(pos));
            }
        }
    }
    return result;
}
}
