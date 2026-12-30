#include "controls.h"
#include "../navigation.h"
#include "../engine/network.h"
#include "../engine/worker.h"
#include <d2d1.h>
#include <dwrite_1.h>
#include <wrl/client.h>
#include <algorithm>
#include <atomic>
#include <charconv>
#include <climits>
#include <cmath>
#include <unordered_map>
#include <unordered_set>
#include <limits>
#include <optional>
#include <vector>

namespace {
bool parseFiniteNumber(std::wstring_view,double&);
bool stepNumberInput(HWND,web::Document&,unsigned,int);
bool submitFormOnEnter(HWND,web::Document&,int);
}

namespace web {
using Microsoft::WRL::ComPtr;
namespace {
struct Graphics {
    ComPtr<IDWriteFactory> write;
    ComPtr<IDWriteTextFormat> documentFormat;
    std::unordered_map<std::uint64_t,ComPtr<IDWriteTypography>> fontVariantTypography;
    ComPtr<ID2D1Factory> factory;
    ComPtr<ID2D1DCRenderTarget> target;
    unsigned generation=0;
    IDWriteTypography* typography(FontVariantCaps caps,std::uint64_t on,std::uint64_t off){
        if(caps==FontVariantCaps::Normal&&!on&&!off)return nullptr;
        const std::uint64_t key=std::uint64_t(unsigned(caps))|(on<<3)|(off<<28);
        if(auto cached=fontVariantTypography.find(key);cached!=fontVariantTypography.end())return cached->second.Get();
        ComPtr<IDWriteTypography> typography;
        if(!write||FAILED(write->CreateTypography(typography.GetAddressOf())))return nullptr;
        auto add=[&](DWRITE_FONT_FEATURE_TAG tag,UINT32 enabled=1){
            return SUCCEEDED(typography->AddFontFeature({tag,enabled}));
        };
        bool success=false;
        switch(caps){
        case FontVariantCaps::Normal:break;
        case FontVariantCaps::SmallCaps:success=add(DWRITE_FONT_FEATURE_TAG_SMALL_CAPITALS);break;
        case FontVariantCaps::AllSmallCaps:
            success=add(DWRITE_FONT_FEATURE_TAG_SMALL_CAPITALS_FROM_CAPITALS)&&
                    add(DWRITE_FONT_FEATURE_TAG_SMALL_CAPITALS);break;
        case FontVariantCaps::PetiteCaps:success=add(DWRITE_FONT_FEATURE_TAG_PETITE_CAPITALS);break;
        case FontVariantCaps::AllPetiteCaps:
            success=add(DWRITE_FONT_FEATURE_TAG_PETITE_CAPITALS_FROM_CAPITALS)&&
                    add(DWRITE_FONT_FEATURE_TAG_PETITE_CAPITALS);break;
        case FontVariantCaps::Unicase:success=add(DWRITE_FONT_FEATURE_TAG_UNICASE);break;
        case FontVariantCaps::TitlingCaps:success=add(DWRITE_FONT_FEATURE_TAG_TITLING);break;
        }
        if(caps!=FontVariantCaps::Normal&&!success)return nullptr;
        constexpr UINT32 tags[]={
            DWRITE_MAKE_OPENTYPE_TAG('l','i','g','a'),DWRITE_MAKE_OPENTYPE_TAG('c','l','i','g'),
            DWRITE_MAKE_OPENTYPE_TAG('d','l','i','g'),DWRITE_MAKE_OPENTYPE_TAG('h','l','i','g'),
            DWRITE_MAKE_OPENTYPE_TAG('c','a','l','t'),DWRITE_MAKE_OPENTYPE_TAG('l','n','u','m'),
            DWRITE_MAKE_OPENTYPE_TAG('o','n','u','m'),DWRITE_MAKE_OPENTYPE_TAG('p','n','u','m'),
            DWRITE_MAKE_OPENTYPE_TAG('t','n','u','m'),DWRITE_MAKE_OPENTYPE_TAG('f','r','a','c'),
            DWRITE_MAKE_OPENTYPE_TAG('a','f','r','c'),DWRITE_MAKE_OPENTYPE_TAG('o','r','d','n'),
            DWRITE_MAKE_OPENTYPE_TAG('z','e','r','o'),DWRITE_MAKE_OPENTYPE_TAG('j','p','7','8'),
            DWRITE_MAKE_OPENTYPE_TAG('j','p','8','3'),DWRITE_MAKE_OPENTYPE_TAG('j','p','9','0'),
            DWRITE_MAKE_OPENTYPE_TAG('j','p','0','4'),DWRITE_MAKE_OPENTYPE_TAG('s','m','p','l'),
            DWRITE_MAKE_OPENTYPE_TAG('t','r','a','d'),DWRITE_MAKE_OPENTYPE_TAG('f','w','i','d'),
            DWRITE_MAKE_OPENTYPE_TAG('p','w','i','d'),DWRITE_MAKE_OPENTYPE_TAG('r','u','b','y'),
            DWRITE_MAKE_OPENTYPE_TAG('s','u','b','s'),DWRITE_MAKE_OPENTYPE_TAG('s','u','p','s'),
            DWRITE_MAKE_OPENTYPE_TAG('h','i','s','t')};
        for(unsigned i=0;i<std::size(tags);++i){
            const auto bit=std::uint64_t(1)<<i;
            if(((on|off)&bit)&&!add(static_cast<DWRITE_FONT_FEATURE_TAG>(tags[i]),(on&bit)?1u:0u))return nullptr;
        }
        if(fontVariantTypography.size()>=64)fontVariantTypography.clear();
        auto saved=fontVariantTypography.emplace(key,std::move(typography)).first;
        return saved->second.Get();
    }
    bool init(){
        if(target)return true;
        if(!write&&FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED,__uuidof(IDWriteFactory),
                                             reinterpret_cast<IUnknown**>(write.GetAddressOf()))))return false;
        // A cancelled resource job can release the last page reference off the UI thread.
        if(!factory&&FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_MULTI_THREADED,factory.GetAddressOf())))return false;
        auto props=D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_SOFTWARE,
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,D2D1_ALPHA_MODE_IGNORE),96,96);
        ++generation;
        return SUCCEEDED(factory->CreateDCRenderTarget(&props,&target));
    }
};
Graphics graphics;
HWND formEditor=nullptr;
int formEditorItem=-1;
Identity formEditorTab=0;
DomNodeId formEditorNode=0;
std::weak_ptr<net::Page> formEditorPage;
Identity selectionTab=0;
bool selectingText=false;
bool syncingFormEditor=false,dirtyFormEditor=false;
struct Run {
    DWRITE_TEXT_RANGE range;
    const Item* item;
    float objectWidth=0,objectHeight=0,baseline=0;
    float imageLeft=0,imageTop=0,imageWidth=0,imageHeight=0;
};
struct Line {
    float x,y,height,width;
    unsigned alignmentFlags;
    ComPtr<IDWriteTextLayout> layout;
    std::vector<Run> runs;
    std::wstring text;
};
struct Box {
    float x,y,width,height;
    const Item* style;
    bool expanded=false;
};
// Process the same stream for layout and tab order, including before first paint.
struct DisclosureVisibility {
    struct Scope {DomNodeId id;bool parentVisible,open;};
    std::vector<Scope> stack;
    bool visible=true;
    bool visit(const Item& item){
        if(item.detailsElement&&item.kind==Kind::Open){
            stack.push_back({item.domNodeId,visible,item.detailsOpen});
            visible=visible&&item.detailsOpen;
            return stack.back().parentVisible;
        }
        if(stack.empty())return visible;
        const auto& scope=stack.back();
        if(item.detailsElement&&item.kind==Kind::Close&&item.domNodeId==scope.id){
            visible=scope.parentVisible;
            stack.pop_back();
        }else if(item.summaryElement&&item.parentDomNodeId==scope.id){
            if(item.kind==Kind::Open)visible=scope.parentVisible;
            if(item.kind==Kind::Close){
                visible=scope.parentVisible&&scope.open;
                return scope.parentVisible;
            }
        }
        return visible;
    }
};
struct Frame {
    float x,width;
    size_t box;
    const Item* style;
    float contentHeight=-1,minHeight=0,maxHeight=1e9f,verticalEdges=0;
    unsigned columns=0,nextColumn=0;
    bool tableRtl=false;
    float rowTop=0,rowBottom=0;
    std::vector<size_t> cells{};
};
struct PaintClip {
    ID2D1RenderTarget* target=nullptr;
    bool active=false;
    PaintClip(ID2D1RenderTarget* renderTarget,const std::optional<D2D1_RECT_F>& rect):target(renderTarget){
        if(rect){target->PushAxisAlignedClip(*rect,D2D1_ANTIALIAS_MODE_ALIASED);active=true;}
    }
    ~PaintClip(){if(active)target->PopAxisAlignedClip();}
};
std::vector<unsigned> tableColumns(const Document& doc){
    struct Scope {size_t table;unsigned slots;bool row;};
    const auto noTable=doc.items.size();
    std::vector<unsigned> columns(doc.items.size());
    std::vector<Scope> stack{{noTable,0,false}};
    for(size_t i=0;i<doc.items.size();++i){
        const auto& item=doc.items[i];
        if(item.kind==Kind::Close){
            if(stack.size()>1)stack.pop_back();
        }else if(item.kind==Kind::Open){
            auto& parent=stack.back();
            if((item.flags&TableCell)&&parent.row&&parent.table!=noTable){
                parent.slots+=item.columnSpan;
                columns[parent.table]=std::max(columns[parent.table],parent.slots);
            }
            stack.push_back({item.flags&Table?i:parent.table,0,bool(item.flags&TableRow)});
        }
    }
    return columns;
}
float resolve(BoxLength length,float basis,float viewportWidth,float viewportHeight,float fallback){
    float value=length.value;
    switch(length.unit){
    case SizeUnit::Auto:return fallback;
    case SizeUnit::Pixels:break;
    case SizeUnit::Percent:if(basis<0)return fallback;value*=basis/100;break;
    case SizeUnit::ViewWidth:value*=viewportWidth/100;break;
    case SizeUnit::ViewHeight:value*=viewportHeight/100;break;
    }
    return std::clamp(value,0.f,8192.f);
}
bool firstStrongRtl(std::wstring_view text,bool inherited){
    WORD types[128];
    while(!text.empty()){
        int n=int(std::min<size_t>(text.size(),std::size(types)));
        if(!GetStringTypeW(CT_CTYPE2,text.data(),n,types))break;
        for(int i=0;i<n;++i){
            if(types[i]==C2_RIGHTTOLEFT)return true;
            if(types[i]==C2_LEFTTORIGHT)return false;
        }
        text.remove_prefix(n);
    }
    return inherited;
}
D2D1_COLOR_F rgba(unsigned c){return D2D1::ColorF(c&0xffffff,(c>>24)/255.f);}
std::wstring mapCase(std::wstring_view text,DWORD flags){
    if(text.empty()||text.size()>INT_MAX)return std::wstring(text);
    constexpr DWORD casing=LCMAP_LINGUISTIC_CASING;
    int needed=LCMapStringEx(LOCALE_NAME_INVARIANT,flags|casing,text.data(),int(text.size()),nullptr,0,nullptr,nullptr,0);
    if(needed<=0)return std::wstring(text);
    std::wstring result(size_t(needed),L'\0');
    int written=LCMapStringEx(LOCALE_NAME_INVARIANT,flags|casing,text.data(),int(text.size()),result.data(),needed,nullptr,nullptr,0);
    if(written<=0)return std::wstring(text);
    result.resize(size_t(written));
    return result;
}
std::wstring capitalizeText(std::wstring_view text){
    if(text.empty()||text.size()>INT_MAX)return std::wstring(text);
    std::vector<WORD> types(text.size());
    std::vector<WORD> marks(text.size());
    if(!GetStringTypeW(CT_CTYPE1,text.data(),int(text.size()),types.data()))return std::wstring(text);
    if(!GetStringTypeW(CT_CTYPE3,text.data(),int(text.size()),marks.data()))return std::wstring(text);
    std::wstring result;
    result.reserve(text.size());
    bool wordStart=true;
    for(size_t i=0;i<text.size();++i){
        WORD type=types[i];
        if(type&(C1_ALPHA|C1_DIGIT)){
            if(wordStart)result+=mapCase(text.substr(i,1),LCMAP_UPPERCASE);
            else result.push_back(text[i]);
            wordStart=false;
        }else{
            result.push_back(text[i]);
            if(!(marks[i]&(C3_NONSPACING|C3_DIACRITIC|C3_VOWELMARK|C3_LEXICAL)))wordStart=true;
        }
    }
    return result;
}
std::wstring transformedText(std::wstring text,TextTransform transform){
    if(transform==TextTransform::Uppercase)return mapCase(text,LCMAP_UPPERCASE);
    if(transform==TextTransform::Lowercase)return mapCase(text,LCMAP_LOWERCASE);
    if(transform==TextTransform::Capitalize)return capitalizeText(text);
    return text;
}
std::wstring displayText(const Document& doc,const Item& item){
    auto value=doc.read(item.text);
    std::wstring result;
    if(item.control==Control::Select&&!(item.flags&SelectOption)){
        if(item.flags&Multiple){
            bool first=true;
            for(const auto& option:doc.items){
                if(option.control!=Control::Select||!(option.flags&SelectOption)||
                   option.controlId!=item.controlId||!(option.flags&Checked))continue;
                if(!first)result+=L", ";
                result+=doc.read(option.text);
                first=false;
                if(result.size()>512){result.resize(509);result+=L"...";break;}
            }
        }else{
            auto current=doc.formSelections.find(item.domNodeId);
            bool found=false;
            if(current!=doc.formSelections.end())for(const auto& option:doc.items)
                if(option.domNodeId==current->second&&option.control==Control::Select&&
                   (option.flags&SelectOption)&&option.controlId==item.controlId){
                    result=doc.read(option.text);
                    found=true;
                    break;
                }
            if(!found)result=value;
        }
    }else if(item.control!=Control::Text)result=value;
    else if(auto current=doc.formValues.find(item.domNodeId);current==doc.formValues.end())result=value;
    else if(item.flags&Password)result.assign(current->second.size(),L'\u2022');
    else if(current->second.empty()&&(item.flags&Placeholder)&&item.controlId<doc.items.size())
        result=doc.read(doc.items[item.controlId].placeholder);
    else result=current->second;
    return transformedText(std::move(result),item.textTransform);
}
RangeState rangeParameters(const Document& doc,const Item& item){
    RangeState state;
    double value=0;
    if(::parseFiniteNumber(doc.read(item.minValue),value))state.minimum=value;
    if(::parseFiniteNumber(doc.read(item.maxValue),value))state.maximum=value;
    if(state.maximum<=state.minimum){
        state.maximum=std::nextafter(state.minimum,std::numeric_limits<double>::infinity());
        if(!std::isfinite(state.maximum)){
            state.maximum=state.minimum;
            state.minimum=std::nextafter(state.maximum,-std::numeric_limits<double>::infinity());
        }
    }
    auto stepText=doc.read(item.stepValue);
    state.anyStep=stepText.size()==3&&
        (stepText[0]==L'a'||stepText[0]==L'A')&&(stepText[1]==L'n'||stepText[1]==L'N')&&
        (stepText[2]==L'y'||stepText[2]==L'Y');
    if(state.anyStep){
        auto increment=std::abs(state.maximum/100-state.minimum/100);
        state.step=increment>0&&std::isfinite(increment)?increment:1;
    }else if(::parseFiniteNumber(stepText,value)&&value>0)state.step=value;
    double current=std::lerp(state.minimum,state.maximum,.5);
    if(auto stored=doc.formValues.find(item.domNodeId);stored!=doc.formValues.end()){
        if(::parseFiniteNumber(stored->second,value))current=value;
    }else if((item.flags&HasValue)&&::parseFiniteNumber(doc.read(item.value),value))current=value;
    current=std::clamp(current,state.minimum,state.maximum);
    if(!state.anyStep){
        long double steps=(static_cast<long double>(current)-state.minimum)/state.step;
        if(std::isfinite(steps))current=double(static_cast<long double>(state.minimum)+std::round(steps)*state.step);
    }
    state.value=std::clamp(current,state.minimum,state.maximum);
    return state;
}
std::wstring rangeNumberText(double value){
    char buffer[64]{};
    auto result=std::to_chars(buffer,buffer+sizeof(buffer),value,std::chars_format::general);
    if(result.ec!=std::errc{})return L"0";
    std::wstring text;
    for(auto at=buffer;at!=result.ptr;++at)text+=wchar_t(*at);
    return text;
}
Document* editingDocument(){
    auto tab=std::find_if(tabs.begin(),tabs.end(),[](const auto& candidate){return candidate.uid==formEditorTab;});
    if(tab==tabs.end()||!tab->response||!tab->response->document||tab->response!=formEditorPage.lock())return nullptr;
    auto* doc=tab->response->document.get();
    auto matches=[&](unsigned index){
        if(index>=doc->items.size())return false;
        const auto& item=doc->items[index];
        return item.domNodeId==formEditorNode&&item.kind==Kind::Open&&
               (item.control==Control::Text||item.control==Control::TextArea);
    };
    if(matches(doc->focusedControl))formEditorItem=int(doc->focusedControl);
    else if(!matches(unsigned(formEditorItem)))return nullptr;
    return doc;
}
void finishFormEditor(HWND window,bool reflow=true){
    auto doc=editingDocument();
    if(doc&&dirtyFormEditor&&reflow){
        doc->layout.reset();
        if(formEditorTab==tabs[active].uid)InvalidateRect(window,nullptr,FALSE);
    }
    dirtyFormEditor=false;
    formEditorItem=-1;
    formEditorTab=0;
    formEditorNode=0;
    formEditorPage.reset();
    if(formEditor&&IsWindow(formEditor))ShowWindow(formEditor,SW_HIDE);
}
LRESULT CALLBACK formEditProc(HWND child,UINT message,WPARAM wParam,LPARAM lParam,UINT_PTR,DWORD_PTR){
    auto style=GetWindowLongPtr(child,GWL_STYLE);
    if((message==WM_MOUSEWHEEL||message==WM_MOUSEHWHEEL)&&!(style&ES_MULTILINE))
        return SendMessage(GetParent(child),message,wParam,lParam);
    if(message==WM_KEYDOWN&&wParam==VK_ESCAPE){
        SetFocus(GetParent(child));
        return 0;
    }
    if(message==WM_KEYDOWN&&wParam==VK_RETURN&&!(style&ES_MULTILINE)){
        auto window=GetParent(child);
        if(auto doc=editingDocument();doc&&formEditorTab==tabs[active].uid)
            ::submitFormOnEnter(window,*doc,formEditorItem);
        return 0;
    }
    if(message==WM_MOUSEMOVE&&full)cancelHide(GetParent(child));
    return DefSubclassProc(child,message,wParam,lParam);
}
void positionFormEditor(const Tab& tab,const Layout& layout);
}

namespace {
class ImageInlineObject final : public IDWriteInlineObject {
    std::atomic<ULONG> references{1};
    DWRITE_INLINE_OBJECT_METRICS metrics{};
public:
    ImageInlineObject(float width,float height,float baseline){
        metrics={std::max(0.f,width),std::max(0.f,height),std::clamp(baseline,0.f,std::max(0.f,height)),FALSE};
    }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id,void** output) override{
        if(!output)return E_POINTER;
        *output=nullptr;
        if(IsEqualIID(id,IID_IUnknown)||IsEqualIID(id,__uuidof(IDWriteInlineObject))){
            *output=static_cast<IDWriteInlineObject*>(this);
            AddRef();
            return S_OK;
        }
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override{return references.fetch_add(1,std::memory_order_relaxed)+1;}
    ULONG STDMETHODCALLTYPE Release() override{
        auto count=references.fetch_sub(1,std::memory_order_acq_rel)-1;
        if(!count)delete this;
        return count;
    }
    HRESULT STDMETHODCALLTYPE Draw(void*,IDWriteTextRenderer*,FLOAT,FLOAT,BOOL,BOOL,IUnknown*) override{return S_OK;}
    HRESULT STDMETHODCALLTYPE GetMetrics(DWRITE_INLINE_OBJECT_METRICS* value) override{
        if(!value)return E_POINTER;
        *value=metrics;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetOverhangMetrics(DWRITE_OVERHANG_METRICS* value) override{
        if(!value)return E_POINTER;
        *value={};
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetBreakConditions(DWRITE_BREAK_CONDITION* before,DWRITE_BREAK_CONDITION* after) override{
        if(!before||!after)return E_POINTER;
        *before=DWRITE_BREAK_CONDITION_CAN_BREAK;
        *after=DWRITE_BREAK_CONDITION_CAN_BREAK;
        return S_OK;
    }
};
void drawFittedImage(ID2D1RenderTarget* target,ID2D1Bitmap* bitmap,D2D1_RECT_F rect,const Item& style){
    float width=rect.right-rect.left,height=rect.bottom-rect.top;
    if(width<=0||height<=0)return;
    if(style.objectFit==ObjectFit::Fill){target->DrawBitmap(bitmap,rect,1.f,D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);return;}
    auto source=bitmap->GetSize();
    float scaleX=width/std::max(1.f,source.width),scaleY=height/std::max(1.f,source.height);
    float factor=style.objectFit==ObjectFit::Contain?std::min(scaleX,scaleY):std::max(scaleX,scaleY);
    float drawWidth=source.width*factor,drawHeight=source.height*factor;
    float x=style.objectFromRight?rect.right-drawWidth-style.objectOffsetX:
        rect.left+(width-drawWidth)*style.objectPositionX+style.objectOffsetX;
    float y=style.objectFromBottom?rect.bottom-drawHeight-style.objectOffsetY:
        rect.top+(height-drawHeight)*style.objectPositionY+style.objectOffsetY;
    auto destination=D2D1::RectF(x,y,x+drawWidth,y+drawHeight);
    if(style.objectFit==ObjectFit::Cover)target->PushAxisAlignedClip(rect,D2D1_ANTIALIAS_MODE_ALIASED);
    target->DrawBitmap(bitmap,destination,1.f,D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
    if(style.objectFit==ObjectFit::Cover)target->PopAxisAlignedClip();
}
}

struct Layout {
    struct GradientKey {
        std::array<unsigned,gradientStopLimit> colors{};
        std::array<float,gradientStopLimit> positions{};
        unsigned count=0;
        bool repeating=false;
        bool operator==(const GradientKey&) const=default;
    };
    struct GradientHash {
        size_t operator()(const GradientKey& key) const noexcept {
            auto hash=std::hash<unsigned>{}(key.count);
            hash^=std::hash<bool>{}(key.repeating)+0x9e3779b9+(hash<<6)+(hash>>2);
            for(unsigned i=0;i<key.count;++i){
                hash^=std::hash<unsigned>{}(key.colors[i])+0x9e3779b9+(hash<<6)+(hash>>2);
                hash^=std::hash<float>{}(key.positions[i])+0x9e3779b9+(hash<<6)+(hash>>2);
            }
            return hash;
        }
    };
    float width=0,height=0,viewportHeight=0,scale=1;
    bool orderedLines=true;
    unsigned generation=0,paper=0xffffffff;
    std::vector<Box> boxes;
    std::vector<Line> lines;
    std::unordered_map<DomNodeId,D2D1_RECT_F> overflowClips;
    ComPtr<IDWriteTextFormat> truncated;
    std::unordered_map<unsigned,ComPtr<ID2D1SolidColorBrush>> colors;
    std::unordered_map<GradientKey,ComPtr<ID2D1GradientStopCollection>,GradientHash> gradients;
    std::unordered_map<std::wstring,ComPtr<ID2D1Bitmap>> imageBitmaps;
    std::unordered_map<std::wstring,std::array<ComPtr<ID2D1BitmapBrush>,3>> backgroundBrushes;

    void indexOverflowClips(){
        overflowClips.clear();
        for(const auto& box:boxes)if(box.style->overflowClip&&box.style->domNodeId){
            const float edge=std::max(0.f,float(box.style->border));
            overflowClips.try_emplace(box.style->domNodeId,D2D1::RectF(
                box.x+edge,box.y+edge,std::max(box.x+edge,box.x+box.width-edge),
                std::max(box.y+edge,box.y+box.height-edge)));
        }
    }
    std::optional<D2D1_RECT_F> clipBounds(const Document& doc,DomNodeId id,bool includeSelf=false) const{
        std::optional<D2D1_RECT_F> result;
        auto node=doc.domNode(id);
        if(!node)return result;
        auto current=includeSelf?id:node->parent;
        for(unsigned depth=0;current&&depth<=domDepthLimit;++depth){
            if(auto clip=overflowClips.find(current);clip!=overflowClips.end()){
                if(!result)result=clip->second;
                else{
                    result->left=std::max(result->left,clip->second.left);
                    result->top=std::max(result->top,clip->second.top);
                    result->right=std::max(result->left,std::min(result->right,clip->second.right));
                    result->bottom=std::max(result->top,std::min(result->bottom,clip->second.bottom));
                }
            }
            auto parent=doc.domNode(current);
            if(!parent)break;
            current=parent->parent;
        }
        return result;
    }
    bool pointVisible(const Document& doc,DomNodeId id,float x,float y,bool includeSelf=false) const{
        auto clip=clipBounds(doc,id,includeSelf);
        return !clip||(x>=clip->left&&x<clip->right&&y>=clip->top&&y<clip->bottom);
    }

    ID2D1SolidColorBrush* brush(unsigned value){
        auto& b=colors[value];
        if(!b)graphics.target->CreateSolidColorBrush(rgba(value),b.GetAddressOf());
        return b.Get();
    }
    ComPtr<ID2D1GradientStopCollection> gradientStops(const Item& style){
        GradientKey key;
        key.count=std::clamp(style.gradientStopCount,2u,gradientStopLimit);
        key.repeating=style.backgroundKind==BackgroundKind::LinearGradient&&style.gradientRepeating;
        std::copy_n(style.gradientColors.begin(),key.count,key.colors.begin());
        std::copy_n(style.gradientPositions.begin(),key.count,key.positions.begin());
        if(auto cached=gradients.find(key);cached!=gradients.end())return cached->second;
        std::array<D2D1_GRADIENT_STOP,gradientStopLimit> values{};
        for(unsigned i=0;i<key.count;++i)values[i]={key.positions[i],rgba(key.colors[i])};
        ComPtr<ID2D1GradientStopCollection> stops;
        auto extend=key.repeating?D2D1_EXTEND_MODE_WRAP:D2D1_EXTEND_MODE_CLAMP;
        if(SUCCEEDED(graphics.target->CreateGradientStopCollection(values.data(),key.count,D2D1_GAMMA_2_2,extend,
                                                                   stops.GetAddressOf()))&&gradients.size()<256)
            gradients.emplace(key,stops);
        return stops;
    }
    ID2D1BitmapBrush* backgroundBrush(const std::wstring& url,BackgroundRepeat repeat){
        auto bitmap=imageBitmaps.find(url);
        if(bitmap==imageBitmaps.end())return nullptr;
        const unsigned index=repeat==BackgroundRepeat::Horizontal?1:repeat==BackgroundRepeat::Vertical?2:0;
        auto& value=backgroundBrushes[url][index];
        if(!value){
            auto modeX=repeat==BackgroundRepeat::Vertical?D2D1_EXTEND_MODE_CLAMP:D2D1_EXTEND_MODE_WRAP;
            auto modeY=repeat==BackgroundRepeat::Horizontal?D2D1_EXTEND_MODE_CLAMP:D2D1_EXTEND_MODE_WRAP;
            auto properties=D2D1::BitmapBrushProperties(modeX,modeY,
                                                        D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
            graphics.target->CreateBitmapBrush(bitmap->second.Get(),properties,value.GetAddressOf());
        }
        return value.Get();
    }
    bool sameInput(const Document& a,const Document& b) const{
        if(a.text!=b.text||a.items!=b.items||a.formValues!=b.formValues||a.formSelections!=b.formSelections||
           a.meta.limited!=b.meta.limited||a.focusedControl!=b.focusedControl||a.focusedLink!=b.focusedLink||
           a.focusedNode!=b.focusedNode||a.hasSelection!=b.hasSelection||a.selectionAnchor.item!=b.selectionAnchor.item||
           a.selectionAnchor.offset!=b.selectionAnchor.offset||a.selectionFocus.item!=b.selectionFocus.item||
           a.selectionFocus.offset!=b.selectionFocus.offset||a.findQuery!=b.findQuery||a.findActive!=b.findActive||
           a.images.size()!=b.images.size())return false;
        for(const auto& [url,image]:a.images){
            auto other=b.images.find(url);
            if(other==b.images.end()||other->second!=image)return false;
        }
        return true;
    }
    std::shared_ptr<Layout> rebindItems(const Document& previous,const Document& current) const{
        if(previous.items.size()!=current.items.size())return {};
        auto copy=std::make_shared<Layout>(*this);
        bool valid=true;
        auto rebind=[&](const Item* item)->const Item*{
            if(!item)return nullptr;
            if(previous.items.empty()){valid=false;return nullptr;}
            const auto begin=reinterpret_cast<std::uintptr_t>(previous.items.data());
            const auto address=reinterpret_cast<std::uintptr_t>(item);
            const auto offset=address-begin;
            const auto bytes=previous.items.size()*sizeof(Item);
            if(address<begin||offset>=bytes||offset%sizeof(Item)){valid=false;return nullptr;}
            const auto index=size_t(offset/sizeof(Item));
            if(index>=current.items.size()){valid=false;return nullptr;}
            return &current.items[index];
        };
        for(auto& box:copy->boxes)box.style=rebind(box.style);
        for(auto& line:copy->lines)for(auto& run:line.runs)run.item=rebind(run.item);
        return valid?copy:std::shared_ptr<Layout>{};
    }
    void paintBackgroundImage(const Document& doc,const Item& style,D2D1_RECT_F rect){
        if(!style.backgroundImage.length)return;
        auto url=std::wstring(doc.read(style.backgroundImage));
        if(auto fragment=url.find(L'#');fragment!=url.npos)url.resize(fragment);
        auto bitmap=imageBitmaps.find(url);
        if(bitmap==imageBitmaps.end())return;
        auto source=bitmap->second->GetSize();
        if(source.width<=0||source.height<=0)return;
        float scaleX=1.f,scaleY=1.f;
        if(style.backgroundSize!=BackgroundSize::Auto){
            float width=(rect.right-rect.left)/source.width,height=(rect.bottom-rect.top)/source.height;
            if(style.backgroundSize==BackgroundSize::Cover||style.backgroundSize==BackgroundSize::Contain){
                float scale=style.backgroundSize==BackgroundSize::Cover?std::max(width,height):std::min(width,height);
                scaleX=scaleY=std::max(0.f,scale);
            }else{
                auto resolve=[](BoxLength length,float basis,float natural){
                    if(length.unit==SizeUnit::Auto)return natural;
                    if(length.unit==SizeUnit::Percent)return basis*length.value/100.f;
                    return length.value;
                };
                float desiredWidth=resolve(style.backgroundWidth,rect.right-rect.left,source.width);
                float desiredHeight=resolve(style.backgroundHeight,rect.bottom-rect.top,source.height);
                bool autoWidth=style.backgroundWidth.unit==SizeUnit::Auto;
                bool autoHeight=style.backgroundHeight.unit==SizeUnit::Auto;
                if(autoWidth&&!autoHeight)desiredWidth=desiredHeight*source.width/source.height;
                if(autoHeight&&!autoWidth)desiredHeight=desiredWidth*source.height/source.width;
                scaleX=std::max(0.f,desiredWidth/source.width);
                scaleY=std::max(0.f,desiredHeight/source.height);
            }
        }
        float width=source.width*scaleX,height=source.height*scaleY;
        float x=style.backgroundFromRight?rect.right-width-style.backgroundOffsetX:
            rect.left+(rect.right-rect.left-width)*style.backgroundPositionX+style.backgroundOffsetX;
        float y=style.backgroundFromBottom?rect.bottom-height-style.backgroundOffsetY:
            rect.top+(rect.bottom-rect.top-height)*style.backgroundPositionY+style.backgroundOffsetY;
        if(style.backgroundRepeat!=BackgroundRepeat::None){
            if(auto tiled=backgroundBrush(url,style.backgroundRepeat)){
                tiled->SetTransform(D2D1::Matrix3x2F(scaleX,0,0,scaleY,x,y));
                auto fill=rect;
                if(style.backgroundRepeat==BackgroundRepeat::Horizontal){
                    fill.top=std::max(fill.top,y);
                    fill.bottom=std::min(fill.bottom,y+height);
                }else if(style.backgroundRepeat==BackgroundRepeat::Vertical){
                    fill.left=std::max(fill.left,x);
                    fill.right=std::min(fill.right,x+width);
                }
                if(fill.right>fill.left&&fill.bottom>fill.top)graphics.target->FillRectangle(fill,tiled);
            }
            return;
        }
        auto target=graphics.target.Get();
        target->PushAxisAlignedClip(rect,D2D1_ANTIALIAS_MODE_ALIASED);
        target->DrawBitmap(bitmap->second.Get(),D2D1::RectF(x,y,x+width,y+height),
                           1.f,D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
        target->PopAxisAlignedClip();
    }
    void fillBackground(const Item& style,D2D1_RECT_F rect){
        auto target=graphics.target.Get();
        if(style.backgroundKind==BackgroundKind::LinearGradient||style.backgroundKind==BackgroundKind::RadialGradient){
            if(style.background)if(auto solid=brush(style.background))target->FillRectangle(rect,solid);
            float width=rect.right-rect.left,height=rect.bottom-rect.top;
            if(width<=0||height<=0)return;
            auto stops=gradientStops(style);
            if(!stops)return;
            if(style.backgroundKind==BackgroundKind::LinearGradient){
                constexpr float radians=3.14159265358979323846f/180.f;
                float angle=style.gradientAngle;
                if(style.gradientDirection!=GradientDirection::Angle){
                    const float corner=std::atan2(width,height)/radians;
                    switch(style.gradientDirection){
                    case GradientDirection::TopRight:angle=corner;break;
                    case GradientDirection::BottomRight:angle=180.f-corner;break;
                    case GradientDirection::BottomLeft:angle=180.f+corner;break;
                    case GradientDirection::TopLeft:angle=360.f-corner;break;
                    case GradientDirection::Angle:break;
                    }
                }
                angle*=radians;
                float dx=std::sin(angle),dy=-std::cos(angle);
                float radius=(std::abs(dx)*width+std::abs(dy)*height)*.5f;
                auto center=D2D1::Point2F((rect.left+rect.right)*.5f,(rect.top+rect.bottom)*.5f);
                auto start=D2D1::Point2F(center.x-dx*radius,center.y-dy*radius);
                auto end=D2D1::Point2F(center.x+dx*radius,center.y+dy*radius);
                auto properties=D2D1::LinearGradientBrushProperties(start,end);
                ComPtr<ID2D1LinearGradientBrush> gradient;
                if(SUCCEEDED(target->CreateLinearGradientBrush(properties,stops.Get(),gradient.GetAddressOf())))
                    target->FillRectangle(rect,gradient.Get());
            }else{
                float x=style.radialFromRight?rect.right-style.radialOffsetX:
                    rect.left+width*style.radialCenterX+style.radialOffsetX;
                float y=style.radialFromBottom?rect.bottom-style.radialOffsetY:
                    rect.top+height*style.radialCenterY+style.radialOffsetY;
                float radiusX=style.radialRadiusX,radiusY=style.radialRadiusY;
                if(!style.radialExplicitRadius){
                    float farX=std::max(x-rect.left,rect.right-x),farY=std::max(y-rect.top,rect.bottom-y);
                    if(style.radialEllipse){
                        constexpr float sqrtTwo=1.4142135623730950488f;
                        radiusX=farX*sqrtTwo;radiusY=farY*sqrtTwo;
                    }else radiusX=radiusY=std::hypot(farX,farY);
                }
                auto center=D2D1::Point2F(x,y);
                auto properties=D2D1::RadialGradientBrushProperties(center,D2D1::Point2F(0.f,0.f),radiusX,radiusY);
                ComPtr<ID2D1RadialGradientBrush> gradient;
                if(SUCCEEDED(target->CreateRadialGradientBrush(properties,stops.Get(),gradient.GetAddressOf())))
                    target->FillRectangle(rect,gradient.Get());
            }
        }else if(style.background){
            if(auto solid=brush(style.background))target->FillRectangle(rect,solid);
        }
    }
    void build(const Document& doc,float available,float visibleHeight,float factor,const Document* previous){
        width=available;viewportHeight=visibleHeight;scale=factor;generation=graphics.generation;
        if(!graphics.documentFormat){
            if(FAILED(graphics.write->CreateTextFormat(L"Segoe UI",nullptr,DWRITE_FONT_WEIGHT_NORMAL,
                DWRITE_FONT_STYLE_NORMAL,DWRITE_FONT_STRETCH_NORMAL,16,L"fa-IR",&graphics.documentFormat)))return;
            graphics.documentFormat->SetWordWrapping(DWRITE_WORD_WRAPPING_WRAP);
        }
        auto format=graphics.documentFormat.Get();
        if(doc.meta.limited)truncated=graphics.documentFormat;
        std::vector<unsigned> columnsByItem;
        std::vector<Frame> stack{{0,width,0,nullptr}};
        float y=0,extent=0;
        std::wstring text;
        std::vector<Run> spans;
        constexpr unsigned appearance=Bold|Italic|Underline|Placeholder;
        auto effectiveColor=[](const Document& owner,const Item& item){
            unsigned color=item.color;
            if((item.flags&Placeholder)&&item.controlId<owner.items.size())
                if(auto value=owner.formValues.find(item.domNodeId);value!=owner.formValues.end()&&!value->second.empty())
                    color=owner.items[item.controlId].color;
            return color;
        };
        auto lineKey=[&](const Document& owner,std::wstring_view lineText,float lineWidth,unsigned flags,const std::vector<Run>& runs){
            std::uint64_t hash=0xcbf29ce484222325ull;
            auto mix=[&](std::uint64_t value){hash^=value+0x9e3779b97f4a7c15ull+(hash<<6)+(hash>>2);};
            mix(std::hash<std::wstring_view>{}(lineText));mix(std::hash<float>{}(lineWidth));mix(flags);mix(runs.size());
            for(const auto& run:runs){
                const auto& item=*run.item;
                mix(item.domNodeId);mix(unsigned(item.kind));mix(run.range.startPosition);mix(run.range.length);
                mix(item.size);mix(effectiveColor(owner,item));mix(item.flags&appearance);
                mix(item.strikeThrough);mix(item.overline);
                mix(std::hash<float>{}(item.letterSpacing));
                mix(std::hash<float>{}(item.wordSpacing));
                mix(item.fontWeight);
                mix(item.fontStretch);
                mix(unsigned(item.fontStyle));
                mix(unsigned(item.textTransform));
                mix(unsigned(item.whiteSpace));
                mix(unsigned(item.fontVariantCaps));
                mix(item.fontFeatureOn);mix(item.fontFeatureOff);
                mix(unsigned(item.lineHeightKind));mix(std::hash<float>{}(item.lineHeight));
                mix(std::hash<std::wstring>{}(displayText(owner,item)));
                mix(std::hash<std::wstring_view>{}(owner.read(item.font)));
            }
            return hash;
        };
        std::unordered_multimap<std::uint64_t,size_t> previousLines;
        std::vector<unsigned char> previousLineUsed;
        if(previous&&previous->layout){
            const auto& oldLines=previous->layout->lines;
            previousLines.reserve(oldLines.size());
            previousLineUsed.resize(oldLines.size());
            for(size_t i=0;i<oldLines.size();++i){
                const auto& line=oldLines[i];
                if(std::any_of(line.runs.begin(),line.runs.end(),[](const Run& run){return run.item->kind==Kind::Image;}))continue;
                previousLines.emplace(lineKey(*previous,line.text,line.width,line.alignmentFlags,line.runs),i);
            }
        }
        auto flush=[&]{
            if(text.empty())return;
            auto& frame=stack.back();
            constexpr unsigned alignment=Rtl|AutoDirection|Center|Left|Right|AlignEnd|Justify;
            auto flags=(frame.style?frame.style->flags:spans.front().item->flags)&alignment;
            Line line{frame.x,y,0,frame.width,flags,{},{},{}};
            // Reuse any unchanged shaped line, even after earlier DOM nodes move it.
            bool hasImage=std::any_of(spans.begin(),spans.end(),[](const Run& run){return run.item->kind==Kind::Image;});
            if(previous&&previous->layout&&!hasImage){
                auto key=lineKey(doc,text,frame.width,flags,spans);
                auto [first,last]=previousLines.equal_range(key);
                for(auto candidate=first;candidate!=last;++candidate){
                    auto oldIndex=candidate->second;
                    if(previousLineUsed[oldIndex])continue;
                    const auto& old=previous->layout->lines[oldIndex];
                    bool same=old.text==text&&old.width==frame.width&&old.alignmentFlags==flags&&old.runs.size()==spans.size();
                    for(size_t i=0;same&&i<spans.size();++i){
                        const auto& oldRun=old.runs[i];
                        const auto& currentRun=spans[i];
                        const auto& a=*oldRun.item;
                        const auto& b=*currentRun.item;
                        same=oldRun.range.startPosition==currentRun.range.startPosition&&
                            oldRun.range.length==currentRun.range.length&&a.domNodeId==b.domNodeId&&
                            a.kind!=Kind::Image&&b.kind!=Kind::Image&&a.kind==b.kind&&a.size==b.size&&
                            effectiveColor(*previous,a)==effectiveColor(doc,b)&&
                            (a.flags&appearance)==(b.flags&appearance)&&
                            a.strikeThrough==b.strikeThrough&&
                            a.overline==b.overline&&
                            a.letterSpacing==b.letterSpacing&&
                            a.wordSpacing==b.wordSpacing&&
                            a.fontWeight==b.fontWeight&&
                            a.fontStretch==b.fontStretch&&
                            a.fontStyle==b.fontStyle&&
                            a.textTransform==b.textTransform&&
                            a.whiteSpace==b.whiteSpace&&
                            a.fontVariantCaps==b.fontVariantCaps&&
                            a.fontFeatureOn==b.fontFeatureOn&&a.fontFeatureOff==b.fontFeatureOff&&
                            a.lineHeightKind==b.lineHeightKind&&a.lineHeight==b.lineHeight&&
                            displayText(*previous,a)==displayText(doc,b)&&previous->read(a.font)==doc.read(b.font);
                    }
                    if(same){
                        line.layout=old.layout;
                        line.height=old.height;
                        previousLineUsed[oldIndex]=1;
                        break;
                    }
                }
            }
            if(!line.layout&&SUCCEEDED(graphics.write->CreateTextLayout(text.data(),UINT32(text.size()),format,
                std::max(1.f,frame.width),1000000.f,&line.layout))){
                auto layout=line.layout.Get();
                ComPtr<IDWriteTextLayout1> spacing;
                if(std::any_of(spans.begin(),spans.end(),[](const Run& run){
                    return run.item->letterSpacing!=0||run.item->wordSpacing!=0;
                }))line.layout.As(&spacing);
                bool noWrap=!spans.empty()&&std::all_of(spans.begin(),spans.end(),[](const Run& run){
                    return run.item->whiteSpace==WhiteSpaceMode::NoWrap||run.item->whiteSpace==WhiteSpaceMode::Pre;
                });
                if(noWrap)layout->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
                bool rtl=flags&Rtl;
                if(flags&AutoDirection)rtl=firstStrongRtl(text,rtl);
                layout->SetReadingDirection(rtl?DWRITE_READING_DIRECTION_RIGHT_TO_LEFT:DWRITE_READING_DIRECTION_LEFT_TO_RIGHT);
                if(flags&Center)layout->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
                else if(flags&Justify)layout->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_JUSTIFIED);
                else if((flags&AlignEnd)||(rtl&&(flags&Left))||(!rtl&&(flags&Right)))layout->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_TRAILING);
                for(auto& run:spans){
                    auto& style=*run.item;
                    auto range=run.range;
                    if(style.kind==Kind::Image){
                        auto object=new ImageInlineObject(run.objectWidth,run.objectHeight,run.baseline);
                        layout->SetInlineObject(object,range);
                        object->Release();
                        continue;
                    }
                    if(auto font=doc.read(style.font);!font.empty()&&font.size()<=80)
                        layout->SetFontFamilyName(std::wstring(font).c_str(),range);
                    layout->SetFontSize(float(style.size),range);
                    if(spacing&&style.letterSpacing!=0){
                        const float half=style.letterSpacing*.5f;
                        spacing->SetCharacterSpacing(half,half,0.f,range);
                    }
                    if(spacing&&style.wordSpacing!=0){
                        const float half=(style.wordSpacing+style.letterSpacing)*.5f;
                        const UINT32 start=range.startPosition;
                        const UINT32 textLength=UINT32(text.size());
                        if(start<textLength){
                            const UINT32 end=start+std::min(range.length,textLength-start);
                            for(UINT32 at=start;at<end;){
                                if(text[at]!=L' '){++at;continue;}
                                const UINT32 spaceStart=at++;
                                while(at<end&&text[at]==L' ')++at;
                                spacing->SetCharacterSpacing(half,half,0.f,{spaceStart,at-spaceStart});
                            }
                        }
                    }
                    const unsigned weight=std::clamp(std::max(style.fontWeight,(style.flags&Bold)?700u:1u),1u,999u);
                    if(weight!=DWRITE_FONT_WEIGHT_NORMAL)
                        layout->SetFontWeight(static_cast<DWRITE_FONT_WEIGHT>(weight),range);
                    layout->SetFontStretch(static_cast<DWRITE_FONT_STRETCH>(std::clamp(style.fontStretch,1u,9u)),range);
                    if(auto variant=graphics.typography(style.fontVariantCaps,style.fontFeatureOn,style.fontFeatureOff))
                        layout->SetTypography(variant,range);
                    if(style.fontStyle==FontStyle::Italic)layout->SetFontStyle(DWRITE_FONT_STYLE_ITALIC,range);
                    else if(style.fontStyle==FontStyle::Oblique)layout->SetFontStyle(DWRITE_FONT_STYLE_OBLIQUE,range);
                    if(style.flags&Underline)layout->SetUnderline(TRUE,range);
                    if(style.strikeThrough)layout->SetStrikethrough(TRUE,range);
                    unsigned color=style.color;
                    if((style.flags&Placeholder)&&style.controlId<doc.items.size())
                        if(auto value=doc.formValues.find(style.domNodeId);value!=doc.formValues.end()&&!value->second.empty())
                            color=doc.items[style.controlId].color;
                    if(auto b=brush(color))layout->SetDrawingEffect(b,range);
                }
                float requestedLineHeight=0.f;
                bool explicitLineHeight=false,hasNormalLineHeight=false;
                for(const auto& run:spans){
                    const auto& style=*run.item;
                    if(style.lineHeightKind==LineHeightKind::Normal){hasNormalLineHeight=true;continue;}
                    const float requested=style.lineHeightKind==LineHeightKind::Number?
                        style.lineHeight*float(style.size):style.lineHeight;
                    requestedLineHeight=std::max(requestedLineHeight,std::min(requested,8192.f));
                    explicitLineHeight=true;
                }
                if(explicitLineHeight){
                    UINT32 metricCount=0;
                    layout->GetLineMetrics(nullptr,0,&metricCount);
                    if(metricCount){
                        std::vector<DWRITE_LINE_METRICS> lineMetrics(metricCount);
                        if(SUCCEEDED(layout->GetLineMetrics(lineMetrics.data(),metricCount,&metricCount))&&!lineMetrics.empty()){
                            const float naturalHeight=lineMetrics.front().height;
                            const float targetHeight=hasNormalLineHeight?
                                std::max(naturalHeight,requestedLineHeight):requestedLineHeight;
                            if(targetHeight>0&&(!hasNormalLineHeight||targetHeight>naturalHeight)){
                                const float baseline=std::clamp(lineMetrics.front().baseline+
                                    (targetHeight-naturalHeight)*.5f,0.f,targetHeight);
                                layout->SetLineSpacing(DWRITE_LINE_SPACING_METHOD_UNIFORM,targetHeight,baseline);
                            }
                        }
                    }
                }
                DWRITE_TEXT_METRICS metrics{};
                layout->GetMetrics(&metrics);
                line.height=metrics.height;
            }
            if(line.layout){
                y+=line.height;
                extent=std::max(extent,y);
                if(!lines.empty()&&lines.back().y+lines.back().height>line.y)orderedLines=false;
                line.runs=std::move(spans);
                line.text=std::move(text);
                lines.push_back(std::move(line));
            }
            text.clear();spans.clear();
        };
        auto close=[&]{
            if(stack.size()==1)return;
            auto frame=std::move(stack.back());stack.pop_back();
            auto& s=*frame.style;
            auto& box=boxes[frame.box];
            float content=frame.contentHeight;
            if(s.flags&TableRow){
                y=std::max(y,frame.rowBottom);
                content=std::max(content,y-frame.rowTop);
                for(auto cellIndex:frame.cells){
                    auto& cell=boxes[cellIndex];
                    cell.height=std::max(cell.height,frame.rowTop+content-cell.y);
                }
            }
            if(content<0)content=std::clamp(y-box.y-s.padding[0]-s.border,frame.minHeight,frame.maxHeight);
            box.height=content+frame.verticalEdges;
            extent=std::max(extent,box.y+box.height);
            y=box.y+box.height+s.margin[2];
            auto& parent=stack.back();
            if((s.flags&TableCell)&&parent.style&&(parent.style->flags&TableRow))
                parent.rowBottom=std::max(parent.rowBottom,y);
        };
        DisclosureVisibility disclosure;
        size_t used=0;
        std::unordered_set<unsigned> replacedTextareas;
        for(size_t index=0;index<doc.items.size();++index){
            const auto& s=doc.items[index];
            if(!disclosure.visit(s))continue;
            const bool imageElement=s.image.length||s.imageAlt.length;
            if(s.kind==Kind::Image){
                if(used>=charLimit)break;
                auto& frame=stack.back();
                float intrinsicWidth=300.f,intrinsicHeight=150.f;
                if(s.image.length)if(auto image=doc.images.find(std::wstring(doc.read(s.image)));image!=doc.images.end()&&image->second){
                    intrinsicWidth=float(image->second->width);
                    intrinsicHeight=float(image->second->height);
                }
                float horizontalEdges=float(2*s.border+s.padding[1]+s.padding[3]);
                float verticalEdges=float(2*s.border+s.padding[0]+s.padding[2]);
                float widthEdges=s.flags&BorderBox?horizontalEdges:0.f;
                auto bound=[&](BoxLength length,float basis,float fallback){return resolve(length,basis,width,viewportHeight,fallback);};
                float minWidth=std::max(0.f,bound(s.minWidth,frame.width,0.f)-widthEdges);
                float maxWidth=std::max(minWidth,bound(s.maxWidth,frame.width,1e9f)-widthEdges);
                float availableWidth=std::max(0.f,frame.width-s.margin[1]-s.margin[3]-horizontalEdges);
                float specifiedWidth=bound(s.width,frame.width,-1.f);
                float heightEdges=s.flags&BorderBox?verticalEdges:0.f;
                float specifiedHeight=bound(s.height,frame.contentHeight,-1.f);
                float contentWidth=specifiedWidth<0?
                    (specifiedHeight<0?std::min(intrinsicWidth,availableWidth):
                     intrinsicWidth*std::max(0.f,specifiedHeight-heightEdges)/std::max(1.f,intrinsicHeight)):
                    std::max(0.f,specifiedWidth-widthEdges);
                contentWidth=std::clamp(contentWidth,minWidth,maxWidth);
                float minHeight=std::max(0.f,bound(s.minHeight,frame.contentHeight,0.f)-heightEdges);
                float maxHeight=std::max(minHeight,bound(s.maxHeight,frame.contentHeight,1e9f)-heightEdges);
                float naturalHeight=intrinsicHeight*contentWidth/std::max(1.f,intrinsicWidth);
                float contentHeight=specifiedHeight<0?naturalHeight:std::max(0.f,specifiedHeight-heightEdges);
                contentHeight=std::clamp(contentHeight,minHeight,maxHeight);
                Run run{{UINT32(text.size()),1},&s};
                run.objectWidth=s.margin[3]+contentWidth+horizontalEdges+s.margin[1];
                run.objectHeight=s.margin[0]+contentHeight+verticalEdges+s.margin[2];
                run.baseline=s.margin[0]+contentHeight+verticalEdges;
                run.imageLeft=s.margin[3]+s.border+s.padding[3];
                run.imageTop=s.margin[0]+s.border+s.padding[0];
                run.imageWidth=contentWidth;
                run.imageHeight=contentHeight;
                spans.push_back(run);
                text.push_back(L'\ufffc');
                ++used;
                continue;
            }
            if(s.kind==Kind::Text||s.kind==Kind::Break){
                if(s.flags&SelectOption)continue;
                if(s.control==Control::TextArea&&s.controlId<doc.items.size()){
                    auto current=doc.formValues.find(doc.items[s.controlId].domNodeId);
                    if(current!=doc.formValues.end()){
                        if(!replacedTextareas.insert(s.controlId).second)continue;
                        if(current->second.empty())continue;
                        spans.push_back({{UINT32(text.size()),UINT32(current->second.size())},&s});
                        text+=current->second;
                        used+=current->second.size();
                        if(used>charLimit)break;
                        continue;
                    }
                }
                // Bound expansion even if a compromised child repeats a span.
                auto rendered=s.kind==Kind::Break?std::wstring(L"\n"):displayText(doc,s);
                std::wstring_view piece=rendered;
                if(piece.empty())continue;
                used+=piece.size();
                if(used>charLimit)break;
                spans.push_back({{UINT32(text.size()),UINT32(piece.size())},&s});
                text+=piece;
                continue;
            }
            flush();
            if(s.kind==Kind::Close){close();continue;}
            if(s.kind!=Kind::Open||stack.size()>web::domDepthLimit+2)break;
            auto& parent=stack.back();
            if(stack.size()<=2&&s.backgroundKind==BackgroundKind::Solid&&s.background)paper=s.background;
            float edges=float(2*s.border+s.padding[1]+s.padding[3]);
            float outer=parent.width-s.margin[1]-s.margin[3];
            const bool borderBox=s.flags&BorderBox;
            auto bound=[&](BoxLength length,float basis,float fallback){
                return resolve(length,basis,width,viewportHeight,fallback);
            };
            float widthEdges=borderBox?edges:0.f;
            float minWidth=std::max(0.f,bound(s.minWidth,parent.width,0.f)-widthEdges);
            float maxWidth=std::max(minWidth,bound(s.maxWidth,parent.width,1e9f)-widthEdges);
            float intrinsicWidth=300.f,intrinsicHeight=150.f;
            if(s.image.length)if(auto image=doc.images.find(std::wstring(doc.read(s.image)));image!=doc.images.end()&&image->second){
                intrinsicWidth=float(image->second->width);
                intrinsicHeight=float(image->second->height);
            }
            float imageWidth=imageElement?std::min(intrinsicWidth,std::max(0.f,outer-edges)):-1.f;
            float contentWidth=bound(s.width,parent.width,imageWidth);
            if(contentWidth<0)contentWidth=std::max(0.f,outer-edges);
            else contentWidth=std::max(0.f,contentWidth-widthEdges);
            float boxWidth=std::clamp(contentWidth,minWidth,maxWidth)+edges;
            float verticalEdges=float(2*s.border+s.padding[0]+s.padding[2]);
            float heightEdges=borderBox?verticalEdges:0.f;
            float minHeight=std::max(0.f,bound(s.minHeight,parent.contentHeight,0.f)-heightEdges);
            float maxHeight=std::max(minHeight,bound(s.maxHeight,parent.contentHeight,1e9f)-heightEdges);
            float imageHeight=imageElement?intrinsicHeight*contentWidth/std::max(1.f,intrinsicWidth):-1.f;
            float contentHeight=bound(s.height,parent.contentHeight,imageHeight);
            if(contentHeight>=0)contentHeight=std::clamp(contentHeight-heightEdges,minHeight,maxHeight);
            float x=parent.x+s.margin[3];
            float remaining=outer-boxWidth;
            if(remaining>=0.f&&(s.flags&(AutoLeft|AutoRight))){
                if(s.flags&AutoLeft)x+=remaining*((s.flags&AutoRight)?.5f:1.f);
            }else if(s.flags&Rtl){
                x+=remaining;
            }
            if((s.flags&TableCell)&&parent.columns&&parent.style&&(parent.style->flags&TableRow)){
                const float track=parent.width/parent.columns;
                const auto first=parent.nextColumn;
                parent.nextColumn+=s.columnSpan;
                boxWidth=track*s.columnSpan;
                x=parent.x+track*first;
                if(parent.tableRtl)x=parent.x+parent.width-track*parent.nextColumn;
                y=parent.rowTop;
                parent.cells.push_back(boxes.size());
            }
            y+=s.margin[0];
            boxes.push_back({x,y,boxWidth,0,&s,s.summaryElement&&parent.style&&parent.style->detailsOpen});
            if((s.flags&Table)&&columnsByItem.empty())columnsByItem=tableColumns(doc);
            const unsigned tracks=s.flags&Table?columnsByItem[index]:parent.columns;
            const bool rtl=s.flags&Table?bool(s.flags&Rtl):parent.tableRtl;
            y+=s.border+s.padding[0];
            const float markerSpace=s.summaryElement?s.size+4.f:0.f;
            if(s.summaryElement)minHeight=std::min(maxHeight,std::max(minHeight,s.size*1.25f));
            stack.push_back({x+s.border+s.padding[3]+((s.flags&Rtl)?0.f:markerSpace),
                             std::max(0.f,boxWidth-edges-markerSpace),boxes.size()-1,&s,
                             contentHeight,minHeight,maxHeight,verticalEdges,tracks,0,rtl,y,y});
        }
        flush();
        while(stack.size()>1)close();
        height=std::max(y,extent)+(doc.meta.limited?42.f:0.f);
        indexOverflowClips();
    }
    void paint(const Document& doc,float first,float last){
        auto target=graphics.target.Get();
        target->Clear(rgba(paper));
        auto clipRectFor=[&](DomNodeId id)->std::optional<D2D1_RECT_F>{
            auto found=overflowClips.find(id);
            if(found==overflowClips.end())return {};
            return found->second;
        };
        auto intersect=[](std::optional<D2D1_RECT_F>& current,D2D1_RECT_F next){
            if(!current){current=next;return;}
            current->left=std::max(current->left,next.left);
            current->top=std::max(current->top,next.top);
            current->right=std::max(current->left,std::min(current->right,next.right));
            current->bottom=std::max(current->top,std::min(current->bottom,next.bottom));
        };
        auto lineClip=[&](const Line& line){
            std::optional<D2D1_RECT_F> result;
            const Item* firstItem=nullptr;
            for(const auto& run:line.runs)if(run.item&&
               (run.item->domNodeId||run.item->parentDomNodeId)){firstItem=run.item;break;}
            if(!firstItem)return result;
            std::vector<DomNodeId> candidates;
            auto firstNode=doc.domNode(firstItem->domNodeId?firstItem->domNodeId:firstItem->parentDomNodeId);
            auto current=firstNode?firstNode->id:0;
            for(unsigned depth=0;current&&depth<=domDepthLimit;++depth){
                if(overflowClips.contains(current))candidates.push_back(current);
                auto node=doc.domNode(current);
                if(!node)break;
                current=node->parent;
            }
            for(auto candidate:candidates){
                bool common=true;
                for(const auto& run:line.runs){
                    auto runId=run.item?(run.item->domNodeId?run.item->domNodeId:run.item->parentDomNodeId):0;
                    auto node=doc.domNode(runId);
                    if(!runId)continue;
                    bool found=false;
                    for(unsigned depth=0;node&&depth<=domDepthLimit;++depth){
                        if(node->id==candidate){found=true;break;}
                        node=doc.domNode(node->parent);
                    }
                    if(!found){common=false;break;}
                }
                if(common)if(auto clip=clipRectFor(candidate))intersect(result,*clip);
            }
            return result;
        };
        auto roundedRect=[](const Item& style,D2D1_RECT_F rect){
            const float width=std::max(0.f,rect.right-rect.left),height=std::max(0.f,rect.bottom-rect.top);
            const float x=style.borderRadiusPercent?width*style.borderRadius*.01f:style.borderRadius;
            const float y=style.borderRadiusPercent?height*style.borderRadius*.01f:style.borderRadius;
            return D2D1_ROUNDED_RECT{rect,std::clamp(x,0.f,width*.5f),std::clamp(y,0.f,height*.5f)};
        };
        auto pushRoundedClip=[&](const Item& style,D2D1_RECT_F rect,
                                 ComPtr<ID2D1RoundedRectangleGeometry>& geometry,
                                 ComPtr<ID2D1Layer>& layer){
            auto rounded=roundedRect(style,rect);
            if(rounded.radiusX<=0||rounded.radiusY<=0)return false;
            if(FAILED(graphics.factory->CreateRoundedRectangleGeometry(rounded,geometry.GetAddressOf()))||
               FAILED(target->CreateLayer(nullptr,layer.GetAddressOf())))return false;
            target->PushLayer(D2D1::LayerParameters(D2D1::InfiniteRect(),geometry.Get()),layer.Get());
            return true;
        };
        for(auto& box:boxes){
            if(box.y+box.height<first||box.y>last)continue;
            auto rect=D2D1::RectF(box.x,box.y,box.x+box.width,box.y+box.height);
            auto& s=*box.style;
            PaintClip ancestorClip(target,clipBounds(doc,s.domNodeId,false));
            ComPtr<ID2D1RoundedRectangleGeometry> roundedGeometry;
            ComPtr<ID2D1Layer> roundedLayer;
            const bool rounded=pushRoundedClip(s,rect,roundedGeometry,roundedLayer);
            if(s.backgroundKind!=BackgroundKind::Solid||s.background)fillBackground(s,rect);
            paintBackgroundImage(doc,s,rect);
            if(s.image.length||s.imageAlt.length){
                auto url=std::wstring(doc.read(s.image));
                auto imageRect=D2D1::RectF(box.x+s.border+s.padding[3],box.y+s.border+s.padding[0],
                    std::max(box.x+s.border+s.padding[3],box.x+box.width-s.border-s.padding[1]),
                    std::max(box.y+s.border+s.padding[0],box.y+box.height-s.border-s.padding[2]));
                if(auto image=imageBitmaps.find(url);image!=imageBitmaps.end()){
                    drawFittedImage(target,image->second.Get(),imageRect,s);
                }else{
                    if(auto b=brush(s.background?s.background:0xffe8e5eb))target->FillRectangle(rect,b);
                    auto alt=doc.read(s.imageAlt);
                    if(!alt.empty()&&graphics.documentFormat)
                        target->DrawText(alt.data(),UINT32(std::min<size_t>(alt.size(),4096)),graphics.documentFormat.Get(),rect,
                                         brush(0xff625d68),D2D1_DRAW_TEXT_OPTIONS_CLIP);
                }
                if(s.border)if(auto b=brush(s.borderColor)){
                    auto rounded=roundedRect(s,rect);
                    if(rounded.radiusX>0&&rounded.radiusY>0)target->DrawRoundedRectangle(rounded,b,float(s.border));
                    else target->DrawRectangle(rect,b,float(s.border));
                }
                if(rounded)target->PopLayer();
                continue;
            }
            if(s.border){
                if(auto b=brush(s.borderColor)){
                    if(s.control==Control::Radio){
                        target->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(box.x+box.width*.5f,box.y+box.height*.5f),
                            std::max(0.f,box.width*.5f-float(s.border)*.5f),
                            std::max(0.f,box.height*.5f-float(s.border)*.5f)),b,float(s.border));
                    }else{
                        float half=s.border*.5f;
                        rect.left+=half;rect.right-=half;rect.top+=half;rect.bottom-=half;
                        auto rounded=roundedRect(s,rect);
                        if(rounded.radiusX>0&&rounded.radiusY>0)target->DrawRoundedRectangle(rounded,b,float(s.border));
                        else target->DrawRectangle(rect,b,float(s.border));
                    }
                }
            }
            if(s.control==Control::Checkbox&&(s.flags&Checked)){
                if(auto b=brush(s.color)){
                    auto x=box.x+box.width*.22f,y=box.y+box.height*.52f;
                    target->DrawLine(D2D1::Point2F(x,y),D2D1::Point2F(box.x+box.width*.43f,box.y+box.height*.72f),b,2);
                    target->DrawLine(D2D1::Point2F(box.x+box.width*.43f,box.y+box.height*.72f),
                                     D2D1::Point2F(box.x+box.width*.8f,box.y+box.height*.25f),b,2);
                }
            }else if(s.control==Control::Radio&&(s.flags&Checked)){
                if(auto b=brush(s.color)){
                    auto center=D2D1::Point2F(box.x+box.width*.5f,box.y+box.height*.5f);
                    target->FillEllipse(D2D1::Ellipse(center,std::max(2.f,box.width*.24f),std::max(2.f,box.height*.24f)),b);
                }
            }else if(s.control==Control::Range){
                auto state=rangeState(doc,s);
                float left=box.x+8.f,right=std::max(left+1.f,box.x+box.width-8.f);
                float center=box.y+box.height*.5f;
                double scale=std::max({1.0,std::abs(state.minimum),std::abs(state.maximum)});
                double low=state.minimum/scale,high=state.maximum/scale;
                double ratio=high>low?(state.value/scale-low)/(high-low):0.0;
                float progress=float(std::clamp(ratio,0.0,1.0));
                float thumb=left+(right-left)*std::clamp(progress,0.f,1.f);
                auto trackColor=s.flags&Disabled?0xff77737b:0xff5b5662;
                auto fillColor=s.flags&Disabled?0xff77737b:0xff9b6bff;
                if(auto b=brush(trackColor))target->DrawLine(D2D1::Point2F(left,center),D2D1::Point2F(right,center),b,4);
                if(auto b=brush(fillColor))target->DrawLine(D2D1::Point2F(left,center),D2D1::Point2F(thumb,center),b,4);
                if(auto b=brush(s.flags&Disabled?0xffb0adb5:0xffeeeaf4))
                    target->FillEllipse(D2D1::Ellipse(D2D1::Point2F(thumb,center),6,6),b);
                if(auto b=brush(fillColor))
                    target->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(thumb,center),6,6),b,1.5f);
            }else if(s.summaryElement){
                if(auto b=brush(s.color)){
                    const bool rtl=s.flags&Rtl;
                    const float x=rtl?box.x+box.width-s.border-s.padding[1]-s.size*.5f:
                                      box.x+s.border+s.padding[3]+s.size*.5f;
                    const float y=box.y+s.border+s.padding[0]+s.size*.62f;
                    const float d=s.size*.24f,dx=rtl?-d:d;
                    auto tip=box.expanded?D2D1::Point2F(x,y+d*.5f):D2D1::Point2F(x+dx*.5f,y);
                    for(float side:{-1.f,1.f}){
                        auto end=box.expanded?D2D1::Point2F(x+side*d,y-d*.5f):D2D1::Point2F(x-dx*.5f,y+side*d);
                        target->DrawLine(end,tip,b,std::max(1.f,s.size*.1f));
                    }
                }
            }else if(s.control==Control::Select){
                if(auto b=brush(0xff5b5662)){
                    auto right=(s.flags&Rtl)?box.x+12:box.x+box.width-12;
                    auto center=box.y+box.height*.5f;
                    target->DrawLine(D2D1::Point2F(right-4,center-2),D2D1::Point2F(right,center+2),b,1.5f);
                    target->DrawLine(D2D1::Point2F(right,center+2),D2D1::Point2F(right+4,center-2),b,1.5f);
                }
            }
            if(rounded)target->PopLayer();
            if(doc.focusedControl==unsigned(&s-doc.items.data())&&(s.control!=Control::None||s.summaryElement)){
                if(auto b=brush(0xff9b6bff))
                    target->DrawRectangle(D2D1::RectF(box.x-2,box.y-2,box.x+box.width+2,box.y+box.height+2),b,2);
            }
            if(doc.focusedNode&&s.domNodeId==doc.focusedNode&&s.hasTabIndex&&s.control==Control::None){
                if(auto b=brush(0xff9b6bff))
                    target->DrawRectangle(D2D1::RectF(box.x-3,box.y-3,box.x+box.width+3,box.y+box.height+3),b,1.5f);
            }
        }
        for(auto& box:boxes){
            auto& style=*box.style;
            auto marker=doc.read(style.marker);
            float top=box.y+style.border+style.padding[0];
            float bottom=top+style.size*1.5f;
            if(marker.empty()||marker.size()>24||bottom<first||top>last)continue;
            bool rtl=style.flags&Rtl;
            float edge=rtl?box.x+box.width+7.f:box.x-7.f;
            const auto rect=D2D1::RectF(rtl?edge:edge-40.f,top,rtl?edge+40.f:edge,bottom);
            PaintClip ancestorClip(target,clipBounds(doc,style.domNodeId,false));
            if(auto ink=brush(style.color)){
                auto format=graphics.documentFormat.Get();
                format->SetTextAlignment(rtl?DWRITE_TEXT_ALIGNMENT_LEADING:DWRITE_TEXT_ALIGNMENT_TRAILING);
                target->DrawText(marker.data(),UINT32(marker.size()),format,rect,ink);
                format->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
            }
        }
        if(doc.hasSelection){
            auto begin=doc.selectionAnchor,end=doc.selectionFocus;
            if(begin.item>end.item||(begin.item==end.item&&begin.offset>end.offset))std::swap(begin,end);
            auto highlight=brush(0xffb7d2ff);
            auto selectedLine=lines.begin();
            if(orderedLines)selectedLine=std::lower_bound(selectedLine,lines.end(),first,
                [](const Line& line,float y){return line.y+line.height<y;});
            if(highlight)for(;selectedLine!=lines.end();++selectedLine){
                auto& line=*selectedLine;
                if(orderedLines&&line.y>last)break;
                if(line.y+line.height<first)continue;
                PaintClip ancestorClip(target,lineClip(line));
                for(const auto& run:line.runs){
                    auto index=unsigned(run.item-doc.items.data());
                    if(index<begin.item||index>end.item)continue;
                    auto from=index==begin.item?begin.offset:0u;
                    auto to=index==end.item?end.offset:run.range.length;
                    from=std::min(from,run.range.length);
                    to=std::min(to,run.range.length);
                    if(to<=from||run.range.startPosition+to>line.text.size())continue;
                    DWRITE_TEXT_RANGE range{run.range.startPosition+from,to-from};
                    UINT32 count=0;
                    line.layout->HitTestTextRange(range.startPosition,range.length,line.x,line.y,nullptr,0,&count);
                    if(!count)continue;
                    std::vector<DWRITE_HIT_TEST_METRICS> metrics(count);
                    if(FAILED(line.layout->HitTestTextRange(range.startPosition,range.length,line.x,line.y,
                        metrics.data(),count,&count)))continue;
                    for(UINT32 i=0;i<count;++i){
                        const auto& hit=metrics[i];
                        target->FillRectangle(D2D1::RectF(hit.left,hit.top,hit.left+hit.width,hit.top+hit.height),highlight);
                    }
                }
            }
        }
        auto ink=brush(0xff202124);
        if(!ink)return;
        auto visible=lines.begin();
        if(orderedLines)visible=std::lower_bound(visible,lines.end(),first,
            [](const Line& line,float y){return line.y+line.height<y;});
        for(;visible!=lines.end();++visible){
            if(orderedLines&&visible->y>last)break;
            if(visible->y<=last&&visible->y+visible->height>=first){
                PaintClip ancestorClip(target,lineClip(*visible));
                target->DrawTextLayout(D2D1::Point2F(visible->x,visible->y),visible->layout.Get(),ink);
                for(const auto& run:visible->runs){
                    if(!run.item->overline||run.item->kind==Kind::Image||!run.range.length)continue;
                    UINT32 count=0;
                    visible->layout->HitTestTextRange(run.range.startPosition,run.range.length,
                        visible->x,visible->y,nullptr,0,&count);
                    if(!count)continue;
                    std::vector<DWRITE_HIT_TEST_METRICS> metrics(count);
                    if(FAILED(visible->layout->HitTestTextRange(run.range.startPosition,run.range.length,
                        visible->x,visible->y,metrics.data(),count,&count)))continue;
                    auto decoration=brush(run.item->color);
                    if(!decoration)continue;
                    const float thickness=std::max(1.f,float(run.item->size)/16.f);
                    for(UINT32 i=0;i<count;++i){
                        const auto& hit=metrics[i];
                        const float top=hit.top+1.f+std::max(0.f,(hit.height-float(run.item->size))*.5f);
                        target->DrawLine(D2D1::Point2F(hit.left,top),D2D1::Point2F(hit.left+hit.width,top),
                            decoration,thickness);
                    }
                }
            }
        }
        for(const auto& line:lines){
            if(line.y>last||line.y+line.height<first)continue;
            PaintClip ancestorClip(target,lineClip(line));
            for(const auto& run:line.runs){
                if(run.item->kind!=Kind::Image)continue;
                DWRITE_HIT_TEST_METRICS hit{};
                FLOAT pointX=0,pointY=0;
                if(FAILED(line.layout->HitTestTextPosition(run.range.startPosition,FALSE,&pointX,&pointY,&hit)))continue;
                auto outer=D2D1::RectF(line.x+hit.left,line.y+hit.top,
                    line.x+hit.left+hit.width,line.y+hit.top+hit.height);
                auto borderBox=D2D1::RectF(outer.left+run.item->margin[3],outer.top+run.item->margin[0],
                    outer.right-run.item->margin[1],outer.bottom-run.item->margin[2]);
                PaintClip itemClip(target,clipBounds(doc,run.item->domNodeId,true));
                ComPtr<ID2D1RoundedRectangleGeometry> roundedGeometry;
                ComPtr<ID2D1Layer> roundedLayer;
                const bool rounded=pushRoundedClip(*run.item,borderBox,roundedGeometry,roundedLayer);
                if(run.item->backgroundKind!=BackgroundKind::Solid||run.item->background)fillBackground(*run.item,borderBox);
                paintBackgroundImage(doc,*run.item,borderBox);
                auto imageRect=D2D1::RectF(outer.left+run.imageLeft,outer.top+run.imageTop,
                    outer.left+run.imageLeft+run.imageWidth,outer.top+run.imageTop+run.imageHeight);
                auto url=std::wstring(doc.read(run.item->image));
                if(auto image=imageBitmaps.find(url);image!=imageBitmaps.end())
                    drawFittedImage(target,image->second.Get(),imageRect,*run.item);
                else{
                    if(auto fill=brush(run.item->background?run.item->background:0xffe8e5eb))target->FillRectangle(imageRect,fill);
                    auto alt=doc.read(run.item->imageAlt);
                    if(!alt.empty()&&graphics.documentFormat)
                        target->DrawText(alt.data(),UINT32(std::min<size_t>(alt.size(),4096)),graphics.documentFormat.Get(),imageRect,
                                         brush(0xff625d68),D2D1_DRAW_TEXT_OPTIONS_CLIP);
                }
                if(run.item->border)if(auto edge=brush(run.item->borderColor)){
                    auto rounded=roundedRect(*run.item,borderBox);
                    if(rounded.radiusX>0&&rounded.radiusY>0)target->DrawRoundedRectangle(rounded,edge,float(run.item->border));
                    else target->DrawRectangle(borderBox,edge,float(run.item->border));
                }
                if(rounded)target->PopLayer();
            }
        }
        if(doc.focusedLink)if(auto outline=brush(0xff9b6bff)){
            auto focused=lines.begin();
            if(orderedLines)focused=std::lower_bound(focused,lines.end(),first,
                [](const Line& line,float y){return line.y+line.height<y;});
            for(;focused!=lines.end();++focused){
                if(orderedLines&&focused->y>last)break;
                if(focused->y+focused->height<first)continue;
                PaintClip ancestorClip(target,lineClip(*focused));
                float left=std::numeric_limits<float>::max(),top=left;
                float right=std::numeric_limits<float>::lowest(),bottom=right;
                for(const auto& run:focused->runs){
                    if(run.item->linkId!=doc.focusedLink||!run.range.length)continue;
                    UINT32 count=0;
                    if(FAILED(focused->layout->HitTestTextRange(run.range.startPosition,run.range.length,
                        focused->x,focused->y,nullptr,0,&count))||!count)continue;
                    std::vector<DWRITE_HIT_TEST_METRICS> metrics(count);
                    if(FAILED(focused->layout->HitTestTextRange(run.range.startPosition,run.range.length,
                        focused->x,focused->y,metrics.data(),count,&count)))continue;
                    for(UINT32 i=0;i<count;++i){
                        const auto& hit=metrics[i];
                        left=std::min(left,hit.left);right=std::max(right,hit.left+hit.width);
                        top=std::min(top,hit.top);bottom=std::max(bottom,hit.top+hit.height);
                    }
                }
                if(left<=right&&top<=bottom)
                    target->DrawRectangle(D2D1::RectF(left-2,top-1,right+2,bottom+1),outline,1.5f);
            }
        }
        if(last>=height-42&&truncated){
            auto area=D2D1::RectF(0,height-42,width,height);
            if(auto fill=brush(0xff302449))target->FillRectangle(area,fill);
            if(auto label=brush(0xffebe6fa)){
                constexpr wchar_t message[]=L"Preview limit reached. Only part of this page is shown.";
                area.left+=12;area.top+=8;
                target->DrawText(message,UINT32(std::size(message)-1),truncated.Get(),area,label);
            }
        }
    }
    void prepareImages(const Document& doc){
        for(const auto& [url,image]:doc.images){
            if(!image||!image->width||!image->height||image->pixels.size()!=size_t(image->width)*image->height||
               imageBitmaps.contains(url))continue;
            ComPtr<ID2D1Bitmap> bitmap;
            auto properties=D2D1::BitmapProperties(D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,
                                                                     D2D1_ALPHA_MODE_PREMULTIPLIED),96,96);
            if(SUCCEEDED(graphics.target->CreateBitmap(D2D1::SizeU(image->width,image->height),image->pixels.data(),
                image->width*sizeof(std::uint32_t),properties,bitmap.GetAddressOf())))
                imageBitmaps.emplace(url,std::move(bitmap));
        }
    }
};
namespace {
void positionFormEditor(const Tab& tab,const Layout& layout){
    if(!formEditor||formEditorTab!=tab.uid||!tab.response)return;
    if(editingDocument()!=tab.response->document.get()||formEditorItem<0){
        finishFormEditor(GetParent(formEditor));
        return;
    }
    auto& doc=*tab.response->document;
    if(size_t(formEditorItem)>=doc.items.size())return;
    const Box* target=nullptr;
    for(const auto& box:layout.boxes)if(box.style==&doc.items[formEditorItem]){target=&box;break;}
    if(!target){finishFormEditor(GetParent(formEditor),false);return;}
    int start=full?0:(header?px(bookmarksBar?128:96):0);
    int x=int(std::lround(target->x*layout.scale));
    int y=start+int(std::lround(target->y*layout.scale))-tab.viewport.offset;
    int w=std::max(1,int(std::lround(target->width*layout.scale)));
    int h=std::max(1,int(std::lround(target->height*layout.scale)));
    SetWindowPos(formEditor,HWND_TOP,x,y,w,h,SWP_NOACTIVATE);
    if(auto clip=layout.clipBounds(doc,target->style->domNodeId,false)){
        int left=std::clamp(int(std::floor(clip->left*layout.scale))-x,0,w);
        int topEdge=std::clamp(start+int(std::floor(clip->top*layout.scale))-tab.viewport.offset-y,0,h);
        int right=std::clamp(int(std::ceil(clip->right*layout.scale))-x,0,w);
        int bottom=std::clamp(start+int(std::ceil(clip->bottom*layout.scale))-tab.viewport.offset-y,0,h);
        HRGN region=CreateRectRgn(left,topEdge,std::max(left,right),std::max(topEdge,bottom));
        if(region&&!SetWindowRgn(formEditor,region,TRUE))DeleteObject(region);
    }else SetWindowRgn(formEditor,nullptr,TRUE);
}
}
}

namespace web {
RangeState rangeState(const Document& doc,const Item& item){return rangeParameters(doc,item);}
bool setRangeValue(Document& doc,const Item& item,double value){
    auto state=rangeParameters(doc,item);
    if(!std::isfinite(value))return false;
    value=std::clamp(value,state.minimum,state.maximum);
    if(!state.anyStep){
        long double steps=(static_cast<long double>(value)-state.minimum)/state.step;
        if(std::isfinite(steps))value=double(static_cast<long double>(state.minimum)+std::round(steps)*state.step);
    }
    value=std::clamp(value,state.minimum,state.maximum);
    auto text=rangeNumberText(value);
    auto stored=doc.formValues.find(item.domNodeId);
    if(stored!=doc.formValues.end()&&stored->second==text)return false;
    doc.formValues[item.domNodeId]=std::move(text);
    return true;
}
}

void releaseDocumentGraphics(){web::graphics={};}

#ifdef BROWSER_SMOKE_TEST
bool checkTableLayout(const web::Document& doc){
    if(!web::graphics.init())return false;
    web::Layout layout;
    layout.build(doc,800,600,1,nullptr);
    std::vector<const web::Box*> cells;
    for(const auto& box:layout.boxes)
        if(box.style->flags&web::TableCell)cells.push_back(&box);
    if(cells.size()!=7)return false;
    return cells[0]->x>cells[1]->x&&cells[0]->y==cells[1]->y&&cells[0]->width==240&&
           cells[2]->x>cells[3]->x&&cells[2]->y==cells[3]->y&&cells[2]->height==cells[3]->height&&
           cells[2]->height>cells[0]->height&&cells[4]->width==480&&
           cells[4]->y>=cells[2]->y+cells[2]->height&&cells[5]->x<cells[6]->x;
}
bool checkFormControls(const web::Document& doc){
    if(!web::graphics.init())return false;
    web::Layout layout;
    layout.build(doc,800,600,1,nullptr);
    std::vector<const web::Box*> controls;
    for(const auto& box:layout.boxes)if(box.style->control!=web::Control::None)controls.push_back(&box);
    if(controls.size()!=9)return false;
    auto hasText=[&](std::wstring_view value){
        return std::any_of(doc.items.begin(),doc.items.end(),[&](const auto& item){
            return item.kind==web::Kind::Text&&!(item.flags&web::SelectOption)&&doc.read(item.text)==value;
        });
    };
    return controls[0]->style->control==web::Control::Text&&controls[0]->width==220&&hasText(L"nanobyte")&&
           controls[1]->style->control==web::Control::Text&&hasText(L"••••••")&&!hasText(L"secret")&&
           controls[2]->style->control==web::Control::Checkbox&&(controls[2]->style->flags&web::Checked)&&controls[2]->width==18&&
           controls[3]->style->control==web::Control::Radio&&(controls[3]->style->flags&web::Checked)&&
           controls[4]->style->control==web::Control::Radio&&!(controls[4]->style->flags&web::Checked)&&
           controls[5]->style->control==web::Control::TextArea&&controls[5]->width==320&&hasText(L"first line\nsecond line")&&
           controls[6]->style->control==web::Control::Select&&hasText(L"Blue")&&!hasText(L"Red")&&
           controls[7]->style->control==web::Control::Button&&hasText(L"Send")&&
           controls[8]->style->control==web::Control::TextArea;
}
bool checkFormSelectInteraction(HWND,web::Document& doc){
    int selectIndex=-1,red=-1,blue=-1;
    const web::Item* visible=nullptr;
    for(unsigned i=0;i<doc.items.size();++i){
        const auto& item=doc.items[i];
        if(item.kind==web::Kind::Open&&item.control==web::Control::Select)selectIndex=int(i);
        if(item.kind==web::Kind::Text&&item.control==web::Control::Select){
            if(item.flags&web::SelectOption){
                auto label=doc.read(item.text);
                if(label==L"Red"&&doc.read(item.optionValue)==L"red")red=int(i);
                if(label==L"Blue"&&doc.read(item.optionValue)==L"blue"&&(item.flags&web::Checked))blue=int(i);
            }else visible=&item;
        }
    }
    if(selectIndex<0||red<0||blue<0||!visible||web::displayText(doc,*visible)!=L"Blue")return false;
    const web::Box* field=nullptr;
    for(const auto& box:doc.layout->boxes)if(box.style==&doc.items[selectIndex]){field=&box;break;}
    if(!field)return false;
    int top=full?0:(header?px(bookmarksBar?128:96):0);
    int x=int(std::lround((field->x+field->width*.5f)*doc.layout->scale));
    int y=top+int(std::lround((field->y+field->height*.5f)*doc.layout->scale))-tabs[active].viewport.offset;
    if(formControlAt(x,y)!=selectIndex)return false;
    if(!selectFormOption(selectIndex,red)||doc.layout||web::displayText(doc,*visible)!=L"Red"||
       !(doc.items[red].flags&web::Checked)||(doc.items[blue].flags&web::Checked))return false;
    if(!selectFormOption(selectIndex,blue)||doc.layout||web::displayText(doc,*visible)!=L"Blue"||
       !(doc.items[blue].flags&web::Checked)||(doc.items[red].flags&web::Checked))return false;
    return true;
}
bool checkFormSubmissionRequest(HWND,web::Document& doc){
    int submitIndex=-1;
    for(unsigned i=0;i<doc.items.size();++i)
        if(doc.items[i].kind==web::Kind::Open&&doc.items[i].control==web::Control::Button&&
           (doc.items[i].flags&web::Submit)){submitIndex=int(i);break;}
    if(submitIndex<0||!doc.layout)return false;
    const web::Box* field=nullptr;
    for(const auto& box:doc.layout->boxes)if(box.style==&doc.items[submitIndex]){field=&box;break;}
    if(!field)return false;
    int top=full?0:(header?px(bookmarksBar?128:96):0);
    int x=int(std::lround((field->x+field->width*.5f)*doc.layout->scale));
    int y=top+int(std::lround((field->y+field->height*.5f)*doc.layout->scale))-tabs[active].viewport.offset;
    if(formControlAt(x,y)!=submitIndex)return false;
    std::wstring url,method;
    std::string body;
    if(!buildFormRequest(doc,submitIndex,url,method,body)||method!=L"POST"||!url.ends_with(L"/submit"))return false;
    constexpr std::string_view expected[]={"q=nanobyte","password=secret","agree=yes","choice=one",
        "note=typed+first%0D%0Atyped+second","color=blue","go=send","empty=empty+area","token=abc",
        "fa=%D8%B3%D9%84%D8%A7%D9%85"};
    if(!std::all_of(std::begin(expected),std::end(expected),[&](auto field){return body.find(field)!=body.npos;}))return false;
    auto post=doc.items[submitIndex].formPost;
    doc.items[submitIndex].formPost=false;
    std::wstring getUrl,getMethod;
    std::string getBody;
    bool getOk=buildFormRequest(doc,submitIndex,getUrl,getMethod,getBody)&&getMethod==L"GET"&&getBody.empty()&&
               getUrl.find(L"q=nanobyte")!=std::wstring::npos&&
               getUrl.find(L"color=blue")!=std::wstring::npos;
    doc.items[submitIndex].formPost=post;
    return getOk;
}
bool checkFormControlInteraction(HWND window,web::Document& doc){
    if(!doc.layout)return false;
    const web::Box* checkbox=nullptr;
    const web::Box* firstRadio=nullptr;
    const web::Box* secondRadio=nullptr;
    for(const auto& box:doc.layout->boxes){
        if(box.style->control==web::Control::Checkbox)checkbox=&box;
        if(box.style->control==web::Control::Radio){
            if(!firstRadio)firstRadio=&box;
            else secondRadio=&box;
        }
    }
    if(!checkbox||!firstRadio||!secondRadio)return false;
    auto point=[&](const web::Box& box){
        int top=full?0:(header?px(bookmarksBar?128:96):0);
        return POINT{int(std::lround((box.x+box.width*.5f)*doc.layout->scale)),
                     top+int(std::lround((box.y+box.height*.5f)*doc.layout->scale))-tabs[active].viewport.offset};
    };
    auto check=point(*checkbox),first=point(*firstRadio),second=point(*secondRadio);
    auto checkboxIndex=int(checkbox->style-doc.items.data());
    auto firstIndex=int(firstRadio->style-doc.items.data());
    auto secondIndex=int(secondRadio->style-doc.items.data());
    auto& firstItem=doc.items[firstIndex];
    auto& secondItem=doc.items[secondIndex];
    if(formControlAt(check.x,check.y)!=checkboxIndex||formControlAt(first.x,first.y)!=firstIndex||
       formControlAt(second.x,second.y)!=secondIndex||!(firstItem.flags&web::Checked)||(secondItem.flags&web::Checked))return false;
    auto click=[&](POINT point){
        auto coordinates=MAKELPARAM(point.x,point.y);
        SendMessage(window,WM_LBUTTONDOWN,0,coordinates);
        SendMessage(window,WM_LBUTTONUP,0,coordinates);
    };
    bool wasChecked=doc.items[checkboxIndex].flags&web::Checked;
    click(check);
    if(bool(doc.items[checkboxIndex].flags&web::Checked)==wasChecked)return false;
    click(check);
    if(bool(doc.items[checkboxIndex].flags&web::Checked)!=wasChecked)return false;
    click(second);
    if(!(secondItem.flags&web::Checked)||(firstItem.flags&web::Checked))return false;
    click(first);
    if(!(firstItem.flags&web::Checked)||(secondItem.flags&web::Checked))return false;
    InvalidateRect(window,nullptr,FALSE);
    return true;
}
bool checkFormTextEditing(HWND window,web::Document& doc){
    if(!doc.layout)return false;
    const web::Box* field=nullptr;
    for(const auto& box:doc.layout->boxes)
        if(box.style->control==web::Control::Text&&!(box.style->flags&web::Password)){field=&box;break;}
    if(!field)return false;
    int top=full?0:(header?px(bookmarksBar?128:96):0);
    POINT point{int(std::lround((field->x+field->width*.5f)*doc.layout->scale)),
                top+int(std::lround((field->y+field->height*.5f)*doc.layout->scale))-tabs[active].viewport.offset};
    auto index=int(field->style-doc.items.data());
    auto nodeId=doc.items[index].domNodeId;
    if(formControlAt(point.x,point.y)!=index)return false;
    auto coordinates=MAKELPARAM(point.x,point.y);
    SendMessage(window,WM_LBUTTONDOWN,0,coordinates);
    SendMessage(window,WM_LBUTTONUP,0,coordinates);
    if(!web::formEditor||GetFocus()!=web::formEditor)return false;
    SetWindowText(web::formEditor,L"typed value");
    auto changed=doc.formValues.find(nodeId);
    if(changed==doc.formValues.end()||changed->second!=L"typed value")return false;
    SetWindowText(web::formEditor,L"nanobyte");
    SetFocus(window);
    auto restored=doc.formValues.find(nodeId);
    return restored!=doc.formValues.end()&&restored->second==L"nanobyte"&&doc.layout==nullptr;
}
bool checkFormTextareaEditing(HWND window,web::Document& doc){
    if(!doc.layout)return false;
    const web::Box* field=nullptr;
    for(const auto& box:doc.layout->boxes)
        if(box.style->control==web::Control::TextArea){field=&box;break;}
    if(!field)return false;
    int top=full?0:(header?px(bookmarksBar?128:96):0);
    POINT point{int(std::lround((field->x+field->width*.5f)*doc.layout->scale)),
                top+int(std::lround((field->y+field->height*.5f)*doc.layout->scale))-tabs[active].viewport.offset};
    auto index=int(field->style-doc.items.data());
    auto nodeId=doc.items[index].domNodeId;
    if(formControlAt(point.x,point.y)!=index)return false;
    auto coordinates=MAKELPARAM(point.x,point.y);
    SendMessage(window,WM_LBUTTONDOWN,0,coordinates);
    SendMessage(window,WM_LBUTTONUP,0,coordinates);
    if(!web::formEditor||GetFocus()!=web::formEditor||
       !(GetWindowLongPtr(web::formEditor,GWL_STYLE)&ES_MULTILINE))return false;
    wchar_t initial[128]{};
    GetWindowText(web::formEditor,initial,int(std::size(initial)));
    if(std::wstring_view(initial).find(L"first line")==std::wstring_view::npos)return false;
    constexpr wchar_t edited[]=L"typed first\r\ntyped second";
    // Exercise a user edit. Multiline WM_SETTEXT skips EN_CHANGE.
    SendMessage(web::formEditor,EM_SETSEL,0,-1);
    SendMessage(web::formEditor,EM_REPLACESEL,TRUE,reinterpret_cast<LPARAM>(edited));
    auto changed=doc.formValues.find(nodeId);
    if(changed==doc.formValues.end()||changed->second!=edited)return false;
    SetFocus(window);
    auto restored=doc.formValues.find(nodeId);
    return restored!=doc.formValues.end()&&restored->second==edited&&doc.layout==nullptr;
}
bool checkEmptyFormTextareaEditing(HWND window,web::Document& doc){
    if(!doc.layout)return false;
    const web::Box* field=nullptr;
    for(auto at=doc.layout->boxes.rbegin();at!=doc.layout->boxes.rend();++at)
        if(at->style->control==web::Control::TextArea){field=&*at;break;}
    if(!field)return false;
    int top=full?0:(header?px(bookmarksBar?128:96):0);
    POINT point{int(std::lround((field->x+field->width*.5f)*doc.layout->scale)),
                top+int(std::lround((field->y+field->height*.5f)*doc.layout->scale))-tabs[active].viewport.offset};
    auto index=int(field->style-doc.items.data());
    auto nodeId=doc.items[index].domNodeId;
    if(formControlAt(point.x,point.y)!=index)return false;
    auto coordinates=MAKELPARAM(point.x,point.y);
    SendMessage(window,WM_LBUTTONDOWN,0,coordinates);
    SendMessage(window,WM_LBUTTONUP,0,coordinates);
    if(!web::formEditor||GetFocus()!=web::formEditor||GetWindowTextLength(web::formEditor)!=0)return false;
    constexpr wchar_t edited[]=L"empty area";
    SendMessage(web::formEditor,EM_REPLACESEL,TRUE,reinterpret_cast<LPARAM>(edited));
    SetFocus(window);
    auto value=doc.formValues.find(nodeId);
    return value!=doc.formValues.end()&&value->second==edited&&doc.layout==nullptr;
}
bool checkFormTextareaRendered(const web::Document& doc){
    if(!doc.layout)return false;
    unsigned checked=0;
    for(const auto& item:doc.items)if(item.kind==web::Kind::Open&&item.control==web::Control::TextArea){
        auto value=doc.formValues.find(item.domNodeId);
        if(value==doc.formValues.end())return false;
        std::wstring rendered;
        for(const auto& line:doc.layout->lines)for(const auto& run:line.runs)
            if(run.item->controlId==item.controlId)
                rendered.append(line.text,run.range.startPosition,run.range.length);
        if(rendered!=value->second)return false;
        ++checked;
    }
    return checked==2;
}
bool checkViewportSizing(const web::Document& doc){
    if(!web::graphics.init())return false;
    auto measure=[&](float width,float height){
        web::Layout layout;
        layout.build(doc,width,height,1,nullptr);
        for(auto& box:layout.boxes)
            if(box.style->width.unit==web::SizeUnit::ViewWidth)
                return std::pair{box.width,box.height};
        return std::pair{0.f,0.f};
    };
    return measure(800,600)==std::pair{300.f,180.f}&&
           measure(400,200)==std::pair{220.f,100.f};
}
bool checkIncrementalLayout(){
    if(!web::graphics.init())return false;
    auto build=[](std::wstring_view first,const web::Document* previous){
        web::Document doc;
        for(auto text:{first,std::wstring_view(L"متن ثابت")}){
            web::Item open, run, close;
            open.kind=web::Kind::Open;
            close.kind=web::Kind::Close;
            run.text={unsigned(doc.text.size()),unsigned(text.size())};
            doc.text+=text;
            doc.items.insert(doc.items.end(),{open,run,close});
        }
        doc.layout=std::make_shared<web::Layout>();
        doc.layout->build(doc,240,680,1,previous);
        return doc;
    };
    auto initial=build(L"Before",nullptr);
    auto changed=build(L"A different label\nwith two lines", &initial);
    auto& old=initial.layout->lines;
    auto& next=changed.layout->lines;
    return old.size()==2&&next.size()==2&&old[0].layout.Get()!=next[0].layout.Get()&&
           old[1].layout.Get()==next[1].layout.Get()&&old[1].y<next[1].y;
}
#endif

bool paintDocument(HWND window,HDC dc,RECT dirty,web::Document& doc){
    auto& gfx=web::graphics;
    if(!gfx.init())return false;
    auto& tab=tabs[active];
    float scale=dpi/96.f*tab.zoom/100.f;
    float available=width/scale;
    RECT client;GetClientRect(window,&client);
    int top=header?px(bookmarksBar?128:96):0;
    int start=full?0:top;
    float viewportHeight=std::max(0L,client.bottom-start)/scale;
    auto& layout=doc.layout;
    if(!layout||layout->width!=available||layout->viewportHeight!=viewportHeight||
       layout->scale!=scale||layout->generation!=gfx.generation){
        if(tab.worker)tab.worker->setViewport(scale,available);
        layout.reset();
        auto previous=std::move(doc.previousLayout);
        if(previous&&previous->layout&&previous->layout->generation==gfx.generation&&
           previous->layout->width==available&&previous->layout->viewportHeight==viewportHeight&&
           previous->layout->scale==scale&&previous->layout->sameInput(*previous,doc))
            layout=previous->layout->rebindItems(*previous,doc);
        if(!layout){
            layout=std::make_shared<web::Layout>();
            if(previous&&previous->layout&&previous->layout->generation!=gfx.generation)previous.reset();
            layout->build(doc,available,viewportHeight,scale,previous.get());
        }
    }else doc.previousLayout.reset();
    auto& view=tab.viewport;
    view.limit=std::max(0,int(std::ceil(layout->height*scale))+start-int(client.bottom));
    if(tab.pendingFragmentNavigation&&doc.meta.complete){
        auto fragmentBytes=[](std::wstring_view fragment){
            int size=WideCharToMultiByte(CP_UTF8,0,fragment.data(),int(fragment.size()),nullptr,0,nullptr,nullptr);
            std::string input(std::max(0,size),0);
            if(size)WideCharToMultiByte(CP_UTF8,0,fragment.data(),int(fragment.size()),input.data(),size,nullptr,nullptr);
            std::string decoded;
            decoded.reserve(input.size());
            auto hex=[](char c)->int{
                if(c>='0'&&c<='9')return c-'0';
                if(c>='a'&&c<='f')return c-'a'+10;
                if(c>='A'&&c<='F')return c-'A'+10;
                return -1;
            };
            for(size_t i=0;i<input.size();++i){
                if(input[i]=='%'&&i+2<input.size()){
                    int high=hex(input[i+1]),low=hex(input[i+2]);
                    if(high>=0&&low>=0){decoded.push_back(char((high<<4)|low));i+=2;continue;}
                }
                decoded.push_back(input[i]);
            }
            int wideSize=MultiByteToWideChar(CP_UTF8,0,decoded.data(),int(decoded.size()),nullptr,0);
            std::wstring result(std::max(0,wideSize),0);
            if(wideSize)MultiByteToWideChar(CP_UTF8,0,decoded.data(),int(decoded.size()),result.data(),wideSize);
            return result;
        };
        auto target=fragmentBytes(tab.pendingFragment);
        if(target.empty())view.offset=0;
        else{
            const web::Item* item=nullptr;
            for(const auto& candidate:doc.items){
                if(candidate.elementId.length&&doc.read(candidate.elementId)==target){
                    item=&candidate;
                    break;
                }
                if(!item&&candidate.namedAnchor&&candidate.name.length&&doc.read(candidate.name)==target)
                    item=&candidate;
            }
            if(item){
                float targetTop=std::numeric_limits<float>::infinity();
                for(const auto& box:layout->boxes)if(box.style==item)targetTop=std::min(targetTop,box.y);
                for(const auto& line:layout->lines)for(const auto& run:line.runs)
                    if(run.item==item)targetTop=std::min(targetTop,line.y);
                if(std::isfinite(targetTop))view.offset=std::clamp(int(std::lround(targetTop*scale)),0,view.limit);
            }else if(target.size()==3&&(target[0]==L't'||target[0]==L'T')&&
                     (target[1]==L'o'||target[1]==L'O')&&(target[2]==L'p'||target[2]==L'P')){
                view.offset=0;
            }
        }
        tab.pendingFragmentNavigation=false;
        tab.pendingFragment.clear();
    }
    // On wake, preserve the saved position while a short prefix is visible.
    int offset=std::min(view.limit,view.offset);
    if(doc.meta.complete)view.offset=offset;
    if(web::formEditor&&web::formEditorTab!=tab.uid)hideFormEditor(window);
    web::positionFormEditor(tab,*layout);
    layout->prepareImages(doc);
    dirty.top=std::max<LONG>(dirty.top,top);
    if(IsRectEmpty(&dirty))return true;
    POINT origin{};
    SetViewportOrgEx(dc,0,0,&origin);
    RECT area=dirty;
    OffsetRect(&area,origin.x,origin.y);
    auto target=gfx.target.Get();
    auto result=target->BindDC(dc,&area);
    if(SUCCEEDED(result)){
        target->BeginDraw();
        target->SetTransform(D2D1::Matrix3x2F(scale,0,0,scale,-float(dirty.left),float(start-offset-dirty.top)));
        layout->paint(doc,(dirty.top-start+offset)/scale,(dirty.bottom-start+offset)/scale);
        result=target->EndDraw();
    }
    SetViewportOrgEx(dc,origin.x,origin.y,nullptr);
    if(result==HRESULT(D2DERR_RECREATE_TARGET))gfx.target.Reset();
    return SUCCEEDED(result);
}
void invalidateDocumentUpdate(HWND window,web::Document& doc){
    auto previous=doc.previousLayout;
    if(!previous||!previous->layout){
        InvalidateRect(window,nullptr,FALSE);
        return;
    }
    const auto& layout=*previous->layout;
    RECT client{};
    GetClientRect(window,&client);
    const int contentTop=full?0:header?px(bookmarksBar?128:96):0;
    const auto& tab=tabs[active];
    const float factor=(dpi/96.f)*(tab.zoom/100.f);
    const float available=width/factor;
    const float viewportHeight=std::max(0L,client.bottom-contentTop)/factor;
    if(layout.width!=available||layout.viewportHeight!=viewportHeight||layout.scale!=factor||
       layout.generation!=web::graphics.generation||(tab.pendingFragmentNavigation&&doc.meta.complete)){
        InvalidateRect(window,nullptr,FALSE);
        return;
    }
    if(layout.sameInput(*previous,doc)){
        // Hit testing needs a live layout even if no paint is scheduled.
        doc.layout=layout.rebindItems(*previous,doc);
        if(!doc.layout){
            InvalidateRect(window,nullptr,FALSE);
            return;
        }
        doc.previousLayout.reset();
        if(contentTop>0&&client.right>0&&(previous->title!=doc.title||previous->icon!=doc.icon)){
            RECT chrome{0,0,client.right,contentTop};
            InvalidateRect(window,&chrome,FALSE);
        }
        return;
    }
    if(doc.domMutations.empty()){
        InvalidateRect(window,nullptr,FALSE);
        return;
    }
    // A reflow can shrink the page and clamp a scrolled viewport to a new end.
    if(tab.viewport.offset>0){
        InvalidateRect(window,nullptr,FALSE);
        return;
    }
    const float missing=std::numeric_limits<float>::infinity();
    std::vector<float> topByNode(previous->domNodes.size(),missing);
    std::vector<float> tableTopByNode(previous->domNodes.size(),missing);
    auto recordTop=[&](web::DomNodeId id,float y){
        if(id&&id<topByNode.size())topByNode[id]=std::min(topByNode[id],y);
    };
    for(const auto& box:layout.boxes)if(box.style){
        recordTop(box.style->domNodeId,box.y);
        if(box.style->flags&web::Table)
            if(box.style->domNodeId&&box.style->domNodeId<tableTopByNode.size())
                tableTopByNode[box.style->domNodeId]=std::min(tableTopByNode[box.style->domNodeId],box.y);
    }
    for(const auto& line:layout.lines)for(const auto& run:line.runs)
        if(run.item)recordTop(run.item->domNodeId,line.y);
    float first=missing;
    auto consider=[&](web::DomNodeId id){
        float local=missing;
        for(unsigned depth=0;id&&depth<=web::domDepthLimit;++depth){
            if(id<topByNode.size()){
                local=std::min(local,topByNode[id]);
                if(std::isfinite(tableTopByNode[id])){
                    first=std::min(first,tableTopByNode[id]);
                    return;
                }
            }
            auto node=previous->domNode(id);
            if(!node)node=doc.domNode(id);
            if(!node)break;
            id=node->parent;
        }
        if(std::isfinite(local))first=std::min(first,local);
    };
    for(const auto& mutation:doc.domMutations)switch(mutation.kind){
    case web::DomMutationKind::Inserted:consider(mutation.newParent);break;
    case web::DomMutationKind::Removed:consider(mutation.oldParent);break;
    case web::DomMutationKind::Reparented:consider(mutation.oldParent);consider(mutation.newParent);break;
    case web::DomMutationKind::Reordered:consider(mutation.oldParent);break;
    case web::DomMutationKind::TextChanged:
    case web::DomMutationKind::AttributesChanged:
    case web::DomMutationKind::Updated:consider(mutation.node);break;
    }
    if(!std::isfinite(first)){
        InvalidateRect(window,nullptr,FALSE);
        return;
    }
    if(client.right<=0||client.bottom<=contentTop){
        InvalidateRect(window,nullptr,FALSE);
        return;
    }
    const float screenTop=contentTop+first*factor-tab.viewport.offset;
    const int dirtyTop=std::isfinite(screenTop)
        ?int(std::clamp(float(std::floor(screenTop)),float(contentTop),float(client.bottom-1)))
        :int(client.bottom)-1;
    RECT dirty{0,dirtyTop,client.right,client.bottom};
    InvalidateRect(window,&dirty,FALSE);
}
std::vector<unsigned> visibleLazyImages(const web::Document& doc,float offset,float viewport,float scale){
    std::vector<unsigned> result;
    if(!doc.layout||!std::isfinite(offset)||!std::isfinite(viewport)||!std::isfinite(scale)||scale<=0)return result;
    const float preload=800.f*scale;
    const float first=std::max(0.f,(offset-preload)/scale);
    const float last=(offset+std::max(0.f,viewport)+preload)/scale;
    for(const auto& box:doc.layout->boxes){
        const auto& item=*box.style;
        if(!item.lazyImage||!item.image.length||box.y+box.height<first||box.y>last)continue;
        auto index=unsigned(&item-doc.items.data());
        if(std::find(result.begin(),result.end(),index)==result.end())result.push_back(index);
    }
    for(const auto& line:doc.layout->lines){
        if(line.y+line.height<first||line.y>last)continue;
        for(const auto& run:line.runs){
            const auto& item=*run.item;
            if(item.kind!=web::Kind::Image||!item.lazyImage||!item.image.length)continue;
            auto index=unsigned(&item-doc.items.data());
            if(std::find(result.begin(),result.end(),index)==result.end())result.push_back(index);
        }
    }
    return result;
}
namespace {
bool before(web::TextPoint a,web::TextPoint b){
    return a.item<b.item||(a.item==b.item&&a.offset<b.offset);
}
bool same(web::TextPoint a,web::TextPoint b){return a.item==b.item&&a.offset==b.offset;}
bool textPointAt(int x,int y,web::Document& doc,web::TextPoint& point){
    auto& tab=tabs[active];
    if(!doc.layout||!tab.response||tab.response->document.get()!=&doc||dropdown)return false;
    int start=full?0:(header?px(bookmarksBar?128:96):0);
    if(y<start)return false;
    auto& view=*doc.layout;
    float position=(y-start+std::min(tab.viewport.offset,tab.viewport.limit))/view.scale;
    for(auto& line:view.lines){
        if(view.orderedLines&&line.y>position)break;
        if(line.y>position||line.y+line.height<=position)continue;
        BOOL trailing=FALSE,inside=FALSE;
        DWRITE_HIT_TEST_METRICS hit{};
        if(FAILED(line.layout->HitTestPoint(x/view.scale-line.x,position-line.y,&trailing,&inside,&hit))||!inside)continue;
        for(const auto& run:line.runs){
            if(run.item->control!=web::Control::None||hit.textPosition<run.range.startPosition||
               hit.textPosition-run.range.startPosition>=run.range.length||
               !view.pointVisible(doc,run.item->domNodeId,x/view.scale,position,true))continue;
            auto offset=hit.textPosition-run.range.startPosition;
            if(trailing)offset=std::min(run.range.length,offset+hit.length);
            auto index=size_t(run.item-doc.items.data());
            if(index>=doc.items.size())return false;
            point={unsigned(index),offset};
            return true;
        }
    }
    return false;
}
void updateSelection(web::Document& doc,web::TextPoint point){
    doc.selectionFocus=point;
    doc.hasSelection=!same(doc.selectionAnchor,doc.selectionFocus);
}
}
bool documentSelectionActive(){return web::selectingText;}
bool documentHasSelection(){
    return tabs[active].response&&tabs[active].response->document&&
           tabs[active].response->document->hasSelection;
}
bool beginDocumentSelection(int x,int y){
    auto& tab=tabs[active];
    if(!tab.response||!tab.response->document)return false;
    web::TextPoint point;
    auto& doc=*tab.response->document;
    if(!textPointAt(x,y,doc,point))return false;
    web::selectionTab=tab.uid;
    web::selectingText=true;
    doc.selectionAnchor=doc.selectionFocus=point;
    doc.hasSelection=false;
    doc.findActive=false;
    return true;
}
bool updateDocumentSelection(HWND window,int x,int y){
    if(!web::selectingText||tabs[active].uid!=web::selectionTab||!tabs[active].response||
       !tabs[active].response->document){
        endDocumentSelection();
        return false;
    }
    auto& doc=*tabs[active].response->document;
    web::TextPoint point;
    if(!textPointAt(x,y,doc,point))return false;
    bool changed=!same(doc.selectionFocus,point);
    updateSelection(doc,point);
    if(changed)InvalidateRect(window,nullptr,FALSE);
    return true;
}
void endDocumentSelection(){web::selectingText=false;web::selectionTab=0;}
void clearDocumentSelection(HWND window){
    endDocumentSelection();
    if(tabs[active].response&&tabs[active].response->document){
        auto& doc=*tabs[active].response->document;
        bool changed=doc.hasSelection||doc.findActive||doc.focusedControl!=~0u||doc.focusedLink||doc.focusedNode;
        doc.findActive=false;
        doc.hasSelection=false;
        doc.focusedControl=~0u;
        doc.focusedLink=0;
        doc.focusedNode=0;
        if(changed)InvalidateRect(window,nullptr,FALSE);
    }
}
void clearDocumentFocus(HWND window){
    if(!tabs[active].response||!tabs[active].response->document)return;
    auto& doc=*tabs[active].response->document;
    if(doc.focusedControl==~0u&&!doc.focusedLink&&!doc.focusedNode)return;
    doc.focusedControl=~0u;
    doc.focusedLink=0;
    doc.focusedNode=0;
    InvalidateRect(window,nullptr,FALSE);
}
bool selectAllDocumentText(HWND window){
    if(!tabs[active].response||!tabs[active].response->document)return false;
    auto& doc=*tabs[active].response->document;
    if(!doc.layout)return false;
    bool found=false;
    web::TextPoint first{},last{};
    for(const auto& line:doc.layout->lines)for(const auto& run:line.runs){
        if(run.item->control!=web::Control::None||!run.range.length)continue;
        auto index=size_t(run.item-doc.items.data());
        if(index>=doc.items.size())continue;
        web::TextPoint begin{unsigned(index),0},end{unsigned(index),run.range.length};
        if(!found||before(begin,first))first=begin;
        if(!found||before(last,end))last=end;
        found=true;
    }
    if(!found)return false;
    endDocumentSelection();
    doc.selectionAnchor=first;doc.selectionFocus=last;
    doc.hasSelection=!same(first,last);
    doc.findActive=false;
    if(doc.hasSelection)InvalidateRect(window,nullptr,FALSE);
    return doc.hasSelection;
}
bool copyDocumentSelection(HWND window){
    if(!tabs[active].response||!tabs[active].response->document)return false;
    const auto& doc=*tabs[active].response->document;
    if(!doc.hasSelection||!doc.layout)return false;
    auto begin=doc.selectionAnchor,end=doc.selectionFocus;
    if(before(end,begin))std::swap(begin,end);
    std::wstring copied;
    for(const auto& line:doc.layout->lines){
        std::wstring part;
        for(const auto& run:line.runs){
            if(run.item->control!=web::Control::None)continue;
            auto index=unsigned(run.item-doc.items.data());
            if(index<begin.item||index>end.item)continue;
            auto from=index==begin.item?begin.offset:0u;
            auto to=index==end.item?end.offset:run.range.length;
            from=std::min(from,run.range.length);to=std::min(to,run.range.length);
            auto at=run.range.startPosition+from;
            if(to<=from||at+to-from>line.text.size())continue;
            if(run.item->kind==web::Kind::Image){
                if(from==0)part.append(doc.read(run.item->imageAlt));
            }else if(run.item->whiteSpace==web::WhiteSpaceMode::NoWrap||run.item->whiteSpace==web::WhiteSpaceMode::Pre){
                for(size_t i=at;i<at+to-from;++i)part.push_back(line.text[i]==L'\u00a0'?L' ':line.text[i]);
            }else part.append(line.text,at,to-from);
        }
        if(!part.empty()){
            if(!copied.empty())copied+=L'\n';
            copied+=part;
        }
    }
    if(copied.empty())return false;
    copyText(window,std::move(copied));
    return true;
}
std::wstring documentFindQuery(){
    if(!tabs[active].response||!tabs[active].response->document)return {};
    return tabs[active].response->document->findQuery;
}
bool findDocumentText(HWND window,std::wstring query,bool backwards,bool restart){
    if(!tabs[active].response||!tabs[active].response->document)return false;
    auto& doc=*tabs[active].response->document;
    if(query.empty())query=doc.findQuery;
    if(query.empty()||query.size()>256||!doc.layout)return false;
    const bool sameQuery=query==doc.findQuery;
    const bool resume=sameQuery&&doc.findActive&&!restart;
    if(!sameQuery)doc.findQuery=query;
    if(restart)doc.findActive=false;
    auto currentStart=doc.selectionAnchor,currentEnd=doc.selectionFocus;
    if(before(currentEnd,currentStart))std::swap(currentStart,currentEnd);
    struct Match {web::TextPoint start,end;float y;};
    Match first{},last{},next{},previous{};
    bool haveFirst=false,haveNext=false,havePrevious=false;
    for(const auto& line:doc.layout->lines){
        std::wstring searchable=line.text;
        std::replace(searchable.begin(),searchable.end(),L'\u00a0',L' ');
        if(searchable.size()<query.size())continue;
        for(size_t at=0;at+query.size()<=searchable.size();++at){
            if(CompareStringOrdinal(searchable.data()+at,int(query.size()),query.data(),int(query.size()),TRUE)!=CSTR_EQUAL)continue;
            const auto finish=at+query.size();
            bool selectable=false;
            auto firstRun=std::lower_bound(line.runs.begin(),line.runs.end(),at,
                [](const auto& run,size_t position){return size_t(run.range.startPosition)+run.range.length<=position;});
            for(auto run=firstRun;run!=line.runs.end()&&run->range.startPosition<finish;++run){
                if(run->item->control!=web::Control::None){selectable=false;break;}
                selectable=true;
            }
            if(!selectable)continue;
            auto mapPosition=[&](size_t position,bool isEnd,web::TextPoint& result){
                auto run=isEnd?std::lower_bound(line.runs.begin(),line.runs.end(),position,
                    [](const auto& value,size_t at){return size_t(value.range.startPosition)+value.range.length<at;}):
                    std::upper_bound(line.runs.begin(),line.runs.end(),position,
                    [](size_t at,const auto& value){return at<value.range.startPosition;});
                if(run==line.runs.end())return false;
                if(!isEnd){if(run==line.runs.begin())return false;--run;}
                auto begin=size_t(run->range.startPosition),end=begin+run->range.length;
                if(position<begin||position>end||(!isEnd&&position==end)||run->item->control!=web::Control::None)return false;
                auto index=size_t(run->item-doc.items.data());
                if(index>=doc.items.size())return false;
                result={unsigned(index),unsigned(position-begin)};
                return true;
            };
            Match match{};
            match.y=line.y;
            if(!mapPosition(at,false,match.start)||!mapPosition(finish,true,match.end))continue;
            if(!haveFirst){first=match;haveFirst=true;}
            last=match;
            if(resume){
                if(!backwards&&!haveNext&&before(currentEnd,match.start)){next=match;haveNext=true;}
                if(backwards&&before(match.end,currentStart)){previous=match;havePrevious=true;}
            }
        }
    }
    if(!haveFirst){
        doc.findActive=false;doc.hasSelection=false;
        doc.findQuery=std::move(query);
        InvalidateRect(window,nullptr,FALSE);
        MessageBeep(MB_ICONWARNING);
        return false;
    }
    auto match=resume?(backwards?(havePrevious?previous:last):(haveNext?next:first)):(backwards?last:first);
    doc.selectionAnchor=match.start;doc.selectionFocus=match.end;
    doc.hasSelection=!same(match.start,match.end);
    doc.findQuery=std::move(query);doc.findActive=true;
    auto& tab=tabs[active];
    int start=full?0:(header?px(bookmarksBar?128:96):0);
    RECT client{};GetClientRect(window,&client);
    int visible=std::max(0,int(client.bottom)-start);
    int top=int(std::lround(match.y*doc.layout->scale));
    if(top<tab.viewport.offset||top>tab.viewport.offset+visible-px(32))
        tab.viewport.offset=std::clamp(top-visible/3,0,tab.viewport.limit);
    InvalidateRect(window,nullptr,FALSE);
    return true;
}
std::wstring documentLink(int x,int y,bool* newContext){
    if(newContext)*newContext=false;
    auto& tab=tabs[active];
    int top=header?px(bookmarksBar?128:96):0;
    if(!tab.response||y<top||dropdown)return {};
    auto doc=tab.response->document;
    if(!doc||!doc->layout)return {};
    auto& view=*doc->layout;
    float position=(y-(full?0:top)+std::min(tab.viewport.offset,tab.viewport.limit))/view.scale;
    for(auto& line:view.lines){
        if(view.orderedLines&&line.y>position)break;
        if(line.y>position||line.y+line.height<=position)continue;
        BOOL trailing=FALSE,inside=FALSE;
        DWRITE_HIT_TEST_METRICS hit{};
        if(FAILED(line.layout->HitTestPoint(x/view.scale-line.x,position-line.y,&trailing,&inside,&hit))||!inside)continue;
        for(auto& run:line.runs)if(hit.textPosition>=run.range.startPosition&&
            hit.textPosition-run.range.startPosition<run.range.length&&
            view.pointVisible(*doc,run.item->domNodeId,x/view.scale,position,true)){
            const web::Item* linkItem=run.item;
            auto link=doc->read(linkItem->link);
            if(link.empty())for(auto node:doc->domEventPath(run.item->domNodeId)){
                auto found=doc->linkItemsByNode.find(node);
                if(found==doc->linkItemsByNode.end()||found->second>=doc->items.size())continue;
                auto candidate=doc->read(doc->items[found->second].link);
                if(!candidate.empty()){linkItem=&doc->items[found->second];link=candidate;break;}
            }
            if(link.empty()||link.size()>4096)return {};
            std::wstring url(link);
            if((url.starts_with(L"https://")||url.starts_with(L"http://"))&&net::valid(url)){
                if(newContext)*newContext=bool(linkItem->flags&web::LinkNewContext);
                return url;
            }
            return {};
        }
    }
    return {};
}
std::wstring focusedDocumentLink(POINT* clientPoint){
    auto& tab=tabs[active];
    if(!tab.response||!tab.response->document)return {};
    auto& doc=*tab.response->document;
    if(!doc.focusedLink)return {};
    for(const auto& item:doc.items){
        if(item.linkId!=doc.focusedLink||!item.link.length)continue;
        auto value=doc.read(item.link);
        if(value.empty()||value.size()>4096)return {};
        std::wstring url(value);
        if((!url.starts_with(L"https://")&&!url.starts_with(L"http://"))||!net::valid(url))return {};
        if(clientPoint&&doc.layout){
            auto& view=*doc.layout;
            for(const auto& line:view.lines){
                for(const auto& run:line.runs){
                    if(run.item->linkId!=doc.focusedLink||!run.range.length)continue;
                    UINT32 count=0;
                    if(FAILED(line.layout->HitTestTextRange(run.range.startPosition,run.range.length,
                        line.x,line.y,nullptr,0,&count))||!count)continue;
                    std::vector<DWRITE_HIT_TEST_METRICS> metrics(count);
                    if(FAILED(line.layout->HitTestTextRange(run.range.startPosition,run.range.length,
                        line.x,line.y,metrics.data(),count,&count))||!count)continue;
                    const auto& hit=metrics.front();
                    int top=full?0:(header?px(bookmarksBar?128:96):0);
                    clientPoint->x=int(std::lround((hit.left+hit.width*.5f)*view.scale));
                    clientPoint->y=top+int(std::lround((hit.top+hit.height*.5f)*view.scale))-tab.viewport.offset;
                    return url;
                }
            }
        }
        return url;
    }
    return {};
}
std::wstring documentStatusLink(int x,int y){
    auto hovered=documentLink(x,y);
    return hovered.empty()?focusedDocumentLink():hovered;
}
int formControlAt(int x,int y){
    auto& tab=tabs[active];
    int top=full?0:(header?px(bookmarksBar?128:96):0);
    if(!tab.response||y<top||dropdown)return -1;
    auto doc=tab.response->document;
    if(!doc||!doc->layout)return -1;
    auto& view=*doc->layout;
    float position=(y-top+std::min(tab.viewport.offset,tab.viewport.limit))/view.scale;
    float horizontal=x/view.scale;
    int summary=-1;
    for(const auto& box:view.boxes){
        auto control=box.style->control;
        if(!(box.style->flags&web::Disabled)&&
           (control==web::Control::Checkbox||control==web::Control::Radio||control==web::Control::Select||
            control==web::Control::Text||control==web::Control::TextArea||
            control==web::Control::Range||
            box.style->summaryElement||
            (control==web::Control::Button&&(box.style->flags&(web::Submit|web::Reset))))&&
           horizontal>=box.x&&horizontal<=box.x+box.width&&position>=box.y&&position<=box.y+box.height&&
           view.pointVisible(*doc,box.style->domNodeId,horizontal,position,false)){
            int index=int(box.style-doc->items.data());
            if(!box.style->summaryElement)return index;
            summary=index;
        }
    }
    for(const auto& line:view.lines){
        if(view.orderedLines&&line.y>position)break;
        if(line.y>position||line.y+line.height<=position)continue;
        BOOL trailing=FALSE,inside=FALSE;
        DWRITE_HIT_TEST_METRICS hit{};
        if(FAILED(line.layout->HitTestPoint(horizontal-line.x,position-line.y,&trailing,&inside,&hit))||!inside)continue;
        for(const auto& run:line.runs){
            if(hit.textPosition<run.range.startPosition||hit.textPosition-run.range.startPosition>=run.range.length||
               !view.pointVisible(*doc,run.item->domNodeId,horizontal,position,true))continue;
            auto target=doc->read(run.item->labelFor);
            auto implicitLabel=run.item->implicitLabel;
            if(target.empty()&&!implicitLabel)return summary;
            web::DisclosureVisibility disclosure;
            for(size_t i=0;i<doc->items.size();++i){
                const auto& item=doc->items[i];
                if(!disclosure.visit(item)||item.kind!=web::Kind::Open)continue;
                bool associated=target.empty()?implicitLabel&&item.implicitLabel==implicitLabel:doc->read(item.elementId)==target;
                if(!associated)continue;
                auto control=item.control;
                if(item.flags&web::Disabled)return -1;
                if(control==web::Control::Checkbox||control==web::Control::Radio||control==web::Control::Select||
                   control==web::Control::Text||control==web::Control::TextArea||
                   control==web::Control::Range||
                   (control==web::Control::Button&&(item.flags&(web::Submit|web::Reset))))return int(i);
                if(!target.empty())return -1;
            }
            return -1;
        }
    }
    return summary;
}
int tabIndexElementAt(int x,int y){
    auto& tab=tabs[active];
    int top=full?0:(header?px(bookmarksBar?128:96):0);
    if(!tab.response||y<top||dropdown)return -1;
    auto doc=tab.response->document;
    if(!doc||!doc->layout)return -1;
    auto& view=*doc->layout;
    float position=(y-top+std::min(tab.viewport.offset,tab.viewport.limit))/view.scale;
    float horizontal=x/view.scale;
    int target=-1;
    float targetArea=std::numeric_limits<float>::max();
    for(const auto& box:view.boxes){
        const auto& item=*box.style;
        if(item.kind!=web::Kind::Open||item.control!=web::Control::None||item.summaryElement||item.linkId||!item.hasTabIndex||
           !item.domNodeId||horizontal<box.x||horizontal>box.x+box.width||position<box.y||position>box.y+box.height||
           !view.pointVisible(*doc,item.domNodeId,horizontal,position,false))continue;
        const float area=std::max(0.f,box.width)*std::max(0.f,box.height);
        if(area<=targetArea){target=int(&item-doc->items.data());targetArea=area;}
    }
    return target;
}
namespace {
int rangeDragItem=-1;
Identity rangeDragTab=0;
bool setRangeFromPoint(int index,int x){
    auto& tab=tabs[active];
    if(!tab.response||!tab.response->document||!tab.response->document->layout||
       index<0||size_t(index)>=tab.response->document->items.size())return false;
    auto& doc=*tab.response->document;
    const auto& item=doc.items[index];
    if(item.control!=web::Control::Range)return false;
    auto& view=*doc.layout;
    for(const auto& box:view.boxes)if(box.style==&item){
        float left=box.x+8.f,right=std::max(left+1.f,box.x+box.width-8.f);
        double progress=std::clamp(double((x/view.scale-left)/(right-left)),0.0,1.0);
        auto state=web::rangeState(doc,item);
        web::setRangeValue(doc,item,std::lerp(state.minimum,state.maximum,progress));
        return true;
    }
    return false;
}
}
bool beginRangeInput(HWND window,int x,int y){
    auto index=formControlAt(x,y);
    if(index<0||!tabs[active].response||!tabs[active].response->document||
       tabs[active].response->document->items[index].control!=web::Control::Range)return false;
    if(!focusFormControl(window,index))return false;
    rangeDragItem=index;
    rangeDragTab=tabs[active].uid;
    SetCapture(window);
    setRangeFromPoint(index,x);
    InvalidateRect(window,nullptr,FALSE);
    return true;
}
bool moveRangeInput(HWND window,int x,int){
    if(rangeDragItem<0)return false;
    if(tabs[active].uid!=rangeDragTab){cancelRangeInput();return false;}
    setRangeFromPoint(rangeDragItem,x);
    InvalidateRect(window,nullptr,FALSE);
    return true;
}
bool endRangeInput(HWND window,int x,int){
    if(rangeDragItem<0)return false;
    setRangeFromPoint(rangeDragItem,x);
    rangeDragItem=-1;rangeDragTab=0;
    if(GetCapture()==window)ReleaseCapture();
    InvalidateRect(window,nullptr,FALSE);
    return true;
}
void cancelRangeInput(){rangeDragItem=-1;rangeDragTab=0;}
namespace {
bool keyboardFocusable(const web::Item& item){
    if(item.kind!=web::Kind::Open||(item.flags&web::Disabled))return false;
    if(item.summaryElement)return true;
    return item.control==web::Control::Text||item.control==web::Control::TextArea||
           item.control==web::Control::Checkbox||item.control==web::Control::Radio||
           item.control==web::Control::Select||item.control==web::Control::Range||
           (item.control==web::Control::Button&&(item.flags&(web::Submit|web::Reset)));
}
bool sameRadioGroup(const web::Document& doc,unsigned a,unsigned b){
    if(a>=doc.items.size()||b>=doc.items.size())return false;
    const auto& first=doc.items[a];
    const auto& second=doc.items[b];
    if(first.kind!=web::Kind::Open||second.kind!=web::Kind::Open||
       first.control!=web::Control::Radio||second.control!=web::Control::Radio||first.formId!=second.formId)return false;
    auto name=doc.read(first.name);
    return !name.empty()&&name==doc.read(second.name);
}
struct FocusTarget {bool link=false,element=false;unsigned id=0,item=0;int tabIndex=0;};
std::vector<FocusTarget> documentTabTargets(const web::Document& doc){
    std::vector<FocusTarget> targets;
    std::unordered_map<std::wstring,size_t> radioGroups;
    std::unordered_map<unsigned,size_t> links;
    std::vector<bool> selected;
    web::DisclosureVisibility disclosure;
    for(unsigned i=0;i<doc.items.size();++i){
        const auto& item=doc.items[i];
        if(!disclosure.visit(item))continue;
        if((item.kind==web::Kind::Open||item.kind==web::Kind::Text||item.kind==web::Kind::Image)&&
           item.control==web::Control::None&&item.linkId&&item.link.length&&!links.contains(item.linkId)){
            links.emplace(item.linkId,targets.size());
            if(!item.hasTabIndex||item.tabIndex>=0){
                targets.push_back({true,false,item.linkId,i,item.hasTabIndex?item.tabIndex:0});
                selected.push_back(false);
            }
        }
        if(item.kind==web::Kind::Open&&item.control==web::Control::None&&!item.summaryElement&&!item.linkId&&
           item.hasTabIndex&&item.tabIndex>=0){
            targets.push_back({false,true,item.domNodeId,i,item.tabIndex});
            selected.push_back(false);
            continue;
        }
        if(!keyboardFocusable(item)||(item.hasTabIndex&&item.tabIndex<0))continue;
        auto name=item.control==web::Control::Radio?doc.read(item.name):std::wstring_view{};
        if(name.empty()){
            targets.push_back({false,false,0,i,item.hasTabIndex?item.tabIndex:0});
            selected.push_back(false);
            continue;
        }
        std::wstring key=std::to_wstring(item.formId);
        key.push_back(L'\0');
        key.append(name);
        auto [group,inserted]=radioGroups.emplace(std::move(key),targets.size());
        if(inserted){
            targets.push_back({false,false,0,i,item.hasTabIndex?item.tabIndex:0});
            selected.push_back(false);
        }
        if((item.flags&web::Checked)&&!selected[group->second]){
            targets[group->second].item=i;
            targets[group->second].tabIndex=item.hasTabIndex?item.tabIndex:0;
            selected[group->second]=true;
        }
    }
    std::stable_sort(targets.begin(),targets.end(),[](const FocusTarget& first,const FocusTarget& second){
        const bool firstPositive=first.tabIndex>0,secondPositive=second.tabIndex>0;
        if(firstPositive!=secondPositive)return firstPositive;
        return firstPositive&&first.tabIndex<second.tabIndex;
    });
    return targets;
}
bool ensureFocusedControlVisible(HWND window,web::Document& doc,int index){
    if(!doc.layout){InvalidateRect(window,nullptr,FALSE);UpdateWindow(window);}
    if(!doc.layout||index<0||size_t(index)>=doc.items.size())return false;
    const web::Box* box=nullptr;
    for(const auto& candidate:doc.layout->boxes)
        if(candidate.style==&doc.items[index]){box=&candidate;break;}
    if(!box)return false;
    auto& tab=tabs[active];
    RECT client{};GetClientRect(window,&client);
    int start=full?0:(header?px(bookmarksBar?128:96):0);
    auto top=int(std::lround(box->y*doc.layout->scale));
    auto bottom=int(std::lround((box->y+box->height)*doc.layout->scale));
    int next=tab.viewport.offset;
    if(top<next)next=top;
    else if(bottom>next+client.bottom-start)next=bottom-(client.bottom-start);
    next=std::clamp(next,0,tab.viewport.limit);
    if(next!=tab.viewport.offset){
        tab.viewport.offset=next;
        InvalidateRect(window,nullptr,FALSE);
        UpdateWindow(window);
    }
    return true;
}
bool ensureFocusedLinkVisible(HWND window,web::Document& doc,unsigned linkId){
    if(!doc.layout){InvalidateRect(window,nullptr,FALSE);UpdateWindow(window);}
    if(!doc.layout||!linkId)return false;
    float targetTop=std::numeric_limits<float>::max(),targetBottom=0;
    for(const auto& line:doc.layout->lines){
        bool found=std::any_of(line.runs.begin(),line.runs.end(),[&](const auto& run){return run.item->linkId==linkId;});
        if(!found)continue;
        targetTop=std::min(targetTop,line.y);
        targetBottom=std::max(targetBottom,line.y+line.height);
    }
    if(targetTop==std::numeric_limits<float>::max())return false;
    auto& tab=tabs[active];
    RECT client{};GetClientRect(window,&client);
    int start=full?0:(header?px(bookmarksBar?128:96):0);
    auto top=int(std::lround(targetTop*doc.layout->scale));
    auto bottom=int(std::lround(targetBottom*doc.layout->scale));
    int next=tab.viewport.offset;
    if(top<next)next=top;
    else if(bottom>next+client.bottom-start)next=bottom-(client.bottom-start);
    next=std::clamp(next,0,tab.viewport.limit);
    if(next!=tab.viewport.offset){
        tab.viewport.offset=next;
        InvalidateRect(window,nullptr,FALSE);
        UpdateWindow(window);
    }
    return true;
}
bool focusDocumentLink(HWND window,web::Document& doc,unsigned linkId){
    if(!linkId)return false;
    if(web::formEditor&&GetFocus()==web::formEditor)hideFormEditor(window);
    doc.focusedLink=linkId;
    doc.focusedControl=~0u;
    doc.focusedNode=0;
    ensureFocusedLinkVisible(window,doc,linkId);
    SetFocus(window);
    InvalidateRect(window,nullptr,FALSE);
    return true;
}
bool focusDocumentElementImpl(HWND window,int index){
    auto& tab=tabs[active];
    if(!tab.response||!tab.response->document||index<0||size_t(index)>=tab.response->document->items.size())return false;
    auto& doc=*tab.response->document;
    const auto& item=doc.items[size_t(index)];
    if(item.kind!=web::Kind::Open||item.control!=web::Control::None||item.linkId||!item.hasTabIndex||!item.domNodeId)
        return false;
    if(web::formEditor&&GetFocus()==web::formEditor)hideFormEditor(window);
    doc.focusedNode=item.domNodeId;
    doc.focusedLink=0;
    doc.focusedControl=~0u;
    ensureFocusedControlVisible(window,doc,index);
    SetFocus(window);
    InvalidateRect(window,nullptr,FALSE);
    return true;
}
bool focusDocumentTarget(HWND window,web::Document& doc,const FocusTarget& target){
    if(target.link)return focusDocumentLink(window,doc,target.id);
    if(target.element)return focusDocumentElementImpl(window,int(target.item));
    return focusFormControl(window,int(target.item));
}
bool moveSelectSelection(web::Document& doc,int index,WPARAM key){
    if(index<0||size_t(index)>=doc.items.size())return false;
    const auto& select=doc.items[index];
    if(select.control!=web::Control::Select||(select.flags&web::Multiple))return false;
    bool home=key==VK_HOME,end=key==VK_END;
    int step=0;
    if(key==VK_DOWN||key==VK_RIGHT||key==VK_NEXT)step=key==VK_NEXT?10:1;
    else if(key==VK_UP||key==VK_LEFT||key==VK_PRIOR)step=key==VK_PRIOR?-10:-1;
    else if(!home&&!end)return false;
    if((key==VK_LEFT||key==VK_RIGHT)&&(select.flags&web::Rtl))step=-step;
    std::vector<unsigned> options,enabled;
    for(unsigned i=0;i<doc.items.size();++i){
        const auto& option=doc.items[i];
        if(option.control!=web::Control::Select||!(option.flags&web::SelectOption)||option.controlId!=select.controlId)continue;
        options.push_back(i);
        if(!(option.flags&web::Disabled))enabled.push_back(i);
    }
    if(enabled.empty())return true;
    web::DomNodeId current=0;
    if(auto value=doc.formSelections.find(select.domNodeId);value!=doc.formSelections.end())current=value->second;
    auto currentAt=std::find_if(options.begin(),options.end(),[&](unsigned option){return doc.items[option].domNodeId==current;});
    if(currentAt==options.end())for(auto option=options.begin();option!=options.end();++option)
        if(doc.items[*option].flags&web::Checked){currentAt=option;break;}
    int target=-1;
    if(home)target=int(enabled.front());
    else if(end)target=int(enabled.back());
    else{
        if(currentAt==options.end())target=int(step<0?enabled.back():enabled.front());
        else{
            int position=int(currentAt-options.begin());
            int candidate=std::clamp(position+step,0,int(options.size())-1);
            int direction=step<0?-1:1;
            while(candidate>=0&&candidate<int(options.size())&&
                  (doc.items[options[size_t(candidate)]].flags&web::Disabled))candidate+=direction;
            if(candidate>=0&&candidate<int(options.size()))target=int(options[size_t(candidate)]);
        }
    }
    if(target>=0)selectFormOption(index,target);
    return true;
}
}
bool focusDocumentElement(HWND window,int index){return focusDocumentElementImpl(window,index);}
bool focusDocumentBoundary(HWND window,bool backwards){
    if(!tabs[active].response||!tabs[active].response->document)return false;
    auto& doc=*tabs[active].response->document;
    auto targets=documentTabTargets(doc);
    if(targets.empty())return false;
    return focusDocumentTarget(window,doc,backwards?targets.back():targets.front());
}
bool focusFormControl(HWND window,int index){
    auto& tab=tabs[active];
    if(!tab.response||!tab.response->document||index<0||size_t(index)>=tab.response->document->items.size())return false;
    auto& doc=*tab.response->document;
    if(!keyboardFocusable(doc.items[index]))return false;
    doc.focusedControl=unsigned(index);
    doc.focusedLink=0;
    doc.focusedNode=0;
    if(web::formEditor&&web::editingDocument()==&doc&&web::formEditorItem==index&&IsWindowVisible(web::formEditor)){
        SetFocus(web::formEditor);
        InvalidateRect(window,nullptr,FALSE);
        return true;
    }
    if(web::formEditor&&GetFocus()==web::formEditor)hideFormEditor(window);
    ensureFocusedControlVisible(window,doc,index);
    const auto& item=doc.items[index];
    if((item.control==web::Control::Text||item.control==web::Control::TextArea)&&!(item.flags&web::ReadOnly)){
        if(openFormEditor(window,index))return true;
    }
    SetFocus(window);
    InvalidateRect(window,nullptr,FALSE);
    return true;
}
bool handleDocumentKey(HWND window,WPARAM key,bool backwards){
    if(!tabs[active].response||!tabs[active].response->document)return false;
    auto& doc=*tabs[active].response->document;
    if(key==VK_TAB){
        auto targets=documentTabTargets(doc);
        if(targets.empty())return false;
        auto current=std::find_if(targets.begin(),targets.end(),[&](const FocusTarget& target){
            return (doc.focusedLink&&target.link&&target.id==doc.focusedLink)||
                   (doc.focusedNode&&target.element&&target.id==doc.focusedNode)||
                   (!doc.focusedLink&&!target.link&&
                    !doc.focusedNode&&
                    (target.item==doc.focusedControl||sameRadioGroup(doc,target.item,doc.focusedControl)));
        });
        if(!doc.focusedLink&&!doc.focusedNode&&doc.focusedControl==~0u)
            return focusDocumentTarget(window,doc,backwards?targets.back():targets.front());
        if(current==targets.end()){
            // A focused node can stop being sequentially focusable after a snapshot update.
            if(doc.focusedLink||doc.focusedNode||doc.focusedControl!=~0u)
                return focusDocumentTarget(window,doc,backwards?targets.back():targets.front());
            return false;
        }
        if(backwards){if(current==targets.begin())return focusDocumentTarget(window,doc,targets.back());--current;}
        else {if(current+1==targets.end())return focusDocumentTarget(window,doc,targets.front());++current;}
        return focusDocumentTarget(window,doc,*current);
    }
    if(doc.focusedLink){
        if(key!=VK_RETURN)return false;
        for(const auto& item:doc.items){
            if(item.linkId!=doc.focusedLink||!item.link.length)continue;
            auto url=std::wstring(doc.read(item.link));
            if(!net::valid(url))return true;
            bool newContext=item.flags&web::LinkNewContext;
            bool privateMode=tabs[active].privateMode;
            if(newContext)newTab(window,false,privateMode);
            navigate(window,std::move(url));
            return true;
        }
        return true;
    }
    if(doc.focusedControl==~0u||doc.focusedControl>=doc.items.size())return false;
    const auto& item=doc.items[doc.focusedControl];
    if(!keyboardFocusable(item))return false;
    if(item.summaryElement&&(key==VK_SPACE||key==VK_RETURN)){
        if(activateFormControl(int(doc.focusedControl)))InvalidateRect(window,nullptr,FALSE);
        return true;
    }
    if(item.control==web::Control::Text&&item.textType==web::TextType::Search&&key==VK_ESCAPE&&
       web::formEditor&&GetFocus()==web::formEditor&&web::formEditorTab==tabs[active].uid&&
       web::formEditorItem==int(doc.focusedControl)){
        if(GetWindowTextLengthW(web::formEditor)>0){
            doc.formValues[item.domNodeId]=L"";
            web::dirtyFormEditor=true;
            web::syncingFormEditor=true;
            SetWindowTextW(web::formEditor,L"");
            web::syncingFormEditor=false;
            InvalidateRect(window,nullptr,FALSE);
        }
        return true;
    }
    if(item.control==web::Control::Text&&key==VK_RETURN)
        return submitFormOnEnter(window,doc,int(doc.focusedControl));
    if(item.control==web::Control::Text&&item.textType==web::TextType::Number&&
       (key==VK_UP||key==VK_DOWN))
        return stepNumberInput(window,doc,doc.focusedControl,key==VK_UP?1:-1);
    if(item.control==web::Control::Select&&moveSelectSelection(doc,int(doc.focusedControl),key)){
        InvalidateRect(window,nullptr,FALSE);
        return true;
    }
    if(item.control==web::Control::Radio&&
       (key==VK_LEFT||key==VK_RIGHT||key==VK_UP||key==VK_DOWN)&&!doc.read(item.name).empty()){
        std::vector<unsigned> group;
        web::DisclosureVisibility disclosure;
        for(unsigned i=0;i<doc.items.size();++i)
            if(disclosure.visit(doc.items[i])&&keyboardFocusable(doc.items[i])&&sameRadioGroup(doc,doc.focusedControl,i))
                group.push_back(i);
        if(group.empty())return false;
        bool previous=key==VK_LEFT||key==VK_UP;
        if((key==VK_LEFT||key==VK_RIGHT)&&(item.flags&web::Rtl))previous=!previous;
        auto at=std::find(group.begin(),group.end(),doc.focusedControl);
        if(at==group.end())return false;
        auto position=size_t(at-group.begin());
        auto next=previous?(position+group.size()-1)%group.size():(position+1)%group.size();
        activateFormControl(int(group[next]));
        focusFormControl(window,int(group[next]));
        InvalidateRect(window,nullptr,FALSE);
        return true;
    }
    if(item.control==web::Control::Range){
        auto state=web::rangeState(doc,item);
        double value=state.value;
        if(key==VK_HOME)value=state.minimum;
        else if(key==VK_END)value=state.maximum;
        else if(key==VK_LEFT||key==VK_DOWN)value-=state.step;
        else if(key==VK_RIGHT||key==VK_UP)value+=state.step;
        else if(key==VK_PRIOR)value+=state.step*10;
        else if(key==VK_NEXT)value-=state.step*10;
        else return false;
        web::setRangeValue(doc,item,value);
        InvalidateRect(window,nullptr,FALSE);
        return true;
    }
    if(key==VK_SPACE&&(item.control==web::Control::Checkbox||item.control==web::Control::Radio)){
        if(activateFormControl(int(doc.focusedControl))){InvalidateRect(window,nullptr,FALSE);return true;}
    }
    bool selectNavigation=key==VK_UP||key==VK_DOWN||key==VK_HOME||key==VK_END||
                          key==VK_PRIOR||key==VK_NEXT;
    if(item.control==web::Control::Select&&
       ((key==VK_RETURN||key==VK_SPACE)||((item.flags&web::Multiple)&&selectNavigation))){
        if(!ensureFocusedControlVisible(window,doc,int(doc.focusedControl)))return true;
        for(const auto& box:doc.layout->boxes)if(box.style==&item){
            int top=full?0:(header?px(bookmarksBar?128:96):0);
            int x=int(std::lround((box.x+box.width*.5f)*doc.layout->scale));
            int y=top+int(std::lround((box.y+box.height*.5f)*doc.layout->scale))-tabs[active].viewport.offset;
            openSelectMenu(window,int(doc.focusedControl),x,y);
            InvalidateRect(window,nullptr,FALSE);
            return true;
        }
        return true;
    }
    if((key==VK_RETURN||key==VK_SPACE)&&item.control==web::Control::Button){
        if(item.flags&web::Submit)return submitForm(window,int(doc.focusedControl));
        if(item.flags&web::Reset)return resetForm(window,int(doc.focusedControl));
    }
    return false;
}
namespace {
std::wstring normalizeFormText(std::wstring_view input){
    std::wstring output;
    output.reserve(input.size());
    for(size_t i=0;i<input.size();++i){
        if(input[i]==L'\r'){
            if(i+1<input.size()&&input[i+1]==L'\n')++i;
            output+=L"\r\n";
        }else if(input[i]==L'\n')output+=L"\r\n";
        else output+=input[i];
    }
    return output;
}
std::string formEncode(std::wstring_view input){
    auto encoded=::encoded(std::wstring(input));
    std::string output;
    output.reserve(encoded.size());
    for(size_t i=0;i<encoded.size();++i){
        if(encoded[i]==L'%'&&i+2<encoded.size()&&encoded[i+1]==L'2'&&encoded[i+2]==L'0'){
            output+='+';i+=2;
        }else output+=char(encoded[i]);
    }
    return output;
}
std::wstring_view trimInputSpace(std::wstring_view value){
    auto space=[](wchar_t c){return c==L' '||c==L'\t'||c==L'\r'||c==L'\n'||c==L'\f';};
    while(!value.empty()&&space(value.front()))value.remove_prefix(1);
    while(!value.empty()&&space(value.back()))value.remove_suffix(1);
    return value;
}
bool validEmailAddress(std::wstring_view value){
    auto at=value.find(L'@');
    if(at==value.npos||at==0||at+1==value.size()||value.find(L'@',at+1)!=value.npos)return false;
    auto local=value.substr(0,at),domain=value.substr(at+1);
    if(local.front()==L'.'||local.back()==L'.'||local.find(L"..")!=local.npos||domain.front()==L'.'||domain.back()==L'.')return false;
    constexpr std::wstring_view localMarks=L".!#$%&'*+/=?^_`{|}~-";
    for(wchar_t c:local)
        if(!((c>=L'a'&&c<=L'z')||(c>=L'A'&&c<=L'Z')||(c>=L'0'&&c<=L'9')||localMarks.find(c)!=localMarks.npos))return false;
    size_t start=0;
    while(start<domain.size()){
        auto dot=domain.find(L'.',start);
        auto label=domain.substr(start,dot==domain.npos?domain.size()-start:dot-start);
        if(label.empty()||label.front()==L'-'||label.back()==L'-')return false;
        for(wchar_t c:label)
            if(!((c>=L'a'&&c<=L'z')||(c>=L'A'&&c<=L'Z')||(c>=L'0'&&c<=L'9')||c==L'-'))return false;
        if(dot==domain.npos)break;
        start=dot+1;
    }
    return true;
}
bool normalizeEmailValue(std::wstring_view value,bool multiple,std::wstring& normalized){
    normalized.clear();
    if(value.empty()||(multiple&&trimInputSpace(value).empty()))return true;
    if(!multiple){
        auto trimmed=trimInputSpace(value);
        normalized.assign(trimmed);
        return normalized.empty()||validEmailAddress(normalized);
    }
    size_t start=0;
    while(start<=value.size()){
        auto comma=value.find(L',',start);
        auto address=trimInputSpace(value.substr(start,comma==value.npos?value.size()-start:comma-start));
        if(!validEmailAddress(address))return false;
        if(!normalized.empty())normalized+=L',';
        normalized.append(address);
        if(comma==value.npos)break;
        start=comma+1;
    }
    return true;
}
bool normalizeUrlValue(std::wstring_view value,std::wstring& normalized){
    normalized.assign(trimInputSpace(value));
    if(normalized.empty())return true;
    for(wchar_t c:normalized)if(c<=0x20||c==0x7f)return false;
    return net::valid(normalized);
}
bool parseFiniteNumber(std::wstring_view value,double& number){
    if(value.empty())return false;
    size_t i=0;
    if(value[i]==L'+'||value[i]==L'-')++i;
    size_t digits=0;
    while(i<value.size()&&value[i]>=L'0'&&value[i]<=L'9'){++i;++digits;}
    if(i<value.size()&&value[i]==L'.'){
        ++i;
        while(i<value.size()&&value[i]>=L'0'&&value[i]<=L'9'){++i;++digits;}
    }
    if(!digits)return false;
    if(i<value.size()&&(value[i]==L'e'||value[i]==L'E')){
        ++i;
        if(i<value.size()&&(value[i]==L'+'||value[i]==L'-'))++i;
        size_t exponentDigits=0;
        while(i<value.size()&&value[i]>=L'0'&&value[i]<=L'9'){++i;++exponentDigits;}
        if(!exponentDigits)return false;
    }
    if(i!=value.size())return false;
    std::string ascii;
    ascii.reserve(value.size());
    for(wchar_t c:value){if(c>127)return false;ascii+=char(c);}
    auto* begin=ascii.data();
    auto* end=begin+ascii.size();
    if(*begin=='+')++begin;
    auto parsed=std::from_chars(begin,end,number,std::chars_format::general);
    return parsed.ec==std::errc{}&&parsed.ptr==end&&std::isfinite(number);
}
bool normalizeNumberValue(std::wstring_view value,std::wstring& normalized,double& number){
    normalized.assign(trimInputSpace(value));
    if(normalized.empty()){number=0;return true;}
    return parseFiniteNumber(normalized,number);
}
struct NumberConstraints {
    double minimum=0,maximum=0,base=0,step=1;
    bool hasMinimum=false,hasMaximum=false,anyStep=false;
};
NumberConstraints numberConstraints(const web::Document& doc,const web::Item& field){
    NumberConstraints limits;
    limits.hasMinimum=parseFiniteNumber(doc.read(field.minValue),limits.minimum);
    limits.hasMaximum=parseFiniteNumber(doc.read(field.maxValue),limits.maximum);
    if(limits.hasMinimum)limits.base=limits.minimum;
    else if(field.flags&web::HasValue){
        double initial=0;
        if(parseFiniteNumber(doc.read(field.value),initial))limits.base=initial;
    }
    auto stepText=doc.read(field.stepValue);
    limits.anyStep=stepText.size()==3&&
        (stepText[0]==L'a'||stepText[0]==L'A')&&(stepText[1]==L'n'||stepText[1]==L'N')&&(stepText[2]==L'y'||stepText[2]==L'Y');
    double customStep=0;
    if(parseFiniteNumber(stepText,customStep)&&customStep>0)limits.step=customStep;
    return limits;
}
long double stepTolerance(long double quotient){
    return std::min(1e-7L,std::max(1e-12L,std::abs(quotient)*8*std::numeric_limits<double>::epsilon()));
}
bool numberWithinConstraints(const web::Document& doc,const web::Item& field,double value){
    const auto limits=numberConstraints(doc,field);
    if(limits.hasMinimum&&value<limits.minimum)return false;
    if(limits.hasMaximum&&value>limits.maximum)return false;
    if(limits.anyStep)return true;
    long double quotient=(static_cast<long double>(value)-limits.base)/limits.step;
    if(!std::isfinite(quotient))return false;
    return std::abs(quotient-std::round(quotient))<=stepTolerance(quotient);
}
std::wstring formFieldValue(const web::Document& doc,const web::Item& field,size_t index){
    if(field.control==web::Control::Text){
        if(auto value=doc.formValues.find(field.domNodeId);value!=doc.formValues.end())return value->second;
        return field.flags&web::HasValue?std::wstring(doc.read(field.value)):L"";
    }
    if(field.control==web::Control::Range){
        if(auto value=doc.formValues.find(field.domNodeId);value!=doc.formValues.end())return value->second;
        return std::to_wstring(web::rangeState(doc,field).value);
    }
    if(field.control==web::Control::TextArea){
        if(auto value=doc.formValues.find(field.domNodeId);value!=doc.formValues.end())return value->second;
        std::wstring value;
        for(size_t i=index+1;i<doc.items.size();++i){
            const auto& child=doc.items[i];
            if(child.kind==web::Kind::Close&&child.controlId==field.controlId)break;
            if(child.controlId!=field.controlId)continue;
            if(child.kind==web::Kind::Text)value+=doc.read(child.text);
            else if(child.kind==web::Kind::Break)value+=L'\n';
        }
        return value;
    }
    if(field.control==web::Control::Checkbox||field.control==web::Control::Radio){
        if(!(field.flags&web::Checked))return {};
        return field.flags&web::HasValue?std::wstring(doc.read(field.value)):L"on";
    }
    if(field.control==web::Control::Select){
        web::DomNodeId selected=0;
        if(auto value=doc.formSelections.find(field.domNodeId);value!=doc.formSelections.end())selected=value->second;
        for(unsigned i=0;i<doc.items.size();++i){
            const auto& option=doc.items[i];
            if(option.control!=web::Control::Select||!(option.flags&web::SelectOption)||option.controlId!=field.controlId)continue;
            if(!(option.flags&web::Disabled)&&
               (selected==option.domNodeId||(!selected&&(option.flags&web::Checked))))
                return std::wstring(doc.read(option.optionValue));
        }
        return {};
    }
    if(field.control==web::Control::Hidden)return field.flags&web::HasValue?std::wstring(doc.read(field.value)):L"";
    if(field.control==web::Control::Button&&(field.flags&web::Submit)){
        if(field.flags&web::HasValue)return std::wstring(doc.read(field.value));
        return {};
    }
    return {};
}
bool stepNumberInput(HWND window,web::Document& doc,unsigned index,int direction){
    if(index>=doc.items.size()||!direction)return false;
    auto& field=doc.items[index];
    if(field.control!=web::Control::Text||field.textType!=web::TextType::Number||
       (field.flags&(web::Disabled|web::ReadOnly)))return true;
    auto& tab=tabs[active];
    if(!web::formEditor||GetFocus()!=web::formEditor||web::formEditorTab!=tab.uid||
       web::formEditorItem!=int(index))return false;

    const auto [minimum,maximum,stepBase,step,hasMinimum,hasMaximum,anyStep]=numberConstraints(doc,field);
    if(anyStep)return true;
    if(hasMinimum&&hasMaximum&&minimum>maximum)return true;

    long double base=stepBase,increment=step;
    if(hasMinimum&&hasMaximum){
        auto first=std::ceil((static_cast<long double>(minimum)-base)/increment);
        auto last=std::floor((static_cast<long double>(maximum)-base)/increment);
        if(first>last)return true;
    }
    auto currentText=formFieldValue(doc,field,index);
    double parsedCurrent=0;
    if(!currentText.empty()&&!parseFiniteNumber(currentText,parsedCurrent))parsedCurrent=0;
    long double current=parsedCurrent;
    auto quotient=(current-base)/increment;
    if(!std::isfinite(quotient))return true;
    auto nearest=std::round(quotient);
    auto tolerance=stepTolerance(quotient);
    long double stepIndex;
    if(std::abs(quotient-nearest)>tolerance)
        stepIndex=direction>0?std::floor(quotient)+1:std::ceil(quotient)-1;
    else stepIndex=nearest+direction;
    long double next=base+stepIndex*increment;
    if(hasMinimum&&next<minimum){
        auto first=std::ceil((static_cast<long double>(minimum)-base)/increment);
        next=base+first*increment;
    }
    if(hasMaximum&&next>maximum){
        auto last=std::floor((static_cast<long double>(maximum)-base)/increment);
        next=base+last*increment;
    }
    if(!std::isfinite(next)||(direction>0&&next<current)||(direction<0&&next>current))return true;
    double value=static_cast<double>(next);
    if(!std::isfinite(value))return true;
    char encoded[64]{};
    auto converted=std::to_chars(encoded,encoded+sizeof(encoded),value,std::chars_format::general);
    if(converted.ec!=std::errc{})return true;
    std::wstring text;
    text.reserve(size_t(converted.ptr-encoded));
    for(auto at=encoded;at!=converted.ptr;++at)text.push_back(wchar_t(*at));
    if(text==currentText)return true;

    doc.formValues[field.domNodeId]=text;
    web::dirtyFormEditor=true;
    web::syncingFormEditor=true;
    SetWindowTextW(web::formEditor,text.c_str());
    SendMessageW(web::formEditor,EM_SETSEL,text.size(),text.size());
    web::syncingFormEditor=false;
    InvalidateRect(window,nullptr,FALSE);
    return true;
}
int invalidFormField(const web::Document& doc,unsigned formId){
    for(size_t i=0;i<doc.items.size();++i){
        const auto& field=doc.items[i];
        if(field.kind!=web::Kind::Open||field.formId!=formId||
           (field.flags&(web::Disabled|web::ReadOnly)))continue;
        if(field.control==web::Control::Checkbox){
            if((field.flags&web::Required)&&!(field.flags&web::Checked))return int(i);
        }else if(field.control==web::Control::Radio&&(field.flags&web::Required)){
            auto name=doc.read(field.name);
            bool checked=false;
            for(const auto& candidate:doc.items){
                if(candidate.kind==web::Kind::Open&&candidate.formId==formId&&candidate.control==web::Control::Radio&&
                   (candidate.flags&web::Checked)&&!(candidate.flags&web::Disabled)&&
                   (name.empty()?&candidate==&field:doc.read(candidate.name)==name)){
                    checked=true;break;
                }
            }
            if(!checked)return int(i);
        }else if(field.control==web::Control::Text||field.control==web::Control::TextArea){
            auto value=formFieldValue(doc,field,i);
            if(field.control==web::Control::Text&&field.textType==web::TextType::Email){
                std::wstring normalized;
                if(!normalizeEmailValue(value,field.flags&web::Multiple,normalized))return int(i);
                value=std::move(normalized);
            }else if(field.control==web::Control::Text&&field.textType==web::TextType::Url){
                std::wstring normalized;
                if(!normalizeUrlValue(value,normalized))return int(i);
                value=std::move(normalized);
            }else if(field.control==web::Control::Text&&field.textType==web::TextType::Number){
                std::wstring normalized;
                double number=0;
                if(!normalizeNumberValue(value,normalized,number)||(!normalized.empty()&&!numberWithinConstraints(doc,field,number)))return int(i);
                value=std::move(normalized);
            }
            if((field.flags&web::Required)&&value.empty())return int(i);
            if(!value.empty()&&value.size()<field.minLength&&doc.formValues.contains(field.domNodeId))return int(i);
        }else if(field.control==web::Control::Select&&(field.flags&web::Required)){
            bool selected=false;
            for(const auto& option:doc.items)
                if(option.control==web::Control::Select&&(option.flags&web::SelectOption)&&
                   option.controlId==field.controlId&&(option.flags&web::Checked)&&!(option.flags&web::Disabled)&&
                   !doc.read(option.optionValue).empty()){
                    selected=true;break;
                }
            if(!selected)return int(i);
        }
    }
    return -1;
}
}
bool buildFormRequest(const web::Document& doc,int submitIndex,std::wstring& url,std::wstring& method,std::string& body){
    if(submitIndex<0||size_t(submitIndex)>=doc.items.size())return false;
    const auto& submitter=doc.items[submitIndex];
    bool submitButton=submitter.control==web::Control::Button&&(submitter.flags&web::Submit);
    bool implicitInput=submitter.control==web::Control::Text;
    if(submitter.kind!=web::Kind::Open||(!submitButton&&!implicitInput)||
       (submitter.flags&web::Disabled)||!submitter.formId||!submitter.formValid)return false;
    method=submitter.formPost?L"POST":L"GET";
    url=std::wstring(doc.read(submitter.formAction));
    if(url.empty()&&!tabs.empty())url=tabs[active].location;
    if(!net::valid(url))return false;
    body.clear();
    bool first=true;
    auto appendPair=[&](std::wstring_view name,std::wstring_view value){
        if(!first)body+='&';
        first=false;
        body+=formEncode(name);
        body+='=';
        body+=formEncode(value);
        return body.size()<=65536;
    };
    for(size_t i=0;i<doc.items.size();++i){
        const auto& field=doc.items[i];
        if(field.formId!=submitter.formId||doc.read(field.name).empty())continue;
        if(field.flags&web::Disabled)continue;
        if((field.control==web::Control::Checkbox||field.control==web::Control::Radio)&&!(field.flags&web::Checked))continue;
        bool hidden=field.control==web::Control::Hidden&&field.kind==web::Kind::Text;
        if(!hidden&&field.kind!=web::Kind::Open)continue;
        if(field.control==web::Control::Button&&int(i)!=submitIndex)continue;
        if(field.control==web::Control::Button&&!(field.flags&web::Submit))continue;
        if(field.control!=web::Control::Text&&field.control!=web::Control::TextArea&&
           field.control!=web::Control::Checkbox&&field.control!=web::Control::Radio&&
           field.control!=web::Control::Select&&field.control!=web::Control::Button&&field.control!=web::Control::Range&&
           field.control!=web::Control::Hidden)continue;
        if(field.control==web::Control::Select&&(field.flags&web::Multiple)){
            for(const auto& option:doc.items){
                if(option.control==web::Control::Select&&(option.flags&web::SelectOption)&&
                   option.controlId==field.controlId&&(option.flags&web::Checked)&&!(option.flags&web::Disabled)&&
                   !appendPair(doc.read(field.name),doc.read(option.optionValue)))return false;
            }
            continue;
        }
        auto value=formFieldValue(doc,field,i);
        if(field.control==web::Control::Text&&field.textType==web::TextType::Email){
            std::wstring normalized;
            if(normalizeEmailValue(value,field.flags&web::Multiple,normalized))value=std::move(normalized);
        }else if(field.control==web::Control::Text&&field.textType==web::TextType::Url){
            std::wstring normalized;
            if(normalizeUrlValue(value,normalized))value=std::move(normalized);
        }else if(field.control==web::Control::Text&&field.textType==web::TextType::Number){
            std::wstring normalized;
            double number=0;
            if(normalizeNumberValue(value,normalized,number))value=std::move(normalized);
        }
        if(field.control==web::Control::TextArea)value=normalizeFormText(value);
        if(!appendPair(doc.read(field.name),value))return false;
    }
    if(method==L"GET"&&!body.empty()){
        auto fragment=url.find(L'#');
        auto suffix=fragment==url.npos?std::wstring{}:url.substr(fragment);
        if(fragment!=url.npos)url.resize(fragment);
        url+=url.find(L'?')==url.npos?L"?":L"&";
        url.append(body.begin(),body.end());
        url+=suffix;
        body.clear();
    }
    return url.size()<=32767;
}
bool submitForm(HWND window,int submitIndex){
    auto& tab=tabs[active];
    if(!tab.response||!tab.response->document)return false;
    auto& doc=*tab.response->document;
    if(submitIndex<0||size_t(submitIndex)>=doc.items.size())return false;
    const auto& submitter=doc.items[submitIndex];
    bool submitButton=submitter.control==web::Control::Button&&(submitter.flags&web::Submit);
    bool implicitInput=submitter.control==web::Control::Text;
    if(submitter.kind!=web::Kind::Open||(!submitButton&&!implicitInput))return false;
    if(!submitter.formId||(submitter.flags&web::Disabled))return true;
    if(!(submitter.flags&web::NoValidate)){
        if(int invalid=invalidFormField(doc,submitter.formId);invalid>=0){
            const auto& field=doc.items[invalid];
            auto value=formFieldValue(doc,field,invalid);
            bool tooShort=(field.control==web::Control::Text||field.control==web::Control::TextArea)&&
                          !value.empty()&&value.size()<field.minLength&&doc.formValues.contains(field.domNodeId);
            auto message=tooShort?L"This field is shorter than its minimum length.":
                field.control==web::Control::Text&&field.textType==web::TextType::Email&&!value.empty()
                    ?(field.flags&web::Multiple?L"Enter valid email addresses.":L"Enter a valid email address.")
                    :field.control==web::Control::Text&&field.textType==web::TextType::Url&&!value.empty()
                        ?L"Enter a valid HTTP or HTTPS URL."
                        :field.control==web::Control::Text&&field.textType==web::TextType::Number&&!value.empty()
                            ?L"Enter a valid number within the allowed range."
                            :L"Please complete the required field before submitting this form.";
            MessageBoxW(window,message,L"NanoByte",MB_OK|MB_ICONWARNING);
            focusFormControl(window,invalid);
            return true;
        }
    }
    std::wstring url,method;
    std::string body;
    if(!buildFormRequest(doc,submitIndex,url,method,body)){
        MessageBoxW(window,L"This form cannot be submitted by the current preview.",L"NanoByte",MB_OK|MB_ICONWARNING);
        return true;
    }
    bool newContext=bool(submitter.flags&web::FormNewContext);
    bool privateMode=tab.privateMode;
    if(newContext)newTab(window,false,privateMode);
    navigate(window,std::move(url),true,std::move(method),std::move(body));
    return true;
}
namespace {
bool submitFormOnEnter(HWND window,web::Document& doc,int controlIndex){
    if(controlIndex<0||size_t(controlIndex)>=doc.items.size())return true;
    const auto& control=doc.items[size_t(controlIndex)];
    if(control.control!=web::Control::Text||!control.formId)return true;
    for(size_t i=0;i<doc.items.size();++i){
        const auto& candidate=doc.items[i];
        if(candidate.kind==web::Kind::Open&&candidate.formId==control.formId&&
           candidate.control==web::Control::Button&&(candidate.flags&web::Submit)){
            submitForm(window,int(i));
            return true;
        }
    }
    int blockingInputs=0,onlyInput=-1;
    for(size_t i=0;i<doc.items.size();++i){
        const auto& candidate=doc.items[i];
        if(candidate.kind==web::Kind::Open&&candidate.formId==control.formId&&
           candidate.control==web::Control::Text){
            ++blockingInputs;
            onlyInput=int(i);
        }
    }
    if(blockingInputs==1&&onlyInput==controlIndex)submitForm(window,controlIndex);
    return true;
}
}
bool resetForm(HWND window,int resetIndex){
    auto& tab=tabs[active];
    if(!tab.response||!tab.response->document)return false;
    auto& doc=*tab.response->document;
    if(resetIndex<0||size_t(resetIndex)>=doc.items.size())return false;
    const auto& resetter=doc.items[resetIndex];
    if(resetter.kind!=web::Kind::Open||resetter.control!=web::Control::Button||!(resetter.flags&web::Reset))return false;
    if(!resetter.formId||(resetter.flags&web::Disabled))return true;
    auto formId=resetter.formId;
    hideFormEditor(window);
    for(auto& item:doc.items){
        if(item.formId!=formId)continue;
        if(item.control==web::Control::Text||item.control==web::Control::TextArea||item.control==web::Control::Range)
            doc.formValues.erase(item.domNodeId);
        if(item.control==web::Control::Select&&item.kind==web::Kind::Open)
            doc.formSelections.erase(item.domNodeId);
        if(item.control==web::Control::Checkbox||item.control==web::Control::Radio||
           (item.control==web::Control::Select&&(item.flags&web::SelectOption))){
            if(item.flags&web::InitialChecked)item.flags|=web::Checked;
            else item.flags&=~web::Checked;
        }
    }
    doc.layout.reset();
    InvalidateRect(window,nullptr,FALSE);
    return true;
}
bool selectFormOption(int selectIndex,int optionIndex){
    auto& tab=tabs[active];
    if(!tab.response)return false;
    auto doc=tab.response->document;
    if(!doc||selectIndex<0||optionIndex<0||size_t(selectIndex)>=doc->items.size()||
       size_t(optionIndex)>=doc->items.size())return false;
    const auto& select=doc->items[selectIndex];
    auto& option=doc->items[optionIndex];
    if(select.kind!=web::Kind::Open||select.control!=web::Control::Select||
       option.control!=web::Control::Select||!(option.flags&web::SelectOption)||
       (option.flags&web::Disabled)||option.controlId!=select.controlId)return false;
    if(select.flags&web::Multiple){
        option.flags^=web::Checked;
        doc->layout.reset();
        return true;
    }
    auto current=doc->formSelections.find(select.domNodeId);
    if(current!=doc->formSelections.end()&&current->second==option.domNodeId)return true;
    for(size_t i=0;i<doc->items.size();++i){
        auto& candidate=doc->items[i];
        if(candidate.control==web::Control::Select&&(candidate.flags&web::SelectOption)&&candidate.controlId==select.controlId){
            if(int(i)==optionIndex)candidate.flags|=web::Checked;
            else candidate.flags&=~web::Checked;
        }
    }
    doc->formSelections[select.domNodeId]=option.domNodeId;
    doc->layout.reset();
    return true;
}
bool openSelectMenu(HWND window,int selectIndex,int x,int y){
    auto& tab=tabs[active];
    if(!tab.response)return false;
    auto doc=tab.response->document;
    if(!doc||selectIndex<0||size_t(selectIndex)>=doc->items.size())return false;
    const auto& select=doc->items[selectIndex];
    if(select.kind!=web::Kind::Open||select.control!=web::Control::Select)return false;
    bool multiple=select.flags&web::Multiple;
    std::vector<unsigned> options;
    unsigned selected=std::numeric_limits<unsigned>::max();
    web::DomNodeId selectedNode=0;
    if(!multiple)if(auto current=doc->formSelections.find(select.domNodeId);current!=doc->formSelections.end())selectedNode=current->second;
    for(unsigned i=0;i<doc->items.size();++i){
        const auto& item=doc->items[i];
        if(item.control!=web::Control::Select||!(item.flags&web::SelectOption)||item.controlId!=select.controlId)continue;
        options.push_back(i);
        if(!multiple&&selected==std::numeric_limits<unsigned>::max()&&
           ((selectedNode&&item.domNodeId==selectedNode)||(!selectedNode&&(item.flags&web::Checked))))selected=i;
    }
    if(options.empty())return false;
    std::vector<MenuRow> rows;
    constexpr size_t visibleLimit=24;
    auto count=std::min(options.size(),visibleLimit);
    rows.reserve(count+(options.size()>count));
    int initial=-1,firstEnabled=-1;
    for(size_t i=0;i<count;++i){
        auto index=options[i];
        auto label=std::wstring(doc->read(doc->items[index].text));
        if(label.size()>130)label=label.substr(0,127)+L"...";
        bool checked=multiple?(doc->items[index].flags&web::Checked):index==selected;
        bool disabled=doc->items[index].flags&web::Disabled;
        if(firstEnabled<0&&!disabled)firstEnabled=int(i);
        if(initial<0&&checked&&!disabled)initial=int(i);
        rows.push_back({int(index+1),checked?L"\u2713  "+label:L"    "+label,L"",
                        disabled});
    }
    if(initial<0)initial=firstEnabled;
    if(options.size()>count)rows.push_back({-1,L"More options are outside this preview",L""});
    POINT anchor{x,y};
    ClientToScreen(window,&anchor);
    auto command=trackPopup(window,anchor,std::move(rows),230,false,initial);
    if(command>0)selectFormOption(selectIndex,command-1);
    if(command>0)InvalidateRect(window,nullptr,FALSE);
    return true;
}
bool activateFormControl(int index){
    auto& tab=tabs[active];
    if(!tab.response)return false;
    auto doc=tab.response->document;
    if(!doc||index<0||size_t(index)>=doc->items.size())return false;
    auto& control=doc->items[index];
    if(control.kind!=web::Kind::Open||(control.flags&web::Disabled))return false;
    if(control.summaryElement){
        for(int i=index-1;i>=0;--i){
            auto& owner=doc->items[i];
            if(!owner.detailsElement||owner.kind!=web::Kind::Open||owner.domNodeId!=control.parentDomNodeId)continue;
            owner.detailsOpen=!owner.detailsOpen;
            doc->hasSelection=doc->findActive=false;
            doc->layout.reset();
            doc->previousLayout.reset();
            return true;
        }
        return false;
    }
    if(control.control==web::Control::Checkbox){
        control.flags^=web::Checked;
        return true;
    }
    if(control.control!=web::Control::Radio)return false;
    auto name=doc->read(control.name);
    if(!name.empty())for(auto& item:doc->items)
        if(item.kind==web::Kind::Open&&item.formId==control.formId&&item.control==web::Control::Radio&&
           doc->read(item.name)==name)
            item.flags&=~web::Checked;
    control.flags|=web::Checked;
    return true;
}
bool openFormEditor(HWND window,int index){
    auto& tab=tabs[active];
    if(!tab.response)return false;
    auto doc=tab.response->document;
    if(!doc||!doc->layout||index<0||size_t(index)>=doc->items.size())return false;
    auto& item=doc->items[index];
    if(item.kind!=web::Kind::Open||(item.flags&(web::Disabled|web::ReadOnly))||
       (item.control!=web::Control::Text&&item.control!=web::Control::TextArea))return false;
    if(web::formEditor&&web::editingDocument()==doc.get()&&web::formEditorItem==index){SetFocus(web::formEditor);return true;}
    if(web::formEditor&&GetFocus()==web::formEditor)SetFocus(window);
    if(!doc->layout)return false;
    const bool multiline=item.control==web::Control::TextArea;
    const DWORD style=multiline?ES_MULTILINE|ES_AUTOVSCROLL|ES_WANTRETURN|WS_VSCROLL:
                                ES_AUTOHSCROLL|((item.flags&web::Password)?ES_PASSWORD:0);
    if(web::formEditor&&((GetWindowLongPtr(web::formEditor,GWL_STYLE)^style)&(ES_MULTILINE|ES_PASSWORD))){
        DestroyWindow(web::formEditor);
        web::formEditor=nullptr;
    }
    if(!web::formEditor){
        web::formEditor=CreateWindowEx(WS_EX_CLIENTEDGE,L"EDIT",L"",WS_CHILD|WS_TABSTOP|style,
                                  0,0,1,1,window,nullptr,GetModuleHandle(nullptr),nullptr);
        if(!web::formEditor)return false;
        SetWindowSubclass(web::formEditor,web::formEditProc,2,0);
        SendMessage(web::formEditor,WM_SETFONT,(WPARAM)ui,TRUE);
        if(style&ES_PASSWORD)SendMessage(web::formEditor,EM_SETPASSWORDCHAR,0x25cf,0);
    }
    web::formEditorItem=index;
    web::formEditorTab=tab.uid;
    web::formEditorNode=item.domNodeId;
    web::formEditorPage=tab.response;
    web::dirtyFormEditor=false;
    auto value=formFieldValue(*doc,item,index);
    if(multiline)value=normalizeFormText(value);
    SendMessage(web::formEditor,EM_SETLIMITTEXT,std::max(1u,std::min(item.maxLength,4096u)),0);
    web::syncingFormEditor=true;
    SetWindowText(web::formEditor,value.c_str());
    web::syncingFormEditor=false;
    web::positionFormEditor(tab,*doc->layout);
    if(web::formEditorItem!=index)return false;
    ShowWindow(web::formEditor,SW_SHOW);
    SetFocus(web::formEditor);
    SendMessage(web::formEditor,EM_SETSEL,value.size(),value.size());
    return true;
}
bool handleFormEditorCommand(HWND window,WPARAM wParam,LPARAM lParam){
    if(!web::formEditor||reinterpret_cast<HWND>(lParam)!=web::formEditor)return false;
    auto notification=HIWORD(wParam);
    if(notification==EN_CHANGE&&!web::syncingFormEditor){
        auto doc=web::editingDocument();
        if(doc&&web::formEditorItem>=0&&size_t(web::formEditorItem)<doc->items.size()){
            const auto& field=doc->items[web::formEditorItem];
            auto nodeId=field.domNodeId;
            auto actualLength=std::max(0,GetWindowTextLength(web::formEditor));
            auto length=std::min(actualLength,int(std::min(field.maxLength,4096u)));
            std::wstring value(size_t(length)+1,L'\0');
            GetWindowText(web::formEditor,value.data(),length+1);
            value.resize(length);
            if(actualLength>length){
                web::syncingFormEditor=true;
                SetWindowText(web::formEditor,value.c_str());
                SendMessage(web::formEditor,EM_SETSEL,length,length);
                web::syncingFormEditor=false;
            }
            auto existing=doc->formValues.find(nodeId);
            if(existing==doc->formValues.end()||existing->second!=value){
                doc->formValues[nodeId]=std::move(value);
                web::dirtyFormEditor=true;
            }
        }
        return true;
    }
    if(notification==EN_KILLFOCUS){web::finishFormEditor(window);return true;}
    return false;
}
bool isFormEditor(HWND window){return web::formEditor&&window==web::formEditor;}
void hideFormEditor(HWND window){
    if(!web::formEditor||!IsWindowVisible(web::formEditor))return;
    if(GetFocus()==web::formEditor)SetFocus(window);
    else web::finishFormEditor(window);
}
