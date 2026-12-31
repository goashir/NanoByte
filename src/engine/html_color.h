#pragma once
#include <string>
#include <string_view>

namespace web {
// Legacy HTML simple colors are opaque, six-digit sRGB values.
inline unsigned simpleColor(std::wstring_view raw){
    if(raw.size()!=7||raw[0]!=L'#')return 0;
    unsigned rgb=0;
    for(wchar_t c:raw.substr(1)){
        rgb<<=4;
        if(c>=L'0'&&c<=L'9')rgb+=c-L'0';
        else if(c>=L'a'&&c<=L'f')rgb+=c-L'a'+10;
        else if(c>=L'A'&&c<=L'F')rgb+=c-L'A'+10;
        else return 0;
    }
    return rgb;
}
inline std::wstring colorValue(unsigned rgb){
    std::wstring value=L"#000000";
    for(int i=6;i>0;--i,rgb>>=4)value[i]=L"0123456789abcdef"[rgb&15];
    return value;
}
}
