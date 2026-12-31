#include "css_values.h"
#include <algorithm>
#include <charconv>
#include <cmath>
#include <tuple>

namespace web::markup {
namespace {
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
} // namespace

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
std::optional<BackgroundRepeat> backgroundRepeatValue(Name raw){
    raw=trim(raw);
    if(raw=="repeat-x")return BackgroundRepeat::Horizontal;
    if(raw=="repeat-y")return BackgroundRepeat::Vertical;
    const auto split=raw.find_first_of(" \t\r\n\f");
    const auto x=raw.substr(0,split),y=split==Name::npos?x:trim(raw.substr(split));
    auto axis=[](Name value){return value=="repeat"||value=="no-repeat"||value=="round"||value=="space";};
    if(!axis(x)||!axis(y))return {};
    const unsigned horizontal=x=="round"?unsigned(BackgroundRepeat::RoundX):
        x=="space"?unsigned(BackgroundRepeat::SpaceX):x=="no-repeat"?unsigned(BackgroundRepeat::Vertical):0;
    const unsigned vertical=y=="round"?unsigned(BackgroundRepeat::RoundY):
        y=="space"?unsigned(BackgroundRepeat::SpaceY):y=="no-repeat"?unsigned(BackgroundRepeat::Horizontal):0;
    return BackgroundRepeat(horizontal|vertical);
}

std::optional<BackgroundAttachment> backgroundAttachmentValue(Name raw){
    if(raw=="scroll")return BackgroundAttachment::Scroll;
    if(raw=="fixed")return BackgroundAttachment::Fixed;
    if(raw=="local")return BackgroundAttachment::Local;
    return {};
}

std::optional<BackgroundBox> backgroundBoxValue(Name raw){
    if(raw=="border-box")return BackgroundBox::Border;
    if(raw=="padding-box")return BackgroundBox::Padding;
    if(raw=="content-box")return BackgroundBox::Content;
    return {};
}

std::optional<BackgroundPosition> backgroundPosition(Name raw,BackgroundAxis requested){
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
    if(requested!=BackgroundAxis::Both){
        const bool horizontal=requested==BackgroundAxis::X;
        const auto axis=horizontal?Axis::Horizontal:Axis::Vertical;
        if(count>2)return {};
        if(count==1){
            auto parsed=value(parts[0]);
            if(!parsed)return {};
            auto [fraction,pixels,kind]=*parsed;
            if(kind!=Axis::Any&&kind!=axis)return {};
            BackgroundPosition result;
            if(horizontal){result.x=fraction;result.offsetX=pixels;}
            else{result.y=fraction;result.offsetY=pixels;}
            return result;
        }
        auto side=edge(parts[0]);
        if(!side||side->first!=axis)return {};
        parts[count++]="center";
    }
    if(count>=3){
        BackgroundPosition result;
        bool haveX=false,haveY=false,center=false;
        for(size_t i=0;i<count;++i){
            if(parts[i]=="center"){
                if(center)return {};
                center=true;
                continue;
            }
            auto side=edge(parts[i]);
            if(!side)return {};
            float pixels=0.f;
            float fraction=side->second?1.f:0.f;
            bool fromEnd=side->second;
            if(i+1<count){
                if(parts[i+1].ends_with('%')){
                    auto parsed=value(parts[++i]);
                    if(!parsed)return {};
                    float distance=std::get<0>(*parsed);
                    fraction=fromEnd?1.f-distance:distance;
                    fromEnd=false;
                }else if(auto parsed=offset(parts[i+1])){
                    pixels=*parsed;
                    ++i;
                }
            }
            auto axis=side->first;
            if(axis==Axis::Horizontal){
                if(haveX)return {};
                result.x=fraction;result.fromRight=fromEnd;result.offsetX=pixels;haveX=true;
            }else{
                if(haveY)return {};
                result.y=fraction;result.fromBottom=fromEnd;result.offsetY=pixels;haveY=true;
            }
        }
        if(int(haveX)+int(haveY)+int(center)!=2)return {};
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
namespace {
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
} // namespace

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
} // namespace web::markup
