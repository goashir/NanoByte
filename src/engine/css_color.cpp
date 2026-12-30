#include "css_values.h"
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

namespace web::markup {
namespace {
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
unsigned parseColor(Name raw,unsigned fallback,unsigned currentColor,unsigned depth,
               UnmappedColor* unmapped){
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
            const unsigned packed=parseColor(colorText,invalid,currentColor,depth+1,&source);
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
} // namespace

unsigned color(Name raw,unsigned fallback,unsigned currentColor){
    return parseColor(raw,fallback,currentColor,0,nullptr);
}
} // namespace web::markup
