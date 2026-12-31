#include "markup_urls.h"
#include "css_imports.h"
#include "style_limits.h"
#include "script.h"
#include <lexbor/dom/interface.h>
#include <lexbor/html/encoding.h>
#include <lexbor/encoding/encoding.h>
#include <windows.h>
#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <unordered_map>

namespace web {
namespace markup {
// Screen-only groups always apply to this renderer. Unwrap them before
// parsing nested conditional rules, keeping every source offset intact.
static void unwrapScreen(std::string& source){
    if(source.find('@')==source.npos)return;
    std::unique_ptr<lxb_css_syntax_tokenizer_t,decltype(&lxb_css_syntax_tokenizer_destroy)>
        holder(lxb_css_syntax_tokenizer_create(),lxb_css_syntax_tokenizer_destroy);
    auto lexer=holder.get();
    if(!lexer||lxb_css_syntax_tokenizer_init(lexer))return;
    lxb_css_syntax_tokenizer_buffer_set(lexer,bytes(source),source.size());
    size_t depth=0,start=0,open=0;
    enum class Prelude { Start, Media, Screen, Other };
    auto state=Prelude::Start;
    for(auto t=lxb_css_syntax_token_wo_ws(lexer);t&&t->type!=LXB_CSS_SYNTAX_TOKEN__EOF;
        lxb_css_syntax_token_consume(lexer),t=lxb_css_syntax_token_wo_ws(lexer)){
        if(depth){
            if(t->type==LXB_CSS_SYNTAX_TOKEN_LC_BRACKET)++depth;
            else if(t->type==LXB_CSS_SYNTAX_TOKEN_RC_BRACKET&&--depth==0){
                if(state==Prelude::Screen){
                    std::fill(source.begin()+start,source.begin()+open+1,' ');
                    source[lxb_css_syntax_token_base(t)->begin-bytes(source)]=' ';
                }
                state=Prelude::Start;
            }
            continue;
        }
        auto keyword=[&](Name expected){
            auto data=lxb_css_syntax_token_string(t);
            return data->length==expected.size()&&lower(str(data->data,data->length))==expected;
        };
        if(t->type==LXB_CSS_SYNTAX_TOKEN_LC_BRACKET){
            open=lxb_css_syntax_token_base(t)->begin-bytes(source);
            depth=1;
        }else if(t->type==LXB_CSS_SYNTAX_TOKEN_SEMICOLON)state=Prelude::Start;
        else if(state==Prelude::Start&&t->type==LXB_CSS_SYNTAX_TOKEN_AT_KEYWORD&&keyword("media")){
            start=lxb_css_syntax_token_base(t)->begin-bytes(source);
            state=Prelude::Media;
        }else if(state==Prelude::Media&&t->type==LXB_CSS_SYNTAX_TOKEN_IDENT&&keyword("screen"))
            state=Prelude::Screen;
        else state=Prelude::Other;
    }
}
std::wstring wide(Name value){
    auto n=MultiByteToWideChar(CP_UTF8,0,value.data(),int(value.size()),nullptr,0);
    std::wstring result(n,0);
    if(n)MultiByteToWideChar(CP_UTF8,0,value.data(),int(value.size()),result.data(),n);
    return result;
}
std::string utf8(std::wstring_view value){
    auto n=WideCharToMultiByte(CP_UTF8,0,value.data(),int(value.size()),nullptr,0,nullptr,nullptr);
    std::string result(n,0);
    if(n)WideCharToMultiByte(CP_UTF8,0,value.data(),int(value.size()),result.data(),n,nullptr,nullptr);
    return result;
}
std::string lower(Name s){
    std::string out(s);
    for(char& c:out)if(c>='A'&&c<='Z')c+='a'-'A';
    return out;
}
Span Writer::put(std::wstring_view s){
    if(s.empty())return {};
    auto& m=out.meta;
    unsigned n=unsigned(std::min<size_t>(s.size(),charLimit-m.used));
    if(n<s.size()){
        m.limited=1;
        if(n&&s[n-1]>=0xd800&&s[n-1]<=0xdbff)--n;
    }
    std::copy_n(s.data(),n,out.text+m.used);
    m.used+=n;
    return {m.used-n,n};
}
Span Writer::putUrl(std::wstring_view url){
    // A clipped URL may point to a different resource.
    if(url.size()>charLimit-out.meta.used){out.meta.limited=1;return {};}
    return put(url);
}
Span Writer::putUrlReference(Name reference,const lxb_css_rule_t* group){
    if(!resolveUrl||reference.empty()||reference.size()>4096)return {};
    auto base=urlBases.find(group);
    auto url=resolveUrl(reference,base==urlBases.end()?std::wstring_view{}:std::wstring_view(base->second));
    return url.empty()?Span{}:putUrl(url);
}
bool Writer::emit(Item item){
    if(out.meta.count>=itemLimit){out.meta.limited=1;return false;}
    out.items[out.meta.count++]=item;
    return true;
}
} // namespace markup

using namespace markup;
struct Parser::State {
    std::string url,mime,preamble;
    std::wstring plain;
    float density=1.f;
    float viewportWidth=1280.f,viewportHeight=720.f;
    bool html=false,complete=false;
    lxb_html_document_t* doc=nullptr;
    SheetInputs sheetInputs;
    FrameInputs frames;
    std::unordered_map<const lxb_dom_node_t*,std::uint32_t> domIds;
    std::uint32_t nextDomId=1;
#ifdef BROWSER_SMOKE_TEST
    std::unique_ptr<ScriptLoop> loop;
#endif
    struct SheetLink {
        size_t index;
        std::wstring href;
        std::vector<std::string> media;
        size_t parent=sheetSourceLimit;
        std::string source{};
        const lxb_dom_node_t* frame=nullptr;
    };
    unsigned pendingStart=0,styleRound=0,styleBytesLeft=stylesheetBudget;
    std::vector<SheetLink> links;
    const lxb_encoding_data_t* encoding=nullptr;
    lxb_encoding_decode_t decoder{};
    lxb_codepoint_t buffer[4096]{},replacement=0xfffd;
    State(std::wstring_view address,std::wstring_view type,float scale,float width,float height):url(utf8(address)),mime(lower(utf8(type))),
        density(std::isfinite(scale)?std::clamp(scale,.25f,16.f):1.f),
        viewportWidth(std::isfinite(width)?std::clamp(width,1.f,32768.f):1280.f),
        viewportHeight(std::isfinite(height)?std::clamp(height,1.f,32768.f):720.f){
        html=mime.substr(0,mime.find_first_of("; \t"))=="text/html";
    }
    ~State(){
#ifdef BROWSER_SMOKE_TEST
        loop.reset();
#endif
        if(doc){lxb_style_destroy(doc);lxb_html_document_destroy(doc);}
    }
    void discover(){
        if(!doc->head)return;
        Urls urls(url);
        auto head=lxb_dom_interface_node(doc->head);
        bool allowFrames=true;
        for(auto node=head->first_child;node;node=node->next){
            if(node->local_name==LXB_TAG_META&&lower(trim(attr(lxb_dom_interface_element(node),"http-equiv")))=="content-security-policy")
                allowFrames=false;
        }
        for(auto node=head->first_child;node;node=node->next){
            if(node->local_name!=LXB_TAG_BASE)continue;
            auto element=lxb_dom_interface_element(node);
            if(!lxb_dom_element_has_attribute(element,bytes("href"),4))continue;
            urls.setBase(attr(element,"href"));
            break;
        }
        size_t index=0;
        auto root=lxb_dom_interface_node(doc);
        auto next=[root](lxb_dom_node_t* node)->lxb_dom_node_t*{
            if(node->first_child)return node->first_child;
            while(node!=root&&!node->next)node=node->parent;
            return node==root?nullptr:node->next;
        };
        unsigned visited=0;
        std::vector<SheetLink> pendingFrames;
        for(auto node=root->first_child;node&&links.size()<sheetSourceLimit&&visited++<domNodeLimit;node=next(node)){
            if(node->type!=LXB_DOM_NODE_TYPE_ELEMENT||node->ns!=LXB_NS_HTML)continue;

            if(node->local_name==LXB_TAG_STYLE&&lxb_html_interface_style(node)->stylesheet){
                auto owner=lower(attr(lxb_dom_interface_element(node),"media"));
                if(owner.size()>4096){++index;continue;}
                std::string source;
                for(auto child=node->first_child;child;child=child->next)if(child->type==LXB_DOM_NODE_TYPE_TEXT){
                    const auto& text=lxb_dom_interface_character_data(child)->data;
                    source.append(str(text.data,text.length));
                }
                leadingImports(source,[&](Name ref,Name media){
                    auto href=urls.target(ref);
                    if(!href.empty())links.push_back({index,std::move(href),{owner,lower(media)}});
                    return links.size()<sheetSourceLimit;
                });
                ++index;
            }
            const bool object=node->local_name==LXB_TAG_OBJECT;
            const bool iframe=node->local_name==LXB_TAG_IFRAME;
            if((object||iframe||node->local_name==LXB_TAG_EMBED)&&allowFrames&&pendingFrames.size()<4){
                auto frame=lxb_dom_interface_element(node);
                if(!iframe&&!acceptsEmbeddedHtml(frame))continue;
                if((iframe&&lxb_dom_element_has_attribute(frame,bytes("srcdoc"),6))||
                   lxb_dom_element_has_attribute(frame,bytes("csp"),3))continue;
                auto src=trim(attr(frame,object?"data":"src"));
                if(src.empty()||src.size()>4096)continue;
                // Never prefetch resources from an inactive object fallback.
                auto ancestor=node->parent;
                unsigned depth=0;
                while(ancestor&&ancestor!=root&&ancestor->local_name!=LXB_TAG_OBJECT&&depth++<domDepthLimit)
                    ancestor=ancestor->parent;
                if(ancestor!=root||src.front()=='#'||lower(src.substr(0,5))=="data:")continue;
                auto href=urls.target(src);
                if(!href.empty()){
                    SheetLink request{0,std::move(href),{}};
                    request.frame=node;
                    pendingFrames.push_back(std::move(request));
                }
                continue;
            }
            if(node->local_name!=LXB_TAG_LINK)continue;
            auto e=lxb_dom_interface_element(node);
            auto media=lower(attr(e,"media"));
            if(media.size()>4096||!relContains(e,"stylesheet")||relContains(e,"alternate")||
               lxb_dom_element_has_attribute(e,bytes("disabled"),8)||
               (media=="print"||media=="speech"||media=="not all"))continue;
            auto href=urls.target(attr(e,"href"));
            if(!href.empty())links.push_back({index,std::move(href),{std::move(media)}});
        }
        for(auto& frame:pendingFrames)if(links.size()<sheetSourceLimit)links.push_back(std::move(frame));
    }
    void cascade(const Sheets& sheets){
        if(!links.empty())links.reserve(sheetSourceLimit);
        const size_t end=std::min<size_t>(links.size(),pendingStart+sheetLimit);
        for(size_t i=pendingStart;i<end;++i){
            auto& payload=sheets[i-pendingStart];
            if(payload.bytes.size()>styleBytesLeft)break;
            styleBytesLeft-=unsigned(payload.bytes.size());
            if(payload.bytes.empty())continue;
            if(links[i].frame){
                frames.emplace(links[i].frame,payload.bytes);
                continue;
            }
            if(!payload.finalUrl.empty())links[i].href=payload.finalUrl;
            Name data=payload.bytes;
            if(data.starts_with("\xef\xbb\xbf"))data.remove_prefix(3);
            links[i].source.assign(data);
        }
        // Discover the next wave only after accounting for all of this wave.
        // Never allow an imported sheet to reset the transfer budget.
        for(size_t i=pendingStart;i<end&&styleBytesLeft&&links.size()<sheetSourceLimit;++i){
            if(links[i].source.find('@')==std::string::npos)continue;
            Urls urls(utf8(links[i].href));
            leadingImports(links[i].source,[&](Name ref,Name media){
                auto href=urls.target(ref);
                if(href.empty())return true;
                if(auto hash=href.find(L'#');hash!=href.npos)href.resize(hash);
                for(size_t ancestor=i;ancestor!=sheetSourceLimit;ancestor=links[ancestor].parent)
                    if(href==links[ancestor].href)return true;
                auto conditions=links[i].media;
                if(!media.empty())conditions.push_back(lower(media));
                links.push_back({links[i].index,std::move(href),std::move(conditions),i});
                return links.size()<sheetSourceLimit;
            });
        }
        if(styleBytesLeft&&end<links.size()){
            pendingStart=unsigned(end);
            ++styleRound;
            return;
        }
        // Imported rules precede the importing sheet, independent of fetch order.
        auto css=doc->dom_document.css;
        size_t inserted=0;
        auto insert=[&](auto& self,size_t i)->void{
            for(size_t child=i+1;child<links.size();++child)
                if(links[child].parent==i)self(self,child);
            auto& link=links[i];
            if(link.source.empty())return;
            auto sheet=lxb_css_stylesheet_create(css->memory);
            if(!sheet)throw std::bad_alloc();
            unwrapScreen(link.source);
            if(lxb_css_stylesheet_parse(sheet,css->parser,bytes(link.source),link.source.size()))return;
            sheetInputs.emplace(sheet,SheetInput{std::move(link.href),std::move(link.media),std::move(link.source)});
            auto position=std::min(link.index+inserted,lexbor_array_length(css->stylesheets));
            if(lexbor_array_insert(css->stylesheets,position,sheet))throw std::bad_alloc();
            ++inserted;
        };
        for(size_t i=0;i<links.size();++i)if(links[i].parent==sheetSourceLimit)insert(insert,i);
        pendingStart=0;
        links.clear();
        if(lxb_html_document_done_cb(doc))throw std::runtime_error("CSS cascade failed");
        complete=true;
    }
    size_t detect(){
        auto name=[&](Name s){return lxb_encoding_data_by_pre_name(bytes(s),s.size());};
        if(preamble.starts_with("\xef\xbb\xbf")){encoding=name("utf-8");return 3;}
        if(preamble.starts_with("\xff\xfe")){encoding=name("utf-16le");return 2;}
        if(preamble.starts_with("\xfe\xff")){encoding=name("utf-16be");return 2;}
        auto at=mime.find("charset=");
        if(at!=mime.npos){
            at=mime.find_first_not_of(" \t\"'",at+8);
            if(at!=mime.npos)encoding=name(Name(mime).substr(at,mime.find_first_of(" \t;\"'",at)-at));
        }
        if(!encoding&&html){
            lxb_html_encoding_t scan{};
            if(lxb_html_encoding_init(&scan)==LXB_STATUS_OK){
                auto data=bytes(preamble);
                if(lxb_html_encoding_determine(&scan,data,data+std::min<size_t>(1024,preamble.size()))==LXB_STATUS_OK){
                    if(auto entry=lxb_html_encoding_meta_entry(&scan,0))
                        encoding=name(str(entry->name,entry->end-entry->name));
                }
                lxb_html_encoding_destroy(&scan,false);
            }
            if(encoding&&(encoding->encoding==LXB_ENCODING_UTF_16LE||encoding->encoding==LXB_ENCODING_UTF_16BE))
                encoding=nullptr;
        }
        if(!encoding)encoding=name("utf-8");
        return 0;
    }
    void flush(){
        std::wstring text;
        for(size_t i=0;i<lxb_encoding_decode_buf_used(&decoder);i++){
            auto c=buffer[i];
            if(!c||c>0x10ffff||(c>=0xd800&&c<=0xdfff))c=0xfffd;
            if(c<=0xffff)text+=wchar_t(c);
            else {c-=0x10000;text+=wchar_t(0xd800+(c>>10));text+=wchar_t(0xdc00+(c&1023));}
        }
        lxb_encoding_decode_buf_used_set(&decoder,0);
        if(!html)plain+=text;
        else if(!text.empty()){
            auto chunk=utf8(text);
            if(lxb_html_document_parse_chunk(doc,bytes(chunk),chunk.size())!=LXB_STATUS_OK)
                throw std::runtime_error("HTML parse failed");
        }
    }
    bool feed(Name chunk,bool last){
        if(!encoding){
            preamble+=chunk;
            if(!last&&preamble.size()<(html&&mime.find("charset=")==mime.npos?1024u:3u))return false;
            auto skip=detect();
            chunk=Name(preamble).substr(skip);
            if(!encoding||lxb_encoding_decode_init(&decoder,encoding,buffer,std::size(buffer))||
               lxb_encoding_decode_replace_set(&decoder,&replacement,1))throw std::runtime_error("Encoding setup failed");
            if(html){
                // Lexbor's document owns the node and string arenas for this navigation.
                doc=lxb_html_document_create();
                if(doc)lxb_html_document_scripting_set(doc,false);
                if(!doc||lxb_style_init(doc)||lxb_html_document_parse_chunk_begin(doc))
                    throw std::runtime_error("DOM setup failed");
                lxb_html_document_done_set(doc,nullptr);
            }
        }
        auto p=bytes(chunk),end=p+chunk.size();
        while(p<end){
            auto before=p;
            auto status=encoding->decode(&decoder,&p,end);
            flush();
            if(p==before||status==LXB_STATUS_ERROR)throw std::runtime_error("Invalid stream");
        }
        preamble.clear();
        if(last){
            lxb_encoding_decode_finish(&decoder);flush();
            if(doc&&lxb_html_document_parse_chunk_end(doc))throw std::runtime_error("HTML completion failed");
            if(doc){
#ifdef BROWSER_SMOKE_TEST
                if(url=="about:nanobyte-script-test"){
                    loop=runFixtureScript(doc,domIds);
                }
#endif
                discover();
                if(links.empty())cascade({});
            }else complete=true;
        }
        return last||(doc&&doc->body);
    }
};
Parser::Parser(std::wstring_view url,std::wstring_view mime,float density,float viewportWidth,float viewportHeight):
    state(std::make_unique<State>(url,mime,density,viewportWidth,viewportHeight)){}
Parser::~Parser()=default;
#ifdef BROWSER_SMOKE_TEST
unsigned Parser::taskDelay() const{
    return state->loop&&state->complete?state->loop->delay():INFINITE;
}
bool Parser::runTask(){
    if(!state->loop||!state->complete)return false;
    bool changed=state->loop->runTask();
    if(state->loop->delay()==INFINITE)state->loop.reset();
    return changed;
}
#endif
bool Parser::feed(std::string_view chunk,bool last){return state->feed(chunk,last);}
void Parser::apply(const Sheets& sheets){if(!state->links.empty())state->cascade(sheets);}
void Parser::setViewport(float density,float viewportWidth,float viewportHeight){
    state->viewportHeight=std::isfinite(viewportHeight)?std::clamp(viewportHeight,1.f,32768.f):720.f;
    state->density=std::isfinite(density)?std::clamp(density,.25f,16.f):1.f;
    state->viewportWidth=std::isfinite(viewportWidth)?std::clamp(viewportWidth,1.f,32768.f):1280.f;
}
void Parser::snapshot(Packet& output){
    output.meta={};
    output.meta.html=state->html;
    output.meta.complete=state->complete;
    Writer writer{output};
    output.meta.encoding=writer.put(wide(reinterpret_cast<const char*>(state->encoding->name)));
    output.meta.pendingStyles=std::min(sheetLimit,unsigned(state->links.size())-state->pendingStart);
    output.meta.styleRound=state->styleRound;
    output.meta.styleBytesLeft=state->styleBytesLeft;
    for(unsigned i=0;i<output.meta.pendingStyles;++i){
        auto& request=state->links[state->pendingStart+i];
        output.meta.sheets[i]=writer.putUrl(request.href);
        if(request.frame)output.meta.frameSlots|=1u<<i;
    }
    if(state->html)buildSnapshot(output,state->doc,state->url,{state->viewportWidth,state->viewportHeight,state->density},
                                 state->sheetInputs,state->frames,state->domIds,state->nextDomId);
    else {
        Item text;
        text.text=writer.put(state->plain);
        writer.emit(text);
    }
}
}
