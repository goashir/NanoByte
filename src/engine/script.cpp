#ifdef BROWSER_SMOKE_TEST
#include "script.h"
#include <algorithm>
#include <quickjs.h>
#include <chrono>
#include <cstring>

namespace web {
namespace {
using Clock=std::chrono::steady_clock;
struct ScriptState final: ScriptLoop {
    struct Timer { int id; Clock::time_point due; JSValue callback; };
    lxb_html_document_t* doc;
    ScriptNodeIds& ids;
    Clock::time_point deadline;
    std::unique_ptr<JSRuntime,decltype(&JS_FreeRuntime)> runtime{JS_NewRuntime(),JS_FreeRuntime};
    std::unique_ptr<JSContext,decltype(&JS_FreeContext)> context{nullptr,JS_FreeContext};
    std::vector<Timer> timers;
    int serial=0;
    bool changed=false;
    ScriptState(lxb_html_document_t* d,ScriptNodeIds& nodes):doc(d),ids(nodes){}
    ~ScriptState() override{
        for(auto& timer:timers)JS_FreeValue(context.get(),timer.callback);
    }
    unsigned delay() const override{
        if(timers.empty())return UINT32_MAX;
        auto time=timers.front().due-Clock::now();
        if(time<=Clock::duration::zero())return 0;
        return unsigned(std::chrono::ceil<std::chrono::milliseconds>(time).count());
    }
    bool runTask() override;
    void checkpoint();
};
JSValue schedule(JSContext* ctx,JSValueConst,int argc,JSValueConst* args){
    auto& state=*static_cast<ScriptState*>(JS_GetContextOpaque(ctx));
    int32_t ms=0;
    if(argc!=2||!JS_IsFunction(ctx,args[0]))return JS_ThrowTypeError(ctx,"Timer callback required");
    if(JS_ToInt32(ctx,&ms,args[1]))return JS_EXCEPTION;
    if(state.timers.size()>=128||state.serial>=512)return JS_ThrowRangeError(ctx,"Timer budget");
    const auto due=Clock::now()+std::chrono::milliseconds(std::max(0,ms));
    auto it=std::upper_bound(state.timers.begin(),state.timers.end(),due,
        [](auto time,const auto& timer){return time<timer.due;});
    try{
        auto slot=state.timers.insert(it,ScriptState::Timer{++state.serial,due,JS_UNDEFINED});
        slot->callback=JS_DupValue(ctx,args[0]);
    }catch(...){return JS_ThrowOutOfMemory(ctx);}
    return JS_NewInt32(ctx,state.serial);
}
JSValue cancel(JSContext* ctx,JSValueConst,int argc,JSValueConst* args){
    int32_t id=0;
    if(!argc)return JS_UNDEFINED;
    if(JS_ToInt32(ctx,&id,args[0]))return JS_EXCEPTION;
    auto& timers=static_cast<ScriptState*>(JS_GetContextOpaque(ctx))->timers;
    auto it=std::find_if(timers.begin(),timers.end(),[&](auto& entry){return entry.id==id;});
    if(it!=timers.end()){
        JS_FreeValue(ctx,it->callback);
        timers.erase(it);
    }
    return JS_UNDEFINED;
}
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
    auto& state=*static_cast<ScriptState*>(JS_GetContextOpaque(ctx));
    auto doc=state.doc;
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
        state.changed=true;
        if(lxb_html_document_title_set(doc,value.bytes(),value.size))return JS_ThrowInternalError(ctx,"title");
        return JS_UNDEFINED;
    }
    // Resolve anew after JS coercion. No raw node pointer survives a script call.
    if(argc>2&&!JS_IsString(args[2]))return JS_ThrowTypeError(ctx,"Expected string");
    auto node=lxb_dom_node_by_id(lxb_dom_interface_node(doc),id.bytes(),id.size);
    if(op=="exists")return JS_NewBool(ctx,node!=nullptr);
    if(!node)return JS_NULL;
    if(argc==2&&op=="class"){
        size_t length=0;
        auto raw=lxb_dom_element_get_attribute(lxb_dom_interface_element(node),
            reinterpret_cast<const lxb_char_t*>("class"),5,&length);
        return JS_NewStringLen(ctx,raw?reinterpret_cast<const char*>(raw):"",length);
    }
    if(argc==2)return textContent(ctx,node);
    String value(ctx,args[2]);
    if(!value.data)return JS_EXCEPTION;
    if(value.size>65536)return JS_ThrowRangeError(ctx,"DOM write budget");
    state.changed=true;
    if(op=="text"){
        // Lexbor may reuse addresses after replacing the child list.
        for(auto child=node->first_child;child;){
            state.ids.erase(child);
            if(child->first_child){child=child->first_child;continue;}
            while(child!=node&&!child->next)child=child->parent;
            if(child==node)break;
            child=child->next;
        }
        if(lxb_dom_node_text_content_set(node,value.bytes(),value.size))return JS_ThrowInternalError(ctx,"text");
    }else if(op=="append"||op=="prepend"){
        auto text=lxb_dom_document_create_text_node(node->owner_document,value.bytes(),value.size);
        if(!text)return JS_ThrowOutOfMemory(ctx);
        auto child=lxb_dom_interface_node(text);
        if(op=="prepend"&&node->first_child)lxb_dom_node_insert_before(node->first_child,child);
        else lxb_dom_node_insert_child(node,child);
    }else if(op=="class"){
        if(!lxb_dom_element_set_attribute(lxb_dom_interface_element(node),
           reinterpret_cast<const lxb_char_t*>("class"),5,value.bytes(),value.size))
            return JS_ThrowInternalError(ctx,"class");
        if(!state.ids.empty()){
            // The Lexbor scoped search normally excludes its root. The
            // changed element itself needs matching as well as descendants.
            for(auto current=node;current;){
                if(current->type==LXB_DOM_NODE_TYPE_ELEMENT&&
                   lxb_dom_element_style_remove_non_inline(lxb_dom_interface_element(current)))
                    return JS_ThrowInternalError(ctx,"class reset");
                if(current->first_child){current=current->first_child;continue;}
                while(current!=node&&!current->next)current=current->parent;
                if(current==node)break;
                current=current->next;
            }
            auto selectors=node->owner_document->css->selectors;
            auto options=selectors->options;
            lxb_selectors_opt_set(selectors,lxb_selectors_opt_t(options|LXB_SELECTORS_OPT_MATCH_ROOT));
            auto status=lxb_dom_element_style_attach_exists(lxb_dom_interface_element(node));
            lxb_selectors_opt_set(selectors,options);
            if(status)return JS_ThrowInternalError(ctx,"class restyle");
        }
    }
    return JS_UNDEFINED;
}
constexpr char bootstrap[]=R"JS(
((access,schedule)=>{
    delete globalThis.nativeSchedule;
    globalThis.setTimeout=(fn,ms=0,...args)=>{
        if(typeof fn!=="function")throw TypeError();
        return schedule(()=>fn.apply(globalThis,args),ms);
    };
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
                get className(){return access("class",id)},
                set className(v){access("class",id,String(v))},
                append(...values){for(const value of values.map(String))access("append",id,value)},
                prepend(...values){for(const value of values.map(String).reverse())access("prepend",id,value)}
            });
            return wrappers.get(id);
        }
    };
    globalThis.queueMicrotask=fn=>{
        if(typeof fn!=="function")throw TypeError();
        Promise.resolve().then(()=>fn());
    };
})(nativeAccess,nativeSchedule);
)JS";
void ScriptState::checkpoint(){
    for(unsigned i=0;i<1024&&!interrupt(context.get(),this);++i){
        JSContext* job=nullptr;
        int status=JS_ExecutePendingJob(runtime.get(),&job);
        if(status<0&&job)JS_FreeValue(job,JS_GetException(job));
        if(status<=0)break;
    }
}
bool ScriptState::runTask(){
    if(delay()!=0)return false;
    auto callback=timers.front().callback;
    timers.erase(timers.begin());
    changed=false;
    deadline=Clock::now()+std::chrono::milliseconds(200);
    auto ctx=context.get();
    auto result=JS_Call(ctx,callback,JS_UNDEFINED,0,nullptr);
    JS_FreeValue(ctx,callback);
    if(JS_IsException(result))JS_FreeValue(ctx,JS_GetException(ctx));
    JS_FreeValue(ctx,result);
    checkpoint();
    return changed;
}
}

// Only the test parser invokes this on its private, synthetic document.
std::unique_ptr<ScriptLoop> runFixtureScript(lxb_html_document_t* doc,ScriptNodeIds& ids){
    auto node=lxb_dom_node_by_id(lxb_dom_interface_node(doc),reinterpret_cast<const lxb_char_t*>("fixture"),7);
    if(!node||node->local_name!=LXB_TAG_SCRIPT)return {};
    size_t length=0;
    auto source=lxb_dom_node_text_content(node,&length);
    if(!source)return {};
    std::string script;
    if(length<=65536)script.assign(reinterpret_cast<const char*>(source),length);
    lxb_dom_document_destroy_text(node->owner_document,source);
    if(script.empty())return {};
    auto state=std::make_unique<ScriptState>(doc,ids);
    state->deadline=Clock::now()+std::chrono::milliseconds(200);
    auto rt=state->runtime.get();
    if(!rt)return {};
    JS_SetMemoryLimit(rt,8u<<20);
    JS_SetMaxStackSize(rt,256u<<10);
    JS_SetInterruptHandler(rt,interrupt,state.get());
    state->context.reset(JS_NewContext(rt));
    auto ctx=state->context.get();
    if(!ctx)return {};
    JS_SetContextOpaque(ctx,state.get());
    auto global=JS_GetGlobalObject(ctx);
    JS_SetPropertyStr(ctx,global,"nativeAccess",JS_NewCFunction(ctx,access,"nativeAccess",2));
    JS_SetPropertyStr(ctx,global,"nativeSchedule",JS_NewCFunction(ctx,schedule,"nativeSchedule",2));
    JS_SetPropertyStr(ctx,global,"clearTimeout",JS_NewCFunction(ctx,cancel,"clearTimeout",1));
    JS_FreeValue(ctx,global);
    auto evaluate=[&](const char* data,size_t n){
        auto result=JS_Eval(ctx,data,n,"fixture.js",JS_EVAL_TYPE_GLOBAL);
        bool ok=!JS_IsException(result);
        JS_FreeValue(ctx,result);
        if(!ok)JS_FreeValue(ctx,JS_GetException(ctx));
        return ok;
    };
    if(!evaluate(bootstrap,sizeof(bootstrap)-1))return {};
    evaluate(script.c_str(),script.size());
    state->checkpoint();
    if(state->timers.empty())return {};
    return state;
}
}
#endif
