#pragma once
#include "document.h"
#include <string_view>

namespace web {
inline bool temporal(TextType type){
    return type>=TextType::Date&&type<=TextType::LocalDateTime;
}

// Calendar arithmetic is independent of the Windows locale, time zone and DST.
// Units follow HTML step values: months, weeks, days or milliseconds.
inline bool temporalValue(TextType type,std::wstring_view raw,double& number,std::wstring* normalized=nullptr){
    auto s=raw;
    auto take=[&](wchar_t c){
        if(s.empty()||s.front()!=c)return false;
        s.remove_prefix(1);
        return true;
    };
    auto digit=[](wchar_t c){return c>=L'0'&&c<=L'9';};
    auto pair=[&](int& n){
        if(s.size()<2||!digit(s[0])||!digit(s[1]))return false;
        n=(s[0]-L'0')*10+s[1]-L'0';
        s.remove_prefix(2);
        return true;
    };
    long long days=0;
    std::wstring_view date;
    if(type!=TextType::Time){
        long long year=0;
        while(!s.empty()&&digit(s.front())){
            year=year*10+s.front()-L'0';
            if(year>999999)return false;
            s.remove_prefix(1);
        }
        if(!year||raw.size()-s.size()<4||!take(L'-'))return false;
        auto y=year-1;
        days=365*y+y/4-y/100+y/400-719162;
        bool leap=year%4==0&&(year%100!=0||year%400==0);
        int month=0,day=0;
        if(type==TextType::Week){
            int week=0;
            if(!take(L'W')||!pair(week)||!s.empty())return false;
            // Week 1 contains January 4. Monday of 1970-W01 is day -3.
            int jan1=int((days+719162)%7);
            if(week<1||week>52+(jan1==3||(jan1==2&&leap)))return false;
            number=(days+3-(jan1+3)%7+3)/7+week-1;
        }else{
            if(!pair(month)||month<1||month>12)return false;
            if(type==TextType::Month){
                if(!s.empty())return false;
                number=(year-1970)*12+month-1;
            }else{
                constexpr int starts[]={0,31,59,90,120,151,181,212,243,273,304,334,365};
                if(!take(L'-')||!pair(day)||day<1||
                   day>starts[month]-starts[month-1]+(month==2&&leap))return false;
                days+=starts[month-1]+(month>2&&leap)+day-1;
                number=double(days);
                date=raw.substr(0,raw.size()-s.size());
            }
        }
        if(type!=TextType::LocalDateTime){
            if(!s.empty())return false;
            if(normalized)*normalized=raw;
            return true;
        }
        if(!take(L'T')&&!take(L' '))return false;
    }
    auto time=s;
    int h=0,m=0,sec=0,ms=0;
    if(!pair(h)||h>23||!take(L':')||!pair(m)||m>59)return false;
    if(take(L':')){
        if(!pair(sec)||sec>59)return false;
        if(take(L'.')){
            if(s.empty()||s.size()>3)return false;
            int scale=100;
            for(auto c:s){
                if(!digit(c))return false;
                ms+=(c-L'0')*scale;
                scale/=10;
            }
            s={};
        }
    }
    if(!s.empty())return false;
    number=double((days*86400+h*3600+m*60+sec)*1000+ms);
    if(normalized){
        if(type==TextType::Time)*normalized=raw;
        else{
            if(!sec&&!ms)time=time.substr(0,5);
            else if(!ms)time=time.substr(0,8);
            else while(time.back()==L'0')time.remove_suffix(1);
            *normalized=std::wstring(date)+L"T"+std::wstring(time);
        }
    }
    return true;
}
}
