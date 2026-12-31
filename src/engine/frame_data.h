#pragma once
#include "markup.h"
#include <windows.h>
#include <wincrypt.h>

namespace web::markup {
// Decode only self-contained UTF-8 HTML. Do not send unknown frame URLs
// through the image or stylesheet fetchers.
inline std::string frameData(Name url,size_t remaining){
    url=trim(url);
    if(url.size()<15||lower(url.substr(0,5))!="data:")return {};
    url=url.substr(0,url.find('#'));
    auto comma=url.find(',');
    if(comma==Name::npos||comma>256)return {};
    auto header=lower(url.substr(5,comma-5));
    Name mime=trim(header);
    bool encoded=mime.ends_with(";base64");
    if(encoded)mime=trim(mime.substr(0,mime.size()-7));
    auto semi=mime.find(';');
    if(trim(mime.substr(0,semi))!="text/html")return {};
    if(semi!=Name::npos){
        auto parameter=trim(mime.substr(semi+1));
        if(parameter!="charset=utf-8"&&parameter!="charset=utf8")return {};
    }
    auto payload=url.substr(comma+1);
    const auto limit=encoded?4*((remaining+2)/3):remaining;
    if(payload.empty()||payload.size()>limit*3)return {};
    auto hex=[](char c){
        if(c>='0'&&c<='9')return c-'0';
        if(c>='A'&&c<='F')return c-'A'+10;
        if(c>='a'&&c<='f')return c-'a'+10;
        return -1;
    };
    std::string raw;
    raw.reserve(std::min(payload.size(),limit));
    for(size_t i=0;i<payload.size();++i){
        char c=payload[i];
        if(c=='\r'||c=='\n'||c=='\t')continue;
        if(c=='%'&&i+2<payload.size()){
            int a=hex(payload[i+1]),b=hex(payload[i+2]);
            if(a>=0&&b>=0){c=char(a*16+b);i+=2;}
        }
        if(encoded&&(c==' '||c=='\r'||c=='\n'||c=='\t'||c=='\f'))continue;
        if(raw.size()==limit)return {};
        raw+=c;
    }
    if(encoded){
        constexpr Name alphabet="ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
        auto padding=raw.find('=');
        if(padding!=Name::npos){
            if(raw.size()%4||raw.size()-padding>2||raw.find_first_not_of('=',padding)!=Name::npos)return {};
            raw.resize(padding);
        }
        if(raw.size()%4==1||raw.find_first_not_of(alphabet)!=Name::npos)return {};
        while(raw.size()%4)raw+='=';
        DWORD size=DWORD(raw.size()/4*3);
        std::string decoded(size,0);
        if(raw.empty()||!CryptStringToBinaryA(raw.data(),DWORD(raw.size()),CRYPT_STRING_BASE64,
            reinterpret_cast<BYTE*>(decoded.data()),&size,nullptr,nullptr)||size>remaining)return {};
        decoded.resize(size);
        raw=std::move(decoded);
    }
    if(raw.empty()||!MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,raw.data(),int(raw.size()),nullptr,0))return {};
    return raw;
}
}
