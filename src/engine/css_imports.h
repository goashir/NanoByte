#pragma once
#include "markup.h"
#include <lexbor/css/syntax/tokenizer.h>

namespace web::markup {
// Only leading imports are valid. Lexbor decodes escapes inside URL and
// string tokens, so comments and quoted semicolons cannot create requests.
template<class Emit> void leadingImports(Name source,Emit emit){
    if(source.find('@')==Name::npos)return;
    std::unique_ptr<lxb_css_syntax_tokenizer_t,decltype(&lxb_css_syntax_tokenizer_destroy)>
        holder(lxb_css_syntax_tokenizer_create(),lxb_css_syntax_tokenizer_destroy);
    auto lexer=holder.get();
    if(!lexer||lxb_css_syntax_tokenizer_init(lexer))return;
    lxb_css_syntax_tokenizer_buffer_set(lexer,bytes(source),source.size());
    auto next=[&](){return lxb_css_syntax_token_wo_ws(lexer);};
    auto advance=[&](){lxb_css_syntax_token_consume(lexer);return next();};
    auto value=[](auto token){
        auto data=lxb_css_syntax_token_string(token);
        return str(data->data,data->length);
    };
    auto t=next();
    if(t&&t->type==LXB_CSS_SYNTAX_TOKEN_AT_KEYWORD&&lower(value(t))=="charset"){
        t=advance();
        if(!t||t->type!=LXB_CSS_SYNTAX_TOKEN_STRING)return;
        t=advance();
        if(!t||t->type!=LXB_CSS_SYNTAX_TOKEN_SEMICOLON)return;
        t=advance();
    }
    for(;t&&t->type==LXB_CSS_SYNTAX_TOKEN_AT_KEYWORD;t=advance()){
        if(lower(value(t))!="import")break;
        t=advance();
        if(!t)return;
        bool function=t->type==LXB_CSS_SYNTAX_TOKEN_FUNCTION&&lower(value(t))=="url";
        if(function)t=advance();
        if(!t||(t->type!=LXB_CSS_SYNTAX_TOKEN_STRING&&
           (function||t->type!=LXB_CSS_SYNTAX_TOKEN_URL)))return;
        if(value(t).size()>4096)return;
        std::string ref(value(t));
        t=advance();
        if(function){
            if(!t||t->type!=LXB_CSS_SYNTAX_TOKEN_R_PARENTHESIS)return;
            t=advance();
        }
        if(!t)return;
        auto start=lxb_css_syntax_token_base(t)->begin;
        while(t&&t->type!=LXB_CSS_SYNTAX_TOKEN_SEMICOLON&&t->type!=LXB_CSS_SYNTAX_TOKEN__EOF){
            if(t->type==LXB_CSS_SYNTAX_TOKEN_LC_BRACKET||t->type==LXB_CSS_SYNTAX_TOKEN_RC_BRACKET)return;
            t=advance();
        }
        if(!t)return;
        const bool end=t->type==LXB_CSS_SYNTAX_TOKEN__EOF;
        auto finish=end?bytes(source)+source.size():lxb_css_syntax_token_base(t)->begin;
        Name media=start&&start!=finish?trim(str(start,size_t(finish-start))):Name{};
        if((media.size()<=4096&&!emit(ref,media))||end)return;
    }
}
}
