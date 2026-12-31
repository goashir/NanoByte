#ifdef BROWSER_SMOKE_TEST
#include "markup.h"
#include <quickjs.h>
#include <chrono>
#include <cstring>

namespace web {
namespace {
using Clock=std::chrono::steady_clock;
struct ScriptState {
    lxb_html_document_t* doc;
    Clock::time_point deadline;
};
struct String {
    JSContext* ctx;
    size_t size=0;
    const char* data;
    String(JSContext* c,JSValueConst arg):ctx(c),data(JS_ToCStringLen(c,&size,arg)){}
    ~String(){if(data)JS_FreeCString(ctx,data);}
    const lxb_char_t* bytes() const{return reinterpret_cast<const lxb_char_t*>(data);}
};
int interrupt(JSContext*,void* opaque){
    return Clock::now()>=static_cast<ScriptState*>(opaque)->deadline;
}
JSValue textContent(JSContext* ctx,lxb_dom_node_t* node){
    size_t size=0;
    auto text=lxb_dom_node_text_content(node,&size);
    if(!text)return JS_NewString(ctx,"");
    auto result=JS_NewStringLen(ctx,reinterpret_cast<const char*>(text),size);
    lxb_dom_document_destroy_text(node->owner_document,text);
    return result;
}
JSValue access(JSContext* ctx,JSValueConst,int argc,JSValueConst* args){
    if(argc<2)return JS_ThrowTypeError(ctx,"Missing arguments");
    auto doc=static_cast<ScriptState*>(JS_GetContextOpaque(ctx))->doc;
    String key(ctx,args[0]);
    if(!key.data)return JS_EXCEPTION;
    String id(ctx,args[1]);
    if(!id.data)return JS_EXCEPTION;
    const std::string_view op(key.data,key.size);
    if(op=="title"){
        if(argc==2){
            size_t len=0;
            auto title=lxb_html_document_title(doc,&len);
            return JS_NewStringLen(ctx,title?reinterpret_cast<const char*>(title):"",len);
        }
        String value(ctx,args[2]);
        if(!value.data)return JS_EXCEPTION;
        if(lxb_html_document_title_set(doc,value.bytes(),value.size))return JS_ThrowInternalError(ctx,"title");
        return JS_UNDEFINED;
    }
    // Resolve anew after JS coercion. No raw node pointer survives a script call.
    if(argc>2&&!JS_IsString(args[2]))return JS_ThrowTypeError(ctx,"Expected string");
    auto node=lxb_dom_node_by_id(lxb_dom_interface_node(doc),id.bytes(),id.size);
    if(op=="exists")return JS_NewBool(ctx,node!=nullptr);
    if(!node)return JS_NULL;
    if(argc==2)return textContent(ctx,node);
    String value(ctx,args[2]);
    if(!value.data)return JS_EXCEPTION;
    if(value.size>65536)return JS_ThrowRangeError(ctx,"DOM write budget");
    if(op=="text"){
        if(lxb_dom_node_text_content_set(node,value.bytes(),value.size))return JS_ThrowInternalError(ctx,"text");
    }else if(op=="class"){
        if(!lxb_dom_element_set_attribute(lxb_dom_interface_element(node),
           reinterpret_cast<const lxb_char_t*>("class"),5,value.bytes(),value.size))
            return JS_ThrowInternalError(ctx,"class");
    }
    return JS_UNDEFINED;
}
constexpr char bootstrap[]=R"JS(
((access)=>{
    delete globalThis.nativeAccess;
    globalThis.window=globalThis;
    const wrappers=new Map();
    globalThis.document={
        get title(){return access("title","")},
        set title(v){access("title","",String(v))},
        getElementById(value){
            const id=String(value);
            if(!access("exists",id))return null;
            if(!wrappers.has(id))wrappers.set(id,{
                get textContent(){return access("text",id)},
                set textContent(v){access("text",id,v==null?"":String(v))},
                set className(v){access("class",id,String(v))}
            });
            return wrappers.get(id);
        }
    };
    globalThis.queueMicrotask=fn=>{
        if(typeof fn!=="function")throw TypeError();
        Promise.resolve().then(()=>fn());
    };
})(nativeAccess);
)JS";
}

// Only the test parser invokes this on its private, synthetic document.
void runFixtureScript(lxb_html_document_t* doc){
    auto node=lxb_dom_node_by_id(lxb_dom_interface_node(doc),reinterpret_cast<const lxb_char_t*>("fixture"),7);
    if(!node||node->local_name!=LXB_TAG_SCRIPT)return;
    size_t length=0;
    auto source=lxb_dom_node_text_content(node,&length);
    if(!source)return;
    std::string script;
    if(length<=65536)script.assign(reinterpret_cast<const char*>(source),length);
    lxb_dom_document_destroy_text(node->owner_document,source);
    if(script.empty())return;
    ScriptState state{doc,Clock::now()+std::chrono::milliseconds(200)};
    std::unique_ptr<JSRuntime,decltype(&JS_FreeRuntime)> runtime(JS_NewRuntime(),JS_FreeRuntime);
    auto rt=runtime.get();
    if(!rt)return;
    JS_SetMemoryLimit(rt,8u<<20);
    JS_SetMaxStackSize(rt,256u<<10);
    JS_SetInterruptHandler(rt,interrupt,&state);
    std::unique_ptr<JSContext,decltype(&JS_FreeContext)> context(JS_NewContext(rt),JS_FreeContext);
    auto ctx=context.get();
    if(!ctx)return;
    JS_SetContextOpaque(ctx,&state);
    auto global=JS_GetGlobalObject(ctx);
    JS_SetPropertyStr(ctx,global,"nativeAccess",JS_NewCFunction(ctx,access,"nativeAccess",2));
    JS_FreeValue(ctx,global);
    auto evaluate=[&](const char* data,size_t n){
        auto result=JS_Eval(ctx,data,n,"fixture.js",JS_EVAL_TYPE_GLOBAL);
        bool ok=!JS_IsException(result);
        JS_FreeValue(ctx,result);
        if(!ok)JS_FreeValue(ctx,JS_GetException(ctx));
        return ok;
    };
    if(!evaluate(bootstrap,sizeof(bootstrap)-1)||!evaluate(script.c_str(),script.size()))return;
    for(unsigned i=0;i<1024&&!interrupt(ctx,&state);++i){
        JSContext* job=nullptr;
        int status=JS_ExecutePendingJob(rt,&job);
        if(status<0&&job)JS_FreeValue(job,JS_GetException(job));
        if(status<=0)break;
    }
}
}
#endif
