#include "css_rules.h"
#include "css_values.h"
#include <algorithm>
#include <charconv>
#include <cmath>

namespace web::markup {
namespace {
// Resolve dimension tokens at the element boundary, after var() substitution.
// The root's own font-size and media conditions still use the initial 16px.
void resolveRootLengths(std::string& value,int root){
    if(root==16||value.find_first_of("rR")==value.npos)return;
    const auto text=lower(value);
    if(text.find("rem")==text.npos)return;
    const Name input=text;
    std::string result;
    size_t copied=0;
    char quote=0;
    for(size_t i=0;i<input.size();++i){
        const char c=input[i];
        if(c=='\\'&&i+1<input.size()){++i;continue;}
        if(quote){if(c==quote)quote=0;continue;}
        if(c=='"'||c=='\''){quote=c;continue;}
        if(input.substr(i).starts_with("url(")){
            i+=3;
            while(++i<input.size()){
                if(input[i]=='\\'&&i+1<input.size())++i;
                else if(quote){if(input[i]==quote)quote=0;}
                else if(input[i]=='"'||input[i]=='\'')quote=input[i];
                else if(input[i]==')')break;
            }
            continue;
        }
        if((c<'0'||c>'9')&&c!='.'&&c!='-')continue;
        if(i&&Name(" \t\n\r\f(,/*+").find(input[i-1])==Name::npos)continue;
        double number=0;
        auto [end,error]=std::from_chars(input.data()+i,input.data()+input.size(),number);
        if(error!=std::errc{}||!std::isfinite(number)||std::abs(number)>1e9)continue;
        const size_t unit=size_t(end-input.data());
        if(input.substr(unit,3)!="rem")continue;
        const size_t next=unit+3;
        if(next<input.size()&&Name(" \t\n\r\f),/*+").find(input[next])==Name::npos)continue;
        char buffer[48];
        auto converted=std::to_chars(buffer,buffer+sizeof(buffer),number*root);
        if(converted.ec!=std::errc{})continue;
        result.append(value,copied,i-copied);
        result.append(buffer,converted.ptr);
        result+="px";
        copied=next;
        i=next-1;
    }
    if(copied){
        result.append(value,copied);
        value=std::move(result);
    }
}
void flag(Item& item,unsigned bit,bool active){
    if(active)item.flags|=bit;else item.flags&=~bit;
}
void sides(Item& item,const Item& parent,Name property,Name value,bool margin){
    BoxLength* result=margin?item.margin:item.padding;
    auto parse=[&](Name part)->std::optional<BoxLength>{
        if(part=="none"||(!margin&&part=="auto"))return {};
        if(part=="inherit"||part=="initial"||part=="unset"||part=="revert")return BoxLength{0};
        return boxLength(part,item.size,margin);
    };
    auto component=[](Name& rest){
        unsigned depth=0;
        size_t n=0;
        for(;n<rest.size();++n){
            if(rest[n]=='(')++depth;
            else if(rest[n]==')'&&depth)--depth;
            else if(!depth&&Name(" \t\r\n\f").find(rest[n])!=Name::npos)break;
        }
        auto part=rest.substr(0,n);
        rest=trim(rest.substr(n));
        return part;
    };
    auto put=[&](int side,Name part){
        const bool inherit=part=="inherit";
        auto parsed=parse(part);
        if(!parsed)return;
        result[side]=inherit?(margin?parent.margin[side]:parent.padding[side]):*parsed;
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
            auto first=component(value);
            auto second=value.empty()?first:component(value);
            if(!value.empty()||!parse(first)||!parse(second))return;
            if((first=="inherit")!=(second=="inherit"))return;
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
    while(!value.empty()&&n<4)values[n++]=component(value);
    if(!n||!value.empty())return;
    for(int i=0;i<n;++i)if(!parse(values[i])||(n>1&&values[i]=="inherit"))return;
    put(0,values[0]);put(1,values[n>1?1:0]);
    put(2,values[n>2?2:0]);put(3,values[n>3?3:n>1?1:0]);
}
} // namespace

std::optional<OverflowMode> overflowMode(Name value){
    if(value=="visible")return OverflowMode::Visible;
    if(value=="clip")return OverflowMode::Clip;
    if(value=="hidden")return OverflowMode::Hidden;
    if(value=="auto"||value=="overlay")return OverflowMode::Auto;
    if(value=="scroll")return OverflowMode::Scroll;
    return {};
}

void applyCursor(Item& item,const Item& parent,Name value){
    if(value=="inherit"||value=="unset"){
        item.cursor=parent.cursor;
        return;
    }
    if(value=="initial"||value=="revert"){
        item.cursor=CursorStyle::Auto;
        return;
    }
    // A native keyword remains usable when a CSS cursor image is unavailable.
    if(auto comma=value.rfind(',');comma!=Name::npos)value=trim(value.substr(comma+1));
    using Cursor=CursorStyle;
    constexpr std::pair<Name,Cursor> keywords[]={
        {"auto",Cursor::Auto},{"default",Cursor::Default},{"none",Cursor::None},
        {"pointer",Cursor::Pointer},{"text",Cursor::Text},{"vertical-text",Cursor::Text},
        {"crosshair",Cursor::Crosshair},{"cell",Cursor::Crosshair},{"help",Cursor::Help},
        {"wait",Cursor::Wait},{"progress",Cursor::Progress},{"move",Cursor::Move},
        {"all-scroll",Cursor::Move},{"grab",Cursor::Move},{"grabbing",Cursor::Move},
        {"not-allowed",Cursor::NoDrop},{"no-drop",Cursor::NoDrop},
        {"e-resize",Cursor::ResizeHorizontal},{"w-resize",Cursor::ResizeHorizontal},
        {"ew-resize",Cursor::ResizeHorizontal},{"col-resize",Cursor::ResizeHorizontal},
        {"n-resize",Cursor::ResizeVertical},{"s-resize",Cursor::ResizeVertical},
        {"ns-resize",Cursor::ResizeVertical},{"row-resize",Cursor::ResizeVertical},
        {"ne-resize",Cursor::ResizeNorthEast},{"sw-resize",Cursor::ResizeNorthEast},
        {"nesw-resize",Cursor::ResizeNorthEast},{"nw-resize",Cursor::ResizeNorthWest},
        {"se-resize",Cursor::ResizeNorthWest},{"nwse-resize",Cursor::ResizeNorthWest},
        {"context-menu",Cursor::Default},{"copy",Cursor::Default},{"alias",Cursor::Default},
        {"zoom-in",Cursor::Crosshair},{"zoom-out",Cursor::Crosshair}};
    if(auto found=std::find_if(std::begin(keywords),std::end(keywords),
       [&](const auto& entry){return entry.first==value;});found!=std::end(keywords))item.cursor=found->second;
}

void applyScrollSpacing(Item& item,const Item& parent,Name key,Name value){
    const bool margin=key.starts_with("scroll-margin");
    auto& top=margin?item.scrollMarginTop:item.scrollPaddingTop;
    if(value=="inherit"){
        top=margin?parent.scrollMarginTop:parent.scrollPaddingTop;
        return;
    }
    if(value=="initial"||value=="unset"||value=="revert"){
        top={};
        return;
    }
    const unsigned limit=key=="scroll-margin"||key=="scroll-padding"?4:
        key.ends_with("-block")?2:1;
    BoxLength first;
    unsigned count=0;
    while(!value.empty()){
        if(count==limit)return;
        size_t end=0;
        int depth=0;
        for(;end<value.size();++end){
            const char c=value[end];
            if(c=='(')++depth;
            else if(c==')')--depth;
            else if(depth==0&&Name(" \t\r\n\f").find(c)!=Name::npos)break;
        }
        if(depth!=0)return;
        const auto token=value.substr(0,end);
        if(token=="none"||token=="inherit"||token=="initial"||token=="unset"||token=="revert")return;
        const auto length=boxLength(token,item.size,margin);
        if(!length||(margin&&(length->unit==SizeUnit::Auto||length->unit==SizeUnit::Percent||length->percent!=0)))return;
        if(!count++)first=*length;
        value=trim(value.substr(end));
    }
    if(count)top=first;
}

void applyScrollbarColor(Item& item,const Item& parent,Name value){
    if(value=="inherit"||value=="unset"){
        item.customScrollbarColors=parent.customScrollbarColors;
        item.scrollbarThumb=parent.scrollbarThumb;
        item.scrollbarTrack=parent.scrollbarTrack;
        return;
    }
    if(value=="auto"||value=="initial"||value=="revert"){
        item.customScrollbarColors=false;
        return;
    }
    size_t split=0;
    int depth=0;
    for(;split<value.size();++split){
        const char c=value[split];
        if(c=='(')++depth;
        else if(c==')')--depth;
        else if(!depth&&Name(" \t\r\n\f").find(c)!=Name::npos)break;
    }
    if(split==value.size())return;
    const auto thumb=trim(value.substr(0,split)),track=trim(value.substr(split));
    const auto thumbColor=color(thumb,0,item.color),trackColor=color(track,0,item.color);
    if((!thumbColor&&color(thumb,1,item.color)!=0)||(!trackColor&&color(track,1,item.color)!=0))return;
    item.customScrollbarColors=true;
    item.scrollbarThumb=thumbColor;
    item.scrollbarTrack=trackColor;
}

void applyOverscroll(Item& item,const Item& parent,Name key,Name value){
    const bool horizontal=key!="overscroll-behavior-y",vertical=key!="overscroll-behavior-x";
    if(value=="inherit"){
        if(horizontal)item.overscrollX=parent.overscrollX;
        if(vertical)item.overscrollY=parent.overscrollY;
        return;
    }
    auto behavior=[](Name token)->std::optional<OverscrollBehavior>{
        if(token=="auto")return OverscrollBehavior::Auto;
        if(token=="contain")return OverscrollBehavior::Contain;
        if(token=="none")return OverscrollBehavior::None;
        return {};
    };
    if(value=="initial"||value=="unset"||value=="revert")value="auto";
    const auto split=value.find_first_of(" \t\r\n\f");
    if(split!=Name::npos&&!(horizontal&&vertical))return;
    const auto first=behavior(value.substr(0,split));
    const auto second=split==Name::npos?first:behavior(trim(value.substr(split)));
    if(!first||!second)return;
    if(horizontal)item.overscrollX=*first;
    if(vertical)item.overscrollY=*second;
}

void applyOverflow(Item& item,const Item& parent,Name key,Name value){
    const bool horizontal=key!="overflow-y",vertical=key!="overflow-x";
    if(value=="inherit"){
        if(horizontal)item.overflowX=parent.overflowX;
        if(vertical)item.overflowY=parent.overflowY;
    }else if(value=="initial"||value=="unset"||value=="revert"){
        if(horizontal)item.overflowX=OverflowMode::Visible;
        if(vertical)item.overflowY=OverflowMode::Visible;
    }else if(horizontal&&vertical){
        const auto split=value.find_first_of(" \t\r\n\f");
        const auto x=overflowMode(value.substr(0,split));
        const auto y=split==Name::npos?x:overflowMode(trim(value.substr(split)));
        if(x&&y){
            item.overflowX=*x;
            item.overflowY=*y;
        }
    }else if(auto mode=overflowMode(value)){
        if(horizontal)item.overflowX=*mode;
        else item.overflowY=*mode;
    }
}

void applyAspectRatio(Item& item,const Item& parent,Name value){
    if(value=="inherit"){
        item.aspectRatio=parent.aspectRatio;
        item.preferIntrinsicRatio=parent.preferIntrinsicRatio;
        return;
    }
    if(value=="auto"||value=="initial"||value=="unset"||value=="revert"){
        item.aspectRatio=0;
        item.preferIntrinsicRatio=false;
        return;
    }
    bool intrinsic=false;
    const auto leading=value.find_first_of(" \t\r\n\f");
    if(value.substr(0,leading)=="auto"){
        value=trim(value.substr(leading));
        intrinsic=true;
    }else{
        const auto trailing=value.find_last_of(" \t\r\n\f");
        if(trailing!=Name::npos&&value.substr(trailing+1)=="auto"){
            value=trim(value.substr(0,trailing));
            intrinsic=true;
        }
    }
    auto readNumber=[](Name text)->std::optional<double>{
        text=trim(text);
        if(!text.empty()&&text.front()=='+')text.remove_prefix(1);
        if(text.empty())return {};
        double number=0;
        const auto [end,error]=std::from_chars(text.data(),text.data()+text.size(),number);
        if(error!=std::errc{}||end!=text.data()+text.size()||!std::isfinite(number)||number<0)return {};
        return number;
    };
    const auto slash=value.find('/');
    auto numerator=readNumber(value.substr(0,slash));
    auto denominator=slash==Name::npos?std::optional<double>{1}:readNumber(value.substr(slash+1));
    if(!numerator||!denominator)return;
    item.aspectRatio=*numerator>0&&*denominator>0?float(std::clamp(*numerator / *denominator,1e-6,1e6)):0.f;
    item.preferIntrinsicRatio=intrinsic;
}

void applyShadow(Item& item,const Item& parent,Name value,bool text){
    auto& shadows=text?item.textShadows:item.shadows;
    auto& shadowCount=text?item.textShadowCount:item.shadowCount;
    if(value=="inherit"||(text&&value=="unset")){
        shadows=text?parent.textShadows:parent.shadows;
        shadowCount=text?parent.textShadowCount:parent.shadowCount;
        return;
    }
    if(value=="none"||value=="initial"||value=="unset"||value=="revert"){
        shadows={};
        shadowCount=0;
        return;
    }
    std::array<BoxShadow,boxShadowLimit> parsed{};
    unsigned count=0;
    while(!value.empty()){
        BoxShadow shadow;
        float lengths[4]{};
        unsigned lengthCount=0;
        bool hasColor=false;
        while(!value.empty()&&value.front()!=','){
            size_t end=0;
            int depth=0;
            for(;end<value.size();++end){
                const char c=value[end];
                if(c=='(')++depth;
                else if(c==')')--depth;
                else if(depth==0&&(c==','||Name(" \t\r\n\f").find(c)!=Name::npos))break;
            }
            if(depth!=0)return;
            const auto token=value.substr(0,end);
            if(auto length=spacingLength(token,item.size)){
                if(lengthCount==(text?3u:4u))return;
                lengths[lengthCount++]=*length;
            }else if(token=="inset"){
                if(text||shadow.inset)return;
                shadow.inset=true;
            }else{
                if(hasColor)return;
                hasColor=true;
                shadow.currentColor=token=="currentcolor";
                if(!shadow.currentColor){
                    shadow.color=color(token,0,item.color);
                    if(!shadow.color&&color(token,1,item.color)!=0)return;
                }
            }
            value=trim(value.substr(end));
        }
        if(lengthCount<2||lengths[2]<0)return;
        shadow.x=lengths[0];shadow.y=lengths[1];
        shadow.blur=lengths[2];shadow.spread=lengths[3];
        if(count<boxShadowLimit)parsed[count++]=shadow;
        if(!value.empty()){
            value=trim(value.substr(1));
            if(value.empty())return;
        }
    }
    if(count){
        shadows=parsed;
        shadowCount=count;
    }
}

void applyOutline(Item& item,const Item& parent,Name key,Name value){
    auto& outline=item.outline;
    if(key=="outline-offset"){
        if(value=="inherit")outline.offset=parent.outline.offset;
        else if(value=="initial"||value=="unset"||value=="revert")outline.offset=0;
        else if(auto offset=spacingLength(value,item.size))outline.offset=*offset;
        return;
    }
    const bool shorthand=key=="outline";
    if(value=="inherit"||value=="initial"||value=="unset"||value=="revert"){
        const auto source=value=="inherit"?parent.outline:Outline{};
        if(shorthand||key=="outline-style")outline.style=source.style;
        if(shorthand||key=="outline-width")outline.width=source.width;
        if(shorthand||key=="outline-color"){
            outline.color=source.color;
            outline.currentColor=source.currentColor;
        }
        return;
    }
    Outline parsed=shorthand?Outline{}:outline;
    auto parseToken=[&](Name token){
        using Stroke=Outline::Style;
        if(shorthand||key=="outline-style"){
            if(token=="none"||token=="hidden"){parsed.style=Stroke::None;return true;}
            if(token=="solid"||token=="auto"){parsed.style=Stroke::Solid;return true;}
            if(token=="dotted"){parsed.style=Stroke::Dotted;return true;}
            if(token=="dashed"){parsed.style=Stroke::Dashed;return true;}
            if(token=="double"){parsed.style=Stroke::Double;return true;}
        }
        if(shorthand||key=="outline-width"){
            if(token=="thin"){parsed.width=1;return true;}
            if(token=="medium"){parsed.width=3;return true;}
            if(token=="thick"){parsed.width=5;return true;}
            if(auto width=spacingLength(token,item.size);width&&*width>=0){parsed.width=*width;return true;}
        }
        if(shorthand||key=="outline-color"){
            if(token=="currentcolor"){parsed.currentColor=true;return true;}
            const auto ink=color(token,0,item.color);
            if(ink||color(token,1,item.color)==0){
                parsed.currentColor=false;
                parsed.color=ink;
                return true;
            }
        }
        return false;
    };
    if(shorthand){
        while(!value.empty()){
            size_t end=0;
            int depth=0;
            for(;end<value.size();++end){
                char c=value[end];
                if(c=='(')++depth;
                else if(c==')')--depth;
                else if(!depth&&Name(" \t\r\n\f").find(c)!=Name::npos)break;
            }
            if(!parseToken(value.substr(0,end)))return;
            value=trim(value.substr(end));
        }
    }else if(!parseToken(value))return;
    parsed.offset=outline.offset;
    outline=parsed;
}

std::optional<DecorationStyle> decorationStyleValue(Name value){
    if(value=="solid")return DecorationStyle::Solid;
    if(value=="double")return DecorationStyle::Double;
    if(value=="dotted")return DecorationStyle::Dotted;
    if(value=="dashed")return DecorationStyle::Dashed;
    if(value=="wavy")return DecorationStyle::Wavy;
    return {};
}

bool applyTextDecoration(Item& item,const Item& parent,Name value,bool shorthand){
    if(value.empty())return false;
    bool underline=false,strike=false,overline=false;
    bool hasStyle=false,hasColor=false,hasThickness=false,none=false;
    unsigned ink=0;
    DecorationStyle style=DecorationStyle::Solid;
    BoxLength thickness{};
    if(value=="inherit"){
        underline=(parent.flags&Underline)!=0;
        strike=parent.strikeThrough;
        overline=parent.overline;
        hasColor=parent.customDecorationColor;
        ink=parent.decorationColor;
        style=parent.decorationStyle;
        thickness=parent.decorationThickness;
    }else if(value!="initial"&&value!="unset"&&value!="revert"){
        while(!value.empty()){
            size_t end=0;
            int depth=0;
            for(;end<value.size();++end){
                const char c=value[end];
                if(c=='(')++depth;
                else if(c==')')--depth;
                else if(!depth&&Name(" \t\r\n\f").find(c)!=Name::npos)break;
            }
            if(depth!=0)return false;
            const auto part=value.substr(0,end);
            if(part=="none"&&!none)none=true;
            else if(part=="underline"&&!underline)underline=true;
            else if(part=="line-through"&&!strike)strike=true;
            else if(part=="overline"&&!overline)overline=true;
            else if(!shorthand)return false;
            else if(auto parsed=decorationStyleValue(part);parsed&&!hasStyle){
                style=*parsed;
                hasStyle=true;
            }else if(auto length=boxLength(part,item.size);!hasThickness&&
                    ((length&&length->unit!=SizeUnit::Auto)||part=="auto"||part=="from-font")){
                thickness=length.value_or(BoxLength{});
                hasThickness=true;
            }else if(!hasColor){
                ink=color(part,0,item.color);
                if(!ink&&color(part,1,item.color)!=0)return false;
                hasColor=true;
            }else return false;
            value=trim(value.substr(end));
        }
        if(none&&(underline||strike||overline))return false;
    }
    flag(item,Underline,underline);
    item.strikeThrough=strike;
    item.overline=overline;
    if(shorthand){
        item.decorationStyle=style;
        item.customDecorationColor=hasColor;
        item.decorationColor=ink;
        item.decorationThickness=thickness;
    }
    return true;
}

void applyTypographyProperty(const Writer& writer,Item& item,const Item& parent,Name key,Name value){
    if(key=="font-size"){
        if(auto size=fontSizeValue(value,parent.size))item.size=*size;
        else if(auto length=calculatedLength(value,parent.size)){
            const double resolved=length->value+(length->percent*parent.size+length->vw*writer.viewport.width+
                length->vh*writer.viewport.height)*.01;
            item.size=int(std::lround(std::clamp(resolved,6.,128.)));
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
    else if(key=="font-style"){
        if(value=="inherit"||value=="unset")item.fontStyle=parent.fontStyle;
        else if(value=="normal"||value=="initial"||value=="revert")item.fontStyle=FontStyle::Normal;
        else if(value=="italic")item.fontStyle=FontStyle::Italic;
        else if(value=="oblique")item.fontStyle=FontStyle::Oblique;
        flag(item,Italic,item.fontStyle!=FontStyle::Normal);
    }
    else if(key=="letter-spacing"){
        if(value=="inherit"||value=="unset")item.letterSpacing=parent.letterSpacing;
        else if(value=="normal"||value=="initial"||value=="revert")item.letterSpacing=0;
        else if(auto spacing=spacingLength(value,item.size))item.letterSpacing=*spacing;
    }
}

namespace {
void applyBorderRadius(Item& item,const Item& parent,Name value){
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

std::optional<int> borderWidthValue(Name value,int em){
    if(value=="thin")return 1;
    if(value=="medium")return 3;
    if(value=="thick")return 5;
    if(auto width=spacingLength(value,em);width&&*width>=0)return int(std::lround(*width));
    return {};
}

void applyGeneratedBorder(GeneratedPresentation& result,const Item& host,Name key,Name value){
    auto& style=result.style;
    const bool shorthand=key=="border";
    if(value=="inherit"||value=="initial"||value=="unset"||value=="revert"){
        const bool inherit=value=="inherit";
        if(shorthand||key=="border-style")result.borderVisible=inherit&&host.border>0;
        if(shorthand||key=="border-width")style.border=inherit?host.border:3;
        if(shorthand||key=="border-color")style.borderColor=inherit?host.borderColor:style.color;
        return;
    }
    int width=shorthand?3:style.border;
    unsigned ink=shorthand?style.color:style.borderColor;
    bool visible=shorthand?false:result.borderVisible;
    bool widthSeen=false,colorSeen=false,styleSeen=false;
    do{
        size_t end=0;
        int depth=0;
        for(;end<value.size();++end){
            const auto c=value[end];
            if(c=='(')++depth;
            else if(c==')')--depth;
            else if(!depth&&Name(" \t\r\n\f").find(c)!=Name::npos)break;
        }
        if(depth!=0)return;
        const auto token=value.substr(0,end);
        if(!styleSeen&&(shorthand||key=="border-style")&&(token=="solid"||token=="none"||token=="hidden")){
            styleSeen=true;
            visible=token=="solid";
        }else if(auto parsed=(shorthand||key=="border-width")?borderWidthValue(token,style.size):std::optional<int>{};
                 parsed&&!widthSeen){
            widthSeen=true;
            width=*parsed;
        }else if(!colorSeen&&(shorthand||key=="border-color")){
            const auto candidate=color(token,0,style.color);
            if(!candidate&&color(token,1,style.color)!=0)return;
            colorSeen=true;
            ink=candidate;
        }else return;
        value=trim(value.substr(end));
        if(!shorthand&&!value.empty())return;
    }while(!value.empty());
    style.border=width;
    style.borderColor=ink;
    result.borderVisible=visible;
}
}

bool isGeneratedBoxProperty(Name key){
    return key=="display"||key=="background"||key=="background-color"||key=="width"||key=="height"||
        key=="box-sizing"||key=="padding"||key.starts_with("padding-")||key=="margin"||key.starts_with("margin-")||
        key=="border"||key=="border-width"||key=="border-style"||key=="border-color"||key=="border-radius"||
        key=="outline"||key=="outline-width"||key=="outline-style"||key=="outline-color"||key=="outline-offset";
}

void applyGeneratedBoxProperty(GeneratedPresentation& result,const Item& host,Name key,Name value){
    auto& style=result.style;
    if(key=="display"){
        if(value=="none")result.display=GeneratedDisplay::None;
        else if(value=="block")result.display=GeneratedDisplay::Block;
        else if(value=="inline-block")result.display=GeneratedDisplay::InlineBlock;
        else if(value=="inline"||value=="initial"||value=="unset"||value=="revert")result.display=GeneratedDisplay::Inline;
    }else if(key=="background"||key=="background-color"){
        if(key=="background"&&value=="none")style.background=0;
        else if(value=="inherit")style.background=host.background;
        else if(value=="initial"||value=="unset"||value=="revert")style.background=0;
        else style.background=color(value,style.background,style.color);
    }else if(key=="box-sizing"){
        if(value=="inherit")flag(style,BorderBox,(host.flags&BorderBox)!=0);
        else if(value=="border-box")flag(style,BorderBox,true);
        else if(value=="content-box"||value=="initial"||value=="unset"||value=="revert")flag(style,BorderBox,false);
    }else if(key=="width"||key=="height"){
        auto member=key=="width"?&Item::width:&Item::height;
        if(value=="inherit")style.*member=host.*member;
        else if(auto length=boxSizingLength(value,style.size))style.*member=*length;
    }else if(key=="border-radius")applyBorderRadius(style,host,value);
    else if(key=="border"||key=="border-width"||key=="border-style"||key=="border-color")applyGeneratedBorder(result,host,key,value);
    else if(key.starts_with("outline"))applyOutline(style,host,key,value);
    else sides(style,host,key,value,key.starts_with("margin"));
}

Style compute(Writer& writer,Element* e,Name tag,const Item& parent,bool embeddedObject){
    Style result;
    auto& item=result.item;
    item.visible=parent.visible;
    item.collapseTableBorders=parent.collapseTableBorders;
    item.captionBottom=parent.captionBottom;
    item.hideEmptyCells=parent.hideEmptyCells;
    item.tableSpacingX=parent.tableSpacingX;
    item.tableSpacingY=parent.tableSpacingY;
    item.customScrollbarColors=parent.customScrollbarColors;
    item.scrollbarThumb=parent.scrollbarThumb;
    item.scrollbarTrack=parent.scrollbarTrack;
    item.accentMode=parent.accentMode;
    item.accentColor=parent.accentColor;
    item.textShadows=parent.textShadows;
    item.textShadowCount=parent.textShadowCount;
    item.pointerEvents=parent.pointerEvents;
    item.cursor=parent.cursor;
    item.flags=parent.flags&(Bold|Italic|Underline|Rtl|Center|Right|Left|AutoDirection|AlignEnd|Justify|LinkNewContext|FormNewContext|NoValidate);
    item.strikeThrough=parent.strikeThrough;
    item.overline=parent.overline;
    item.customDecorationColor=parent.customDecorationColor;
    item.decorationColor=parent.decorationColor;
    item.decorationThickness=parent.decorationThickness;
    item.decorationStyle=parent.decorationStyle;
    item.underlineOffset=parent.underlineOffset;
    item.letterSpacing=parent.letterSpacing;
    item.wordSpacing=parent.wordSpacing;
    item.lineHeightKind=parent.lineHeightKind;
    item.lineHeight=parent.lineHeight;
    item.size=parent.size;item.color=parent.color;item.font=parent.font;item.fontList=parent.fontList;item.link=parent.link;item.linkId=parent.linkId;
    item.fontWeight=parent.fontWeight;
    item.fontStretch=parent.fontStretch;
    item.fontStyle=parent.fontStyle;
    item.textTransform=parent.textTransform;
    item.whiteSpace=parent.whiteSpace;
    item.tabStopLength=parent.tabStopLength;
    item.tabSpaceCount=parent.tabSpaceCount;
    item.wordBreak=parent.wordBreak;
    item.overflowWrap=parent.overflowWrap;
    item.fontVariantCaps=parent.fontVariantCaps;
    item.fontFeatureOn=parent.fontFeatureOn;
    item.fontFeatureOff=parent.fontFeatureOff;
    item.labelFor=parent.labelFor;
    item.implicitLabel=parent.implicitLabel;
    auto dir=lower(attr(e,"dir"));
    // HTML directionality for form data is independent of CSS direction.
    item.autoFieldDirection=dir=="auto";
    item.htmlRtl=dir=="rtl"||(dir!="ltr"&&dir!="auto"&&parent.htmlRtl);
    if(tag=="input"&&dir!="rtl"&&dir!="auto"&&lower(attr(e,"type"))=="tel")item.htmlRtl=false;
    if(dir=="rtl"||dir=="ltr"){
        item.flags&=~AutoDirection;
        flag(item,Rtl,dir=="rtl");
    }else if(dir=="auto"||tag=="bdi")item.flags|=AutoDirection;
    if(lxb_dom_element_has_attribute(e,bytes("hidden"),6))result.hidden=true;
    if(tag=="datalist"||tag=="rp"||tag=="source"||tag=="track"||
       (tag=="dialog"&&!lxb_dom_element_has_attribute(e,bytes("open"),4)))result.hidden=true;
    static constexpr Name blocks[]={"html","body","main","article","section","nav","aside","header","footer",
        "div","p","pre","ul","ol","li","dl","dt","dd","blockquote","form","fieldset","legend","hr","table","tr","th","td","caption","input","textarea","select","button","figure","figcaption","details","summary","address","hgroup","menu","dialog","search"};
    result.block=std::find(std::begin(blocks),std::end(blocks),tag)!=std::end(blocks);
    const bool imageButton=tag=="input"&&lower(attr(e,"type"))=="image";
    if(tag=="img"||tag=="svg"||tag=="video"||tag=="iframe"||embeddedObject||imageButton){
        if(tag=="video")item.objectFit=ObjectFit::Contain;
        result.block=false;
        auto dimension=[&](Name key){
            auto raw=trim(attr(e,key));
            const bool percent=raw.ends_with('%');
            if(percent)raw.remove_suffix(1);
            if(raw.empty())return BoxLength{};
            unsigned value=0;
            auto [end,error]=std::from_chars(raw.data(),raw.data()+raw.size(),value);
            return error==std::errc{}&&end==raw.data()+raw.size()&&value<=8192?
                BoxLength{float(value),percent?SizeUnit::Percent:SizeUnit::Pixels}:BoxLength{};
        };
        item.width=dimension("width");
        item.height=dimension("height");
        if(tag=="iframe"||embeddedObject)result.block=item.inlineBlock=true;
        if(tag=="iframe"){
            item.border=attr(e,"frameborder")=="0"?0:2;
            item.borderColor=0xff858585;
        }
    }
    if(tag=="col"||tag=="colgroup"){
        auto raw=trim(attr(e,"width"));
        const bool percentage=raw.ends_with('%');
        if(percentage)raw.remove_suffix(1);
        if(!raw.empty()){
            unsigned value=0;
            const auto parsed=std::from_chars(raw.data(),raw.data()+raw.size(),value);
            if(parsed.ec==std::errc{}&&parsed.ptr==raw.data()+raw.size()&&value<=8192)
                item.width={float(value),percentage?SizeUnit::Percent:SizeUnit::Pixels};
        }
    }
    item.listStyle=parent.listStyle;
    item.listMarkerInside=parent.listMarkerInside;
    item.listStyleImage=parent.listStyleImage;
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
    if(tag=="table"){
        item.flags|=Table;
        item.tableSpacingX=item.tableSpacingY=BoxLength{2};
    }
    if(tag=="tr")item.flags|=TableRow;
    if(tag=="td"||tag=="th"){
        item.flags|=TableCell;
        std::fill_n(item.padding,4,1);
        if(tag=="th"){
            item.flags&=~(Left|Right|AlignEnd);
            item.flags|=Bold|Center;
        }
    }
    if(tag=="caption"){
        item.flags&=~(Left|Right|AlignEnd);
        item.flags|=Center;
    }
    const bool formBox=tag=="input"||tag=="textarea"||tag=="select"||tag=="button";
    if(imageButton)result.block=item.inlineBlock=true;
    if(formBox&&!imageButton){
        item.inlineBlock=true;
        item.size=13;
        item.fontList={};
        item.font=writer.put(tag=="textarea"?L"Consolas":L"Arial");
        auto countAttribute=[&](Name key,unsigned fallback){
            auto raw=trim(attr(e,key));
            if(raw.empty())return fallback;
            unsigned n=0;
            auto [end,error]=std::from_chars(raw.data(),raw.data()+raw.size(),n);
            return error==std::errc{}&&end==raw.data()+raw.size()&&n?std::min(n,512u):fallback;
        };
        item.flags|=BorderBox;
        item.border=1;
        item.borderColor=0xff85828a;
        item.background=0xfffaf9fc;
        std::fill_n(item.padding,4,2);
        const bool multi=tag=="textarea";
        if(tag!="select"){
            const float fieldWidth=multi?countAttribute("cols",20)*7.5f+6:countAttribute("size",20)*8.f+6;
            item.width={fieldWidth,SizeUnit::Pixels};
        }
        item.height={multi?countAttribute("rows",2)*17.f+6:23.f,SizeUnit::Pixels};
        if(tag=="input"){
            const auto type=lower(attr(e,"type"));
            if(type=="checkbox"||type=="radio"){
                item.width={14,SizeUnit::Pixels};
                item.height={14,SizeUnit::Pixels};
                std::fill_n(item.padding,4,0);
            }else if(type=="color"){
                item.width={50,SizeUnit::Pixels};
                item.height={27,SizeUnit::Pixels};
            }else if(type=="range"){
                item.width={180,SizeUnit::Pixels};
                item.height={24,SizeUnit::Pixels};
                item.border=0;
                item.background=0;
                std::fill_n(item.padding,4,0);
            }else if(type=="button"||type=="submit"||type=="reset"){
                item.flags&=~(Left|Right|AlignEnd);
                item.flags|=Center|Bold;
                item.width={64,SizeUnit::Pixels};
                item.background=0xffeeeaf4;
            }
        }
        if(tag=="button"){
            item.flags&=~(Left|Right|AlignEnd);
            item.flags|=Center|Bold;
            item.width={64,SizeUnit::Pixels};
            item.background=0xffeeeaf4;
        }
    }
    if(tag=="progress"||tag=="meter"){
        result.block=item.inlineBlock=true;
        item.width={float(item.size)*(tag=="progress"?10.f:5.f),SizeUnit::Pixels};
        item.height={float(item.size),SizeUnit::Pixels};
        item.borderRadius=3;
    }
    if(tag=="textarea")item.whiteSpace=lower(attr(e,"wrap"))=="off"?WhiteSpaceMode::Pre:WhiteSpaceMode::PreWrap;
    if(tag=="body")std::fill_n(item.margin,4,8);
    const bool heading=tag.size()==2&&tag[0]=='h'&&tag[1]>='1'&&tag[1]<='6';
    if(heading){
        constexpr double scale[]={2,1.5,1.17,1,.83,.67};
        result.block=true;
        item.size=int(std::clamp(std::lround(parent.size*scale[tag[1]-'1']),6L,128L));
        item.flags|=Bold;
    }
    if(tag=="strong"||tag=="b")item.flags|=Bold;
    if(tag=="em"||tag=="i"||tag=="address"||tag=="cite"||tag=="dfn"||tag=="var"){
        item.flags|=Italic;
        item.fontStyle=FontStyle::Italic;
    }
    if(tag=="pre")item.whiteSpace=WhiteSpaceMode::Pre;
    if(tag=="code"||tag=="pre"||tag=="kbd"||tag=="samp"){
        item.fontList={};
        item.font=writer.put(L"Consolas");
    }
    if(tag=="u"||tag=="ins")item.flags|=Underline;
    if(tag=="del"||tag=="s")item.strikeThrough=true;
    if(tag=="abbr"&&lxb_dom_element_has_attribute(e,bytes("title"),5)){
        item.flags|=Underline;
        item.decorationStyle=DecorationStyle::Dotted;
    }
    if(tag=="mark"){item.background=0xffffff00;item.color=0xff000000;}
    if(tag=="small"||tag=="sub"||tag=="sup"){
        item.size=std::max(6,int(std::lround(parent.size/1.2)));
        if(tag=="sub")item.inlineAlign=InlineAlign::Sub;
        if(tag=="sup")item.inlineAlign=InlineAlign::Super;
    }
    if(tag=="a"&&lxb_dom_element_has_attribute(e,bytes("href"),4)){item.color=0xff255ec4;item.flags|=Underline;}
    if(tag=="hr"){item.border=1;item.borderColor=0xffbbbbbb;}
    auto rules=orderedDeclarations(writer,e);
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
    auto computedCalc=[&](Name value,int em)->std::optional<float>{
        if(!value.starts_with("calc("))return {};
        auto length=calculatedLength(value,em);
        if(!length)return {};
        return float(length->value+(length->percent*em+length->vw*writer.viewport.width+
            length->vh*writer.viewport.height)*.01);
    };
    const bool root=lxb_dom_interface_node(e)->parent&&
        lxb_dom_interface_node(e)->parent->type==LXB_DOM_NODE_TYPE_DOCUMENT;
    if(!root&&writer.rootFontPx!=16)
        for(auto& rule:rules)resolveRootLengths(rule.value,writer.rootFontPx);
    for(auto& rule:rules)if(rule.name=="font-size")
        applyTypographyProperty(writer,item,parent,"font-size",lower(trim(rule.value)));
    // Resolve UA em margins after font sizing, before author box declarations.
    const bool list=tag=="ul"||tag=="ol"||tag=="menu";
    if(heading||list||tag=="p"||tag=="pre"||tag=="blockquote"||tag=="figure"||tag=="dl"){
        constexpr float spacing[]={.67f,.83f,1.f,1.33f,1.67f,2.33f};
        float em=heading?spacing[tag[1]-'1']:1.f;
        if(list)for(auto ancestor=lxb_dom_interface_node(e)->parent;ancestor;ancestor=ancestor->parent){
            if(ancestor->local_name==LXB_TAG_OL||ancestor->local_name==LXB_TAG_UL||ancestor->local_name==LXB_TAG_MENU){
                em=0;
                break;
            }
        }
        item.margin[0]=item.margin[2]=BoxLength{em*item.size,SizeUnit::Pixels};
    }
    if(tag=="blockquote"||tag=="figure")item.margin[1]=item.margin[3]=40;
    if(tag=="dd")item.margin[item.flags&Rtl?1:3]=40;
    if(root){
        writer.rootFontPx=item.size;
        for(auto& rule:rules)if(rule.name!="font-size")resolveRootLengths(rule.value,item.size);
    }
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
            constexpr unsigned tableRoles=Table|TableRow|TableCell;
            if(value=="table"||value=="inline-table"||value=="table-row"||value=="table-cell"||value=="table-row-group"||
               value=="block"||value=="inline"||value=="inline-block"||value=="contents"||value=="list-item"||
               value=="flex"||value=="inline-flex"||value=="grid"||value=="inline-grid"||
               value=="initial"||value=="unset"||value=="inherit"){
                item.flags&=~tableRoles;
                if(value=="table"||value=="inline-table")item.flags|=Table;
                else if(value=="table-row")item.flags|=TableRow;
                else if(value=="table-cell")item.flags|=TableCell;
                else if(value=="inherit")item.flags|=parent.flags&tableRoles;
            }
            item.inlineBlock=(formBox&&value=="inline")||value=="inline-block"||value=="inline-table"||(value=="inherit"&&parent.inlineBlock);
            item.grid.container=value=="grid"||value=="inline-grid"||
                (value=="inherit"&&parent.grid.container);
            item.grid.inlineContainer=value=="inline-grid"||(value=="inherit"&&parent.grid.inlineContainer);
            item.flex.container=value=="flex"||value=="inline-flex"||
                (value=="inherit"&&parent.flex.container);
            item.flex.inlineContainer=value=="inline-flex"||(value=="inherit"&&parent.flex.inlineContainer);
            if(item.flex.container||item.grid.container){result.block=true;result.listItem=false;}
            else if(value=="none")result.hidden=true;
            else if(value=="list-item"){result.block=true;result.listItem=true;}
            else if(value=="inline"||item.inlineBlock){result.block=item.inlineBlock;result.listItem=false;}
            else if(value=="block"||(item.flags&tableRoles)||value=="table-row-group"){result.block=true;result.listItem=false;}
            else if(value!="contents")result.block=true;
        }else if(key=="visibility"){
            if(value=="visible"||value=="initial"||value=="revert")item.visible=true;
            else if(value=="hidden"||value=="collapse")item.visible=false;
            else if(value=="inherit"||value=="unset")item.visible=parent.visible;
        }else if(key=="cursor")applyCursor(item,parent,value);
        else if(key=="accent-color"){
            if(value=="inherit"||value=="unset"){
                item.accentMode=parent.accentMode;
                item.accentColor=parent.accentColor;
            }else if(value=="auto"||value=="initial"||value=="revert"){
                item.accentMode=AccentMode::Auto;
                item.accentColor=0;
            }else if(value=="currentcolor"){
                item.accentMode=AccentMode::CurrentColor;
                item.accentColor=0;
            }else{
                const auto accent=color(value,0,item.color);
                if(accent||color(value,1,item.color)==0){
                    item.accentMode=AccentMode::Color;
                    item.accentColor=accent;
                }
            }
        }
        else if(key=="user-select"||key=="-webkit-user-select"){
            if(value=="inherit")item.userSelect=parent.userSelect;
            else if(value=="auto"||value=="initial"||value=="unset"||value=="revert")item.userSelect=UserSelect::Auto;
            else if(value=="none")item.userSelect=UserSelect::None;
            else if(value=="text")item.userSelect=UserSelect::Text;
            else if(value=="all")item.userSelect=UserSelect::All;
        }
        else if(key=="pointer-events"){
            if(value=="none")item.pointerEvents=false;
            else if(value=="auto"||value=="initial"||value=="revert")item.pointerEvents=true;
            else if(value=="inherit"||value=="unset")item.pointerEvents=parent.pointerEvents;
        }else if(key=="opacity"){
            if(value=="inherit")item.opacity=parent.opacity;
            else if(value=="initial"||value=="unset"||value=="revert")item.opacity=1;
            else if(!value.empty()){
                float alpha=0;
                const bool percent=value.ends_with('%');
                const auto number=percent?value.substr(0,value.size()-1):value;
                auto [end,error]=std::from_chars(number.data(),number.data()+number.size(),alpha);
                if(error==std::errc{}&&end==number.data()+number.size()&&std::isfinite(alpha))
                    item.opacity=std::clamp(percent?alpha*.01f:alpha,0.f,1.f);
            }
        }else if(isGridProperty(key)){
            applyGridProperty(writer,item,parent,key,trim(rule.value));
        }else if(isPositionProperty(key)){
            applyPositionProperty(item,parent,key,value);
        }else if(isFlexProperty(key)){
            applyFlexProperty(item,parent,key,value);
        }else if(key=="background-image"){
            if(value=="none"){item.backgroundKind=BackgroundKind::Solid;item.backgroundImage={};}
            else if(value.starts_with("linear-gradient(")||value.starts_with("repeating-linear-gradient(")||
                    value.starts_with("radial-gradient(")){
                // Keep one gradient overlay and one bitmap without duplicating
                // the layout record. Commas inside stops do not split layers.
                Name raw=trim(rule.value);
                size_t split=Name::npos;
                unsigned depth=0;
                for(size_t i=0;i<raw.size();++i){
                    if(raw[i]=='(')++depth;
                    else if(raw[i]==')'&&depth)--depth;
                    else if(!depth&&raw[i]==','){split=i;break;}
                }
                if(split==Name::npos)gradient(raw,item,false,item.color);
                else if(auto ref=cssUrl(raw.substr(split+1))){
                    auto image=writer.putUrlReference(*ref,rule.group);
                    if(image.length&&gradient(raw.substr(0,split),item,false,item.color))
                        item.backgroundImage=image;
                }
            }
            else if(auto reference=cssUrl(rule.value)){
                auto image=writer.putUrlReference(*reference,rule.group);
                if(image.length){item.backgroundKind=BackgroundKind::Solid;item.backgroundImage=image;}
            }
        }
        else if(key=="background-attachment"){
            if(value=="inherit")item.backgroundAttachment=parent.backgroundAttachment;
            else if(value=="initial"||value=="unset"||value=="revert")item.backgroundAttachment=BackgroundAttachment::Scroll;
            else if(auto attachment=backgroundAttachmentValue(value))item.backgroundAttachment=*attachment;
        }
        else if(key=="background-origin"||key=="background-clip"){
            const bool origin=key=="background-origin";
            auto member=origin?&Item::backgroundOrigin:&Item::backgroundClip;
            if(value=="inherit")item.*member=parent.*member;
            else if(value=="initial"||value=="unset"||value=="revert")
                item.*member=origin?BackgroundBox::Padding:BackgroundBox::Border;
            else if(auto box=backgroundBoxValue(value))item.*member=*box;
        }
        else if(key=="background-repeat"){
            if(auto repeat=backgroundRepeatValue(value))item.backgroundRepeat=*repeat;
            else if(value=="inherit")item.backgroundRepeat=parent.backgroundRepeat;
            else if(value=="initial"||value=="unset"||value=="revert")item.backgroundRepeat=BackgroundRepeat::Both;
        }
        else if(key=="background-position"||key=="background-position-x"||key=="background-position-y"){
            auto axis=key=="background-position"?BackgroundAxis::Both:
                key=="background-position-x"?BackgroundAxis::X:BackgroundAxis::Y;
            BackgroundPosition position{0.f,0.f};
            if(value=="inherit"){
                position={parent.backgroundPositionX,parent.backgroundPositionY,parent.backgroundOffsetX,
                          parent.backgroundOffsetY,parent.backgroundFromRight,parent.backgroundFromBottom};
            }else if(value!="initial"&&value!="unset"&&value!="revert"){
                auto parsed=backgroundPosition(value,axis);
                if(!parsed)continue;
                position=*parsed;
            }
            if(axis!=BackgroundAxis::Y){
                item.backgroundPositionX=position.x;
                item.backgroundOffsetX=position.offsetX;
                item.backgroundFromRight=position.fromRight;
            }
            if(axis!=BackgroundAxis::X){
                item.backgroundPositionY=position.y;
                item.backgroundOffsetY=position.offsetY;
                item.backgroundFromBottom=position.fromBottom;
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
            item.backgroundOrigin=BackgroundBox::Padding;
            item.backgroundClip=BackgroundBox::Border;
            item.backgroundAttachment=BackgroundAttachment::Scroll;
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
            else if(value=="none")item.objectFit=ObjectFit::None;
            else if(value=="scale-down")item.objectFit=ObjectFit::ScaleDown;
            else if(value=="inherit")item.objectFit=parent.objectFit;
            else if(value=="revert")item.objectFit=tag=="video"?ObjectFit::Contain:ObjectFit::Fill;
            else if(value=="fill"||value=="initial"||value=="unset")item.objectFit=ObjectFit::Fill;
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
        else if(key=="font-weight")applyTypographyProperty(writer,item,parent,key,value);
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
        else if(key=="font-style")applyTypographyProperty(writer,item,parent,key,value);
        else if(key=="text-transform"){
            if(value=="inherit"||value=="unset")item.textTransform=parent.textTransform;
            else if(value=="initial"||value=="revert"||value=="none")item.textTransform=TextTransform::None;
            else if(value=="capitalize")item.textTransform=TextTransform::Capitalize;
            else if(value=="uppercase")item.textTransform=TextTransform::Uppercase;
            else if(value=="lowercase")item.textTransform=TextTransform::Lowercase;
        }
        else if(key=="font-family"){
            if(value=="inherit"||value=="unset"){
                item.font=parent.font;item.fontList=parent.fontList;
                continue;
            }
            if(value=="initial"||value=="revert"){
                item.font={};item.fontList={};
                continue;
            }
            item.fontList=writer.put(wide(Name(rule.value).substr(0,256)));
            auto name=trim(Name(rule.value).substr(0,rule.value.find(',')));
            if(name.size()>=2&&(name.front()=='"'||name.front()=='\'')){name.remove_prefix(1);name.remove_suffix(1);}
            if(name=="sans-serif")name="Segoe UI";
            if(name=="serif")name="Times New Roman";
            if(name=="monospace")name="Consolas";
            item.font=writer.put(wide(name.substr(0,80)));
        }else if(key=="letter-spacing"){
            applyTypographyProperty(writer,item,parent,key,value);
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
            }else if(auto height=computedCalc(value,item.size)){
                item.lineHeightKind=LineHeightKind::Length;
                item.lineHeight=std::clamp(*height,0.f,8192.f);
            }
        }else if(key=="text-decoration-color"){
            if(value=="inherit"){
                item.customDecorationColor=parent.customDecorationColor;
                item.decorationColor=parent.decorationColor;
            }else if(value=="initial"||value=="unset"||value=="revert"){
                item.customDecorationColor=false;
                item.decorationColor=0;
            }else{
                const auto ink=color(value,0,item.color);
                if(ink||color(value,1,item.color)==0){
                    item.customDecorationColor=true;
                    item.decorationColor=ink;
                }
            }
        }else if(key=="text-decoration-thickness"||key=="text-underline-offset"){
            const bool offset=key=="text-underline-offset";
            auto member=offset?&Item::underlineOffset:&Item::decorationThickness;
            if(value=="inherit"||(offset&&value=="unset"))item.*member=parent.*member;
            else if(value=="auto"||value=="initial"||value=="unset"||value=="revert"||
                    (!offset&&value=="from-font"))item.*member={};
            else if(auto length=boxLength(value,item.size,offset);length&&length->unit!=SizeUnit::Auto)
                item.*member=*length;
        }else if(key=="text-decoration-style"){
            if(value=="inherit")item.decorationStyle=parent.decorationStyle;
            else if(value=="initial"||value=="unset"||value=="revert")item.decorationStyle=DecorationStyle::Solid;
            else if(auto parsed=decorationStyleValue(value))item.decorationStyle=*parsed;
        }else if(key=="text-decoration"||key=="text-decoration-line"){
            applyTextDecoration(item,parent,value,key=="text-decoration");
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
        }else if(key=="word-break"){
            if(value=="inherit"||value=="unset")item.wordBreak=parent.wordBreak;
            else if(value=="normal"||value=="initial"||value=="revert")item.wordBreak=WordBreak::Normal;
            else if(value=="break-all")item.wordBreak=WordBreak::BreakAll;
            else if(value=="break-word")item.wordBreak=WordBreak::BreakWord;
        }
        else if(key=="overflow-wrap"||key=="word-wrap"){
            if(value=="inherit"||value=="unset")item.overflowWrap=parent.overflowWrap;
            else if(value=="normal"||value=="initial"||value=="revert")item.overflowWrap=OverflowWrap::Normal;
            else if(value=="anywhere")item.overflowWrap=OverflowWrap::Anywhere;
            else if(value=="break-word")item.overflowWrap=OverflowWrap::BreakWord;
        }
        else if(key=="tab-size"){
            if(value=="inherit"||value=="unset"){
                item.tabStopLength=parent.tabStopLength;
                item.tabSpaceCount=parent.tabSpaceCount;
            }else if(value=="initial"||value=="revert"){
                item.tabStopLength={};
                item.tabSpaceCount=8;
            }else{
                auto numeric=value;
                if(numeric.starts_with('+'))numeric.remove_prefix(1);
                if(numeric.empty())continue;
                float spaces=0;
                const auto [end,error]=std::from_chars(numeric.data(),numeric.data()+numeric.size(),spaces);
                if(error==std::errc{}&&end==numeric.data()+numeric.size()&&std::isfinite(spaces)&&spaces>=0){
                    item.tabStopLength={};
                    item.tabSpaceCount=std::min(spaces,1024.f);
                }else if(auto length=boxLength(value,item.size);length&&
                         length->unit!=SizeUnit::Auto&&length->unit!=SizeUnit::Percent&&length->percent==0){
                    item.tabStopLength=*length;
                    item.tabSpaceCount=0;
                }
            }
        }
        else if(key=="white-space"){
            if(value=="inherit"||value=="unset")item.whiteSpace=parent.whiteSpace;
            else if(value=="initial"||value=="revert")item.whiteSpace=WhiteSpaceMode::Normal;
            else if(auto mode=whiteSpaceValue(value))item.whiteSpace=*mode;
        }
        else if(key=="list-style-image"){
            if(value=="inherit"||value=="unset")item.listStyleImage=parent.listStyleImage;
            else if(value=="none"||value=="initial"||value=="revert")item.listStyleImage={};
            else if(auto url=cssUrl(rule.value))item.listStyleImage=writer.putUrlReference(*url,rule.group);
        }
        else if(key=="list-style-position"){
            if(value=="inherit"||value=="unset")item.listMarkerInside=parent.listMarkerInside;
            else if(value=="inside")item.listMarkerInside=true;
            else if(value=="outside"||value=="initial"||value=="revert")item.listMarkerInside=false;
        }
        else if(key=="list-style-type"||key=="list-style"){
            const bool shorthand=key=="list-style";
            if(value=="initial"||value=="revert"||value=="inherit"||value=="unset"){
                const bool inherit=value=="inherit"||value=="unset";
                item.listStyle=inherit?parent.listStyle:ListStyle::Disc;
                if(shorthand){
                    item.listMarkerInside=inherit&&parent.listMarkerInside;
                    item.listStyleImage=inherit?parent.listStyleImage:Span{};
                }
                continue;
            }
            ListStyle type=ListStyle::Disc;
            std::optional<Name> image;
            bool inside=false,hasType=false,hasPosition=false,hasImage=false,valid=true;
            while(!value.empty()){
                size_t split=0;
                int depth=0;
                for(;split<value.size();++split){
                    const char c=value[split];
                    if(c=='(')++depth;
                    else if(c==')')--depth;
                    else if(depth==0&&Name(" \t\r\n\f").find(c)!=Name::npos)break;
                }
                const auto token=value.substr(0,split);
                const auto raw=trim(rule.value).substr(size_t(value.data()-normalized.data()),split);
                if(auto url=shorthand?cssUrl(raw):std::optional<Name>{};url&&!hasImage){
                    image=url;
                    hasImage=true;
                }else if(shorthand&&!hasImage&&token=="none"&&hasType){
                    hasImage=true;
                }else if(shorthand&&!hasPosition&&(token=="inside"||token=="outside")){
                    inside=token=="inside";
                    hasPosition=true;
                }else if(auto parsed=listStyleValue(token);!hasType&&parsed){
                    type=*parsed;
                    hasType=true;
                }else{
                    valid=false;
                    break;
                }
                if(split==Name::npos)break;
                value=trim(value.substr(split));
            }
            if(valid&&(hasType||hasPosition||hasImage)){
                item.listStyle=type;
                if(shorthand){
                    item.listMarkerInside=inside;
                    item.listStyleImage=image?writer.putUrlReference(*image,rule.group):Span{};
                }
            }
        }
        else if(key=="vertical-align"){
            if(value=="inherit"){
                item.inlineAlign=parent.inlineAlign;
                item.inlineOffset=parent.inlineOffset;
            }else if(value=="baseline"||value=="initial"||value=="unset"||value=="revert")
                item.inlineAlign=InlineAlign::Baseline;
            else if(value=="top")item.inlineAlign=InlineAlign::Top;
            else if(value=="bottom")item.inlineAlign=InlineAlign::Bottom;
            else if(value=="middle")item.inlineAlign=InlineAlign::Middle;
            else if(value=="sub")item.inlineAlign=InlineAlign::Sub;
            else if(value=="super")item.inlineAlign=InlineAlign::Super;
            else if(auto offset=boxLength(value,item.size,true);offset&&offset->unit!=SizeUnit::Auto){
                item.inlineAlign=InlineAlign::Offset;
                item.inlineOffset=*offset;
            }
        }
        else if(key=="caption-side"||key=="empty-cells"){
            const bool caption=key=="caption-side";
            auto member=caption?&Item::captionBottom:&Item::hideEmptyCells;
            if(value=="inherit"||value=="unset")item.*member=parent.*member;
            else if(value==(caption?"bottom":"hide"))item.*member=true;
            else if(value==(caption?"top":"show")||value=="initial"||value=="revert")item.*member=false;
        }
        else if(key=="border-collapse"){
            if(value=="inherit"||value=="unset")item.collapseTableBorders=parent.collapseTableBorders;
            else if(value=="collapse")item.collapseTableBorders=true;
            else if(value=="separate"||value=="initial"||value=="revert")item.collapseTableBorders=false;
        }
        else if(key=="border-spacing"){
            if(value=="inherit"||value=="unset"){
                item.tableSpacingX=parent.tableSpacingX;
                item.tableSpacingY=parent.tableSpacingY;
            }else if(value=="initial"||value=="revert"){
                item.tableSpacingX=item.tableSpacingY=BoxLength{0};
            }else if(auto spacing=borderSpacingValue(value,item.size)){
                item.tableSpacingX=spacing->first;
                item.tableSpacingY=spacing->second;
            }
        }
        else if(key=="table-layout"){
            if(value=="inherit")item.fixedTableLayout=parent.fixedTableLayout;
            else if(value=="fixed")item.fixedTableLayout=true;
            else if(value=="auto"||value=="initial"||value=="unset"||value=="revert")item.fixedTableLayout=false;
        }
        else if(key=="box-sizing")flag(item,BorderBox,value=="border-box");
        else if(key=="aspect-ratio")applyAspectRatio(item,parent,value);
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
            else if(auto size=boxSizingLength(value,item.size))item.*member=*size;
        }
        else if(key=="margin"||key.starts_with("margin-"))sides(item,parent,key,value,true);
        else if(key=="padding"||key.starts_with("padding-"))sides(item,parent,key,value,false);
        else if(key=="border-radius")applyBorderRadius(item,parent,value);
        else if(key=="text-overflow"){
            if(value=="inherit")item.textOverflowEllipsis=parent.textOverflowEllipsis;
            else if(value=="ellipsis")item.textOverflowEllipsis=true;
            else if(value=="clip"||value=="initial"||value=="unset"||value=="revert")item.textOverflowEllipsis=false;
        }
        else if(key=="scroll-margin"||key=="scroll-margin-top"||key=="scroll-margin-block"||key=="scroll-margin-block-start"||
                key=="scroll-padding"||key=="scroll-padding-top"||key=="scroll-padding-block"||key=="scroll-padding-block-start")
            applyScrollSpacing(item,parent,key,value);
        else if(key=="scroll-behavior"){
            if(value=="inherit")item.smoothScroll=parent.smoothScroll;
            else if(value=="smooth")item.smoothScroll=true;
            else if(value=="auto"||value=="initial"||value=="unset"||value=="revert")item.smoothScroll=false;
        }
        else if(key=="scrollbar-color")applyScrollbarColor(item,parent,value);
        else if(key=="scrollbar-width"){
            if(value=="inherit")item.scrollbarWidth=parent.scrollbarWidth;
            else if(value=="thin")item.scrollbarWidth=ScrollbarWidth::Thin;
            else if(value=="none")item.scrollbarWidth=ScrollbarWidth::None;
            else if(value=="auto"||value=="initial"||value=="unset"||value=="revert")item.scrollbarWidth=ScrollbarWidth::Auto;
        }
        else if(key=="overscroll-behavior"||key=="overscroll-behavior-x"||key=="overscroll-behavior-y")
            applyOverscroll(item,parent,key,value);
        else if(key=="overflow"||key=="overflow-x"||key=="overflow-y")applyOverflow(item,parent,key,value);
        else if(key=="box-shadow"||key=="text-shadow")applyShadow(item,parent,value,key=="text-shadow");
        else if(key=="outline"||key=="outline-width"||key=="outline-style"||key=="outline-color"||key=="outline-offset")
            applyOutline(item,parent,key,value);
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
    if((tag=="progress"||tag=="meter")&&item.backgroundKind==BackgroundKind::Solid){
        auto number=[&](Name key,double fallback){
            auto raw=trim(attr(e,key));
            if(raw.empty())return fallback;
            double n=0;
            auto [end,error]=std::from_chars(raw.data(),raw.data()+raw.size(),n);
            return error==std::errc{}&&end==raw.data()+raw.size()&&std::isfinite(n)?n:fallback;
        };
        bool meter=tag=="meter";
        double lo=meter?number("min",0):0,hi=number("max",1);
        if(meter)hi=std::max(lo,hi);
        else if(hi<=0)hi=1;
        double value=std::clamp(number("value",0),lo,hi);
        auto scale=std::max({1.,std::abs(lo),std::abs(hi)});
        double span=hi/scale-lo/scale;
        float ratio=span>0?float((value/scale-lo/scale)/span):0.f;
        unsigned fill=item.controlAccent(0xff176bd1);
        if(meter){
            double low=std::clamp(number("low",lo),lo,hi);
            double high=std::clamp(number("high",hi),low,hi);
            double optimum=std::clamp(number("optimum",lo*.5+hi*.5),lo,hi);
            auto band=[&](double n){return n<low?-1:n>high?1:0;};
            int distance=std::abs(band(value)-band(optimum));
            fill=distance==0?0xff178341:distance==1?0xffcd8500:0xffbd2525;
        }
        unsigned track=item.background?item.background:0xffe6e8ed;
        item.backgroundKind=BackgroundKind::LinearGradient;
        item.gradientAngle=item.flags&Rtl?270.f:90.f;
        if(!meter&&!lxb_dom_element_has_attribute(e,bytes("value"),5)){
            item.gradientStopCount=6;
            item.gradientPositions={0,.35f,.35f,.65f,.65f,1};
            item.gradientColors={track,track,fill,fill,track,track};
        }else{
            item.gradientStopCount=4;
            item.gradientPositions={0,ratio,ratio,1};
            item.gradientColors={fill,fill,track,track};
        }
    }
    if(tag=="iframe"||embeddedObject)resolveFrameDefaults(item.width,item.height,item.aspectRatio);
    auto resolveOverflow=[](OverflowMode axis,OverflowMode other){
        if(other<OverflowMode::Hidden)return axis;
        if(axis==OverflowMode::Visible)return OverflowMode::Auto;
        if(axis==OverflowMode::Clip)return OverflowMode::Hidden;
        return axis;
    };
    const auto overflowX=item.overflowX,overflowY=item.overflowY;
    item.overflowX=resolveOverflow(overflowX,overflowY);
    item.overflowY=resolveOverflow(overflowY,overflowX);
    return result;
}
} // namespace web::markup
