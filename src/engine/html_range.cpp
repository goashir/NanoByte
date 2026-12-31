#include "html_input.h"
#include <limits>

namespace web {
namespace {
bool number(std::wstring_view raw,double& result){
    if(raw.empty())return false;
    std::string ascii;
    ascii.reserve(raw.size());
    for(auto ch:raw){
        if(ch>127)return false;
        ascii+=char(ch);
    }
    return htmlNumber(ascii,result);
}

double snap(const RangeState& state,double requested,double base){
    double value=std::clamp(requested,state.minimum,state.maximum);
    if(state.anyStep||state.minimum==state.maximum)return value;
    const long double step=state.step;
    const long double position=(static_cast<long double>(value)-base)/step;
    if(!std::isfinite(position))return value;
    // Decimal half steps can land just below the midpoint in binary.
    const auto tolerance=std::min(.001L,4*std::numeric_limits<double>::epsilon()*
        std::max(1.L,std::abs(position)));
    auto index=std::floor(position+.5L+tolerance);
    auto candidate=[&]{
        double n=double(std::fma(index,step,static_cast<long double>(base)));
        // Remove one-ulp drift from decimal steps such as 3 * 0.1.
        if(index==0||!std::isfinite(n))return n;
        char digits[48];
        auto out=std::to_chars(digits,digits+sizeof(digits),n,std::chars_format::general,15);
        double rounded;
        if(out.ec==std::errc{}&&htmlNumber({digits,size_t(out.ptr-digits)},rounded)&&
           std::abs(n-rounded)<=std::abs(n)*std::numeric_limits<double>::epsilon()&&
           std::abs(n-rounded)<step/2)return rounded;
        return n;
    };
    double nearest=candidate();
    if(nearest>state.maximum){--index;nearest=candidate();}
    else if(nearest<state.minimum){++index;nearest=candidate();}
    if(nearest<state.minimum||nearest>state.maximum)return value;
    return nearest;
}

RangeState parameters(const Document& doc,const Item& item,double& base){
    RangeState state;
    double initial=0,parsed=0;
    const bool hasMin=number(doc.read(item.minValue),parsed);
    if(hasMin)state.minimum=parsed;
    if(number(doc.read(item.maxValue),parsed))state.maximum=parsed;
    state.maximum=std::max(state.minimum,state.maximum);
    const bool hasValue=(item.flags&HasValue)&&number(doc.read(item.value),initial);
    base=hasMin?state.minimum:hasValue?initial:0;
    auto step=doc.read(item.stepValue);
    state.anyStep=step.size()==3&&(step[0]=='a'||step[0]=='A')&&
        (step[1]=='n'||step[1]=='N')&&(step[2]=='y'||step[2]=='Y');
    if(state.anyStep){
        double increment=state.maximum/100-state.minimum/100;
        if(increment>0)state.step=increment;
    }else if(number(step,parsed)&&parsed>0)state.step=parsed;
    double current=hasValue?initial:std::lerp(state.minimum,state.maximum,.5);
    if(auto it=doc.formValues.find(item.domNodeId);it!=doc.formValues.end()&&number(it->second,parsed))
        current=parsed;
    state.value=snap(state,current,base);
    return state;
}
}

std::wstring rangeNumberText(double value){
    if(value==0)return L"0";
    char buffer[64];
    auto result=std::to_chars(buffer,buffer+sizeof(buffer),value,std::chars_format::general);
    if(result.ec!=std::errc{})return L"0";
    return std::wstring(buffer,result.ptr);
}

RangeState rangeState(const Document& doc,const Item& item){
    double base;
    return parameters(doc,item,base);
}

bool setRangeValue(Document& doc,const Item& item,double value){
    if(!std::isfinite(value))return false;
    double base;
    const auto state=parameters(doc,item,base);
    const auto next=snap(state,value,base);
    if(next==state.value)return false;
    doc.formValues[item.domNodeId]=rangeNumberText(next);
    return true;
}
}
