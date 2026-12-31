#pragma once
#include "markup.h"
#include <lexbor/url/url.h>

namespace web::markup {
// The parser arena owns both the document origin and any resolved base.
struct Urls {
    std::string source;
    lxb_url_parser_t parser{};
    lxb_url_t *base=nullptr,*origin=nullptr;
    explicit Urls(Name url):source(url){
        if(lxb_url_parser_init(&parser,nullptr)!=LXB_STATUS_OK)throw std::bad_alloc();
        origin=base=lxb_url_parse(&parser,nullptr,bytes(source),source.size());
    }
    Urls(const Urls&)=delete;
    Urls& operator=(const Urls&)=delete;
    ~Urls(){lxb_url_parser_memory_destroy(&parser);lxb_url_parser_destroy(&parser,false);}
    lxb_url_t* resolve(Name ref,lxb_url_t* from){
        if(!from||ref.empty()||ref.size()>4096)return nullptr;
        lxb_url_parser_clean(&parser);
        return lxb_url_parse(&parser,from,bytes(ref),ref.size());
    }
    void setBase(Name href){
        if(auto resolved=resolve(href,origin)){
            if(resolved->scheme.type==LXB_URL_SCHEMEL_TYPE_HTTP||resolved->scheme.type==LXB_URL_SCHEMEL_TYPE_HTTPS)
                base=resolved;
        }
    }
    std::wstring target(Name ref,bool root=false,bool emptyHref=false){
        auto url=ref.empty()&&emptyHref?base:resolve(ref,root?origin:base);
        if(!url)return {};
        std::string result;
        auto append=[](const lxb_char_t* p,size_t n,void* context)->lxb_status_t{
            static_cast<std::string*>(context)->append(str(p,n));
            return LXB_STATUS_OK;
        };
        lxb_url_serialize(url,append,&result,ref.empty()&&emptyHref);
        if(result.size()>4096||(!result.starts_with("https://")&&!result.starts_with("http://")))return {};
        return wide(result);
    }
};

inline bool relContains(Element* e,Name name){
    auto rel=lower(attr(e,"rel"));
    Name remaining=rel;
    while(!remaining.empty()){
        auto pos=remaining.find_first_of(" \r\n\t\f");
        if(remaining.substr(0,pos)==name)return true;
        if(pos==remaining.npos)break;
        remaining.remove_prefix(pos+1);
    }
    return false;
}
} // namespace web::markup
