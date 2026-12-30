#include "css_values.h"
#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>

namespace web::markup {
namespace {
struct Value {
    // A scalar uses only component zero. Lengths retain px, %, vw and vh.
    std::array<double,4> parts{};
    bool length=false;
};
class Expression {
    Name rest;
    int em;
    unsigned budget=96;
    bool take(char token){
        rest=trim(rest);
        if(!rest.starts_with(token))return false;
        rest.remove_prefix(1);
        return true;
    }
    std::optional<Value> atom(unsigned depth){
        if(depth>16||!budget)return {};
        --budget;
        rest=trim(rest);
        if(rest.starts_with("calc("))rest.remove_prefix(4);
        if(take('(')){
            auto result=sum(depth+1);
            return result&&take(')')?result:std::nullopt;
        }
        bool positive=rest.starts_with('+');
        if(positive)rest.remove_prefix(1);
        if(rest.empty()||(positive&&rest.starts_with('-')))return {};
        double n=0;
        auto [end,error]=std::from_chars(rest.data(),rest.data()+rest.size(),n);
        if(error!=std::errc{}||!std::isfinite(n)||std::abs(n)>1e9)return {};
        rest.remove_prefix(size_t(end-rest.data()));
        Value result;
        size_t component=0;
        size_t chars=0;
        if(rest.starts_with("px"))chars=2;
        else if(rest.starts_with("rem")){chars=3;n*=16;}
        else if(rest.starts_with("em")){chars=2;n*=em;}
        else if(rest.starts_with("pt")){chars=2;n*=4./3;}
        else if(rest.starts_with('%')){chars=1;component=1;}
        else if(rest.starts_with("vw")){chars=2;component=2;}
        else if(rest.starts_with("vh")){chars=2;component=3;}
        rest.remove_prefix(chars);
        result.length=chars!=0;
        result.parts[component]=n;
        return result;
    }
    std::optional<Value> product(unsigned depth){
        auto result=atom(depth);
        while(result){
            rest=trim(rest);
            if(rest.empty()||(rest.front()!='*'&&rest.front()!='/'))break;
            const char op=rest.front();
            rest.remove_prefix(1);
            auto right=atom(depth);
            if(!right)return {};
            if(op=='/'){
                if(right->length||right->parts[0]==0)return {};
                for(auto& value:result->parts)value/=right->parts[0];
            }else{
                if(result->length&&right->length)return {};
                if(right->length)std::swap(result,right);
                for(auto& value:result->parts)value*=right->parts[0];
            }
        }
        return result;
    }
    std::optional<Value> sum(unsigned depth){
        auto result=product(depth);
        while(result){
            rest=trim(rest);
            if(rest.empty()||(rest.front()!='+'&&rest.front()!='-'))break;
            const double sign=rest.front()=='+'?1:-1;
            rest.remove_prefix(1);
            auto right=product(depth);
            if(!right||right->length!=result->length)return {};
            for(size_t i=0;i<result->parts.size();++i)result->parts[i]+=sign*right->parts[i];
        }
        return result;
    }
public:
    Expression(Name source,int fontSize):rest(source),em(fontSize){}
    std::optional<BoxLength> parse(){
        auto value=sum(0);
        if(!value||!value->length||!trim(rest).empty())return {};
        for(auto& part:value->parts){
            if(!std::isfinite(part))return {};
            part=std::clamp(part,-8192.,8192.);
        }
        BoxLength length{float(value->parts[0]),SizeUnit::Calculated};
        length.percent=float(value->parts[1]);
        length.vw=float(value->parts[2]);
        length.vh=float(value->parts[3]);
        return length;
    }
};
}

std::optional<BoxLength> calculatedLength(Name raw,int em){return Expression(raw,em).parse();}
} // namespace web::markup
