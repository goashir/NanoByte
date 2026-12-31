#include "markup.h"
#include "css_values.h"
#include <algorithm>
#include <charconv>
#include <cmath>

namespace web::markup {
namespace {
std::optional<double> positiveNumber(Name raw){
    raw=trim(raw);
    if(raw.empty())return {};
    double value=0;
    const auto [end,error]=std::from_chars(raw.data(),raw.data()+raw.size(),value);
    if(error!=std::errc{}||end!=raw.data()+raw.size()||!std::isfinite(value)||value<0)return {};
    return value;
}

// This is the script-free desktop document environment. Browser chrome
// colors and the isolated script fixture do not alter site preferences.
std::optional<Name> keywordFeature(Name key){
    if(key=="hover"||key=="any-hover")return "hover";
    if(key=="pointer"||key=="any-pointer")return "fine";
    if(key=="scripting")return "none";
    if(key=="prefers-color-scheme")return "light";
    if(key=="prefers-reduced-motion"||key=="prefers-contrast")return "no-preference";
    if(key=="display-mode")return "browser";
    if(key=="update")return "fast";
    if(key=="overflow-block"||key=="overflow-inline")return "scroll";
    return {};
}

std::optional<double> feature(Name key,MediaViewport viewport){
    if(key=="width")return viewport.width;
    if(key=="height")return viewport.height;
    if(key=="aspect-ratio")return viewport.width/std::max(1.,viewport.height);
    if(key=="resolution")return viewport.density;
    if(key=="color")return 8.;
    return {};
}

std::optional<double> featureValue(Name key,Name value,MediaViewport viewport){
    value=trim(value);
    if(key=="aspect-ratio"){
        const auto slash=value.find('/');
        auto numerator=positiveNumber(value.substr(0,slash));
        auto denominator=slash==value.npos?std::optional<double>(1):positiveNumber(value.substr(slash+1));
        return numerator&&denominator&&*denominator>0?std::optional<double>(*numerator / *denominator):std::nullopt;
    }
    if(key=="resolution"){
        if(value.ends_with("x")&&!value.ends_with("dppx"))return positiveNumber(value.substr(0,value.size()-1));
        if(value.ends_with("dppx"))return positiveNumber(value.substr(0,value.size()-4));
        if(value.ends_with("dpi")){auto n=positiveNumber(value.substr(0,value.size()-3));if(n)return *n/96.;}
        if(value.ends_with("dpcm")){auto n=positiveNumber(value.substr(0,value.size()-4));if(n)return *n*2.54/96.;}
        return {};
    }
    if(key=="color")return positiveNumber(value);
    auto length=boxLength(value,16);
    if(!length||length->unit==SizeUnit::Auto||length->unit==SizeUnit::Percent)return {};
    if(length->unit==SizeUnit::ViewWidth)return length->value*viewport.width*.01;
    if(length->unit==SizeUnit::ViewHeight)return length->value*viewport.height*.01;
    if(length->unit==SizeUnit::Calculated){
        if(length->percent)return {};
        return length->value+(length->vw*viewport.width+length->vh*viewport.height)*.01;
    }
    return length->value;
}

bool compare(double a,Name op,double b){
    if(op=="<")return a<b;
    if(op=="<=")return a<=b;
    if(op==">")return a>b;
    if(op==">=")return a>=b;
    return std::abs(a-b)<1e-6;
}
bool space(char c){return c==' '||c=='\t'||c=='\r'||c=='\n'||c=='\f';}
size_t boundary(Name raw,Name word,bool punctuation=false){
    unsigned depth=0;
    for(size_t i=0;i<raw.size();++i){
        if(raw[i]=='('){++depth;continue;}
        if(raw[i]==')'){if(!depth)return raw.npos;--depth;continue;}
        if(!depth&&raw.substr(i).starts_with(word)&&(punctuation||
           ((i==0||space(raw[i-1])||raw[i-1]==')')&&
            (i+word.size()==raw.size()||space(raw[i+word.size()])||raw[i+word.size()]=='('))))return i;
    }
    return raw.npos;
}

std::optional<bool> condition(Name raw,MediaViewport viewport,unsigned depth){
    if(depth>24)return {};
    raw=trim(raw);
    if(raw.empty())return {};
    for(auto word:{Name("or"),Name("and")}){
        auto split=boundary(raw,word);
        if(split==raw.npos)continue;
        auto left=condition(raw.substr(0,split),viewport,depth+1);
        auto right=condition(raw.substr(split+word.size()),viewport,depth+1);
        // An unknown feature must not suppress a matching OR alternative.
        if(word=="or"&&(left==true||right==true))return true;
        if(word=="and"&&(left==false||right==false))return false;
        if(!left||!right)return {};
        return *left;
    }
    if(raw.starts_with("not ")||raw.starts_with("not(")){
        auto value=condition(raw.substr(3),viewport,depth+1);
        return value?std::optional<bool>(!*value):std::nullopt;
    }
    if(raw.starts_with("only "))return condition(raw.substr(5),viewport,depth+1);
    if(raw=="screen"||raw=="all")return true;
    if(raw=="print"||raw=="speech")return false;
    if(!raw.starts_with('(')||!raw.ends_with(')'))return {};
    raw=trim(raw.substr(1,raw.size()-2));
    if(raw.starts_with('(')||raw.starts_with("not "))return condition(raw,viewport,depth+1);
    if(auto colon=boundary(raw,":",true);colon!=raw.npos){
        auto key=trim(raw.substr(0,colon)),value=trim(raw.substr(colon+1));
        if(auto actual=keywordFeature(key))return value==*actual;
        if(key=="orientation"){
            if(value=="portrait")return viewport.height>=viewport.width;
            if(value=="landscape")return viewport.width>viewport.height;
            return {};
        }
        Name comparison="=";
        if(key.starts_with("min-")){key.remove_prefix(4);comparison=">=";}
        else if(key.starts_with("max-")){key.remove_prefix(4);comparison="<=";}
        auto actual=feature(key,viewport),expected=featureValue(key,value,viewport);
        if(!actual||!expected)return {};
        return compare(*actual,comparison,*expected);
    }
    std::array<Name,3> terms{};
    std::array<Name,2> operators{};
    size_t count=0,first=0,nesting=0;
    for(size_t i=0;i<raw.size();++i){
        const char c=raw[i];
        if(c=='('){++nesting;continue;}
        if(c==')'){if(!nesting)return {};--nesting;continue;}
        if(nesting||(c!='<'&&c!='>'&&c!='='))continue;
        if(count==2)return {};
        terms[count]=trim(raw.substr(first,i-first));
        size_t digits=i+1<raw.size()&&raw[i+1]=='='&&c!='='?2:1;
        operators[count++]=raw.substr(i,digits);
        i+=digits-1;
        first=i+1;
    }
    if(nesting)return {};
    terms[count]=trim(raw.substr(first));
    if(!count){
        if(auto actual=keywordFeature(terms[0]))return *actual!="none"&&*actual!="no-preference";
        auto actual=feature(terms[0],viewport);
        return actual?std::optional<bool>(*actual!=0):std::nullopt;
    }
    size_t featureIndex=3;
    std::array<double,3> values{};
    for(size_t i=0;i<=count;++i)if(auto value=feature(terms[i],viewport)){
        if(featureIndex!=3)return {};
        featureIndex=i;
        values[i]=*value;
    }
    if(featureIndex==3||(count==2&&featureIndex!=1))return {};
    if(count==2&&(operators[0].front()!=operators[1].front()||operators[0]=="="||operators[1]=="="))return {};
    for(size_t i=0;i<=count;++i)if(i!=featureIndex){
        auto value=featureValue(terms[featureIndex],terms[i],viewport);
        if(!value)return {};
        values[i]=*value;
    }
    for(size_t i=0;i<count;++i)if(!compare(values[i],operators[i],values[i+1]))return false;
    return true;
}
}

bool matchesMedia(Name raw,MediaViewport viewport){
    if(trim(raw).empty())return true;
    if(raw.size()>4096)return false;
    auto normalized=lower(raw);
    // Comments are whitespace in a media query.
    for(size_t at=normalized.find("/*");at!=normalized.npos;at=normalized.find("/*",at+1)){
        const auto end=normalized.find("*/",at+2);
        if(end==normalized.npos)return false;
        normalized.replace(at,end+2-at," ");
    }
    raw=normalized;
    for(unsigned query=0;!raw.empty()&&query<64;++query){
        auto comma=boundary(raw,",",true);
        auto part=trim(raw.substr(0,comma));
        const bool negateType=part.starts_with("not ")&&!trim(part.substr(4)).starts_with('(');
        if(negateType)part=trim(part.substr(4));
        if(auto result=condition(part,viewport,0);result&&(*result!=negateType))return true;
        if(comma==raw.npos)break;
        raw.remove_prefix(comma+1);
    }
    return false;
}
} // namespace web::markup
