#include "markup_urls.h"
#include "css_imports.h"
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
    std::unordered_map<const lxb_dom_node_t*,std::uint32_t> domIds;
    std::uint32_t nextDomId=1;
    struct SheetLink {size_t index;std::wstring href;std::string media;};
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
        if(doc){lxb_style_destroy(doc);lxb_html_document_destroy(doc);}
    }
    void discover(){
        if(!doc->head)return;
        Urls urls(url);
        auto head=lxb_dom_interface_node(doc->head);
        for(auto node=head->first_child;node;node=node->next){
            if(node->local_name!=LXB_TAG_BASE)continue;
            auto href=attr(lxb_dom_interface_element(node),"href");
            if(auto base=urls.resolve(href,urls.origin)){urls.base=base;break;}
        }
        size_t index=0;
        for(auto node=head->first_child;node&&links.size()<sheetLimit;node=node->next){
            if(node->local_name==LXB_TAG_STYLE&&node->ns==LXB_NS_HTML&&lxb_html_interface_style(node)->stylesheet){
                auto owner=lower(attr(lxb_dom_interface_element(node),"media"));
                std::string source;
                for(auto child=node->first_child;child;child=child->next)if(child->type==LXB_DOM_NODE_TYPE_TEXT){
                    const auto& text=lxb_dom_interface_character_data(child)->data;
                    source.append(str(text.data,text.length));
                }
                leadingImports(source,[&](Name ref,Name media){
                    auto href=urls.target(ref);
                    if(!href.empty()&&(owner.empty()||media.empty()||matchesMedia(owner,{viewportWidth,viewportHeight,density})))
                        links.push_back({index,std::move(href),media.empty()?owner:lower(media)});
                    return links.size()<sheetLimit;
                });
                ++index;
            }
            if(node->local_name!=LXB_TAG_LINK)continue;
            auto e=lxb_dom_interface_element(node);
            auto media=lower(attr(e,"media"));
            if(!relContains(e,"stylesheet")||relContains(e,"alternate")||
               lxb_dom_element_has_attribute(e,bytes("disabled"),8)||
               (media=="print"||media=="speech"||media=="not all"))continue;
            auto href=urls.target(attr(e,"href"));
            if(!href.empty())links.push_back({index,std::move(href),std::move(media)});
        }
    }
    void cascade(const Sheets& sheets){
        // Insert into the document's own arena in source order. Run Lexbor's
        // end-of-document selector pass once, regardless of network timing.
        auto css=doc->dom_document.css;
        size_t inserted=0;
        for(size_t i=0;i<links.size();++i){
            Name data=sheets[i].bytes;
            if(data.starts_with("\xef\xbb\xbf"))data.remove_prefix(3);
            if(data.empty())continue;
            auto sheet=lxb_css_stylesheet_create(css->memory);
            if(!sheet)throw std::bad_alloc();
            if(lxb_css_stylesheet_parse(sheet,css->parser,bytes(data),data.size()))continue;
            sheetInputs.emplace(sheet,SheetInput{sheets[i].finalUrl.empty()?links[i].href:sheets[i].finalUrl,links[i].media,std::string(data)});
            auto position=std::min(links[i].index+inserted,lexbor_array_length(css->stylesheets));
            if(lexbor_array_insert(css->stylesheets,position,sheet))throw std::bad_alloc();
            ++inserted;
        }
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
                    extern void runFixtureScript(lxb_html_document_t*);
                    runFixtureScript(doc);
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
    output.meta.pendingStyles=unsigned(state->links.size());
    for(size_t i=0;i<state->links.size();++i)output.meta.sheets[i]=writer.putUrl(state->links[i].href);
    if(state->html)buildSnapshot(output,state->doc,state->url,{state->viewportWidth,state->viewportHeight,state->density},
                                 state->sheetInputs,state->domIds,state->nextDomId);
    else {
        Item text;
        text.text=writer.put(state->plain);
        writer.emit(text);
    }
}
}
