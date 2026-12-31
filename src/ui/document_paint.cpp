#include "document_layout.h"
#include "../engine/html_color.h"
#include "document_graphics.h"
#include <algorithm>
#include <cmath>
#include <limits>

namespace web {
namespace {
struct PaintClip {
    ID2D1RenderTarget* target=nullptr;
    bool active=false;
    PaintClip(ID2D1RenderTarget* renderTarget,const std::optional<D2D1_RECT_F>& rect):target(renderTarget){
        if(rect){target->PushAxisAlignedClip(*rect,D2D1_ANTIALIAS_MODE_ALIASED);active=true;}
    }
    std::vector<ComPtr<ID2D1Layer>> masks;
    void mask(ID2D1RoundedRectangleGeometry* geometry){
        ComPtr<ID2D1Layer> layer;
        if(!geometry||FAILED(target->CreateLayer(nullptr,layer.GetAddressOf())))return;
        masks.push_back(std::move(layer));
        target->PushLayer(D2D1::LayerParameters(D2D1::InfiniteRect(),geometry),masks.back().Get());
    }
    ~PaintClip(){
        for(size_t n=masks.size();n;--n)target->PopLayer();
        if(active)target->PopAxisAlignedClip();
    }
};
D2D1_COLOR_F rgba(unsigned c){return D2D1::ColorF(c&0xffffff,(c>>24)/255.f);}

class TextShadowRenderer final : public IDWriteTextRenderer {
    ID2D1RenderTarget* target;
    const Line& line;
    ULONG references=1;
public:
    TextShadowRenderer(ID2D1RenderTarget* target,const Line& line):target(target),line(line){}

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id,void** result) override {
        if(!result)return E_POINTER;
        *result=nullptr;
        if(id==__uuidof(IUnknown)||id==__uuidof(IDWriteTextRenderer))
            *result=static_cast<IDWriteTextRenderer*>(this);
        else if(id==__uuidof(IDWritePixelSnapping))
            *result=static_cast<IDWritePixelSnapping*>(this);
        else return E_NOINTERFACE;
        AddRef();
        return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override {return ++references;}
    ULONG STDMETHODCALLTYPE Release() override {return --references;}
    HRESULT STDMETHODCALLTYPE IsPixelSnappingDisabled(void*,BOOL* disabled) override {
        *disabled=TRUE;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetCurrentTransform(void*,DWRITE_MATRIX* matrix) override {
        D2D1_MATRIX_3X2_F transform{};
        target->GetTransform(&transform);
        *matrix={transform._11,transform._12,transform._21,transform._22,transform._31,transform._32};
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetPixelsPerDip(void*,FLOAT* scale) override {
        FLOAT vertical=0;
        target->GetDpi(scale,&vertical);
        *scale/=96.f;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE DrawGlyphRun(void*,FLOAT x,FLOAT y,DWRITE_MEASURING_MODE mode,
        const DWRITE_GLYPH_RUN* glyphs,const DWRITE_GLYPH_RUN_DESCRIPTION* description,IUnknown*) override {
        if(!description)return S_OK;
        const auto position=description->textPosition;
        auto found=std::lower_bound(line.runs.begin(),line.runs.end(),position,[](const Run& run,UINT32 at){
            return run.range.startPosition+run.range.length<=at;
        });
        if(found==line.runs.end()||position<found->range.startPosition||found->object()||!found->item->visible)return S_OK;
        const auto& item=*found->item;
        for(unsigned i=item.textShadowCount;i>0;--i){
            const auto& shadow=item.textShadows[i-1];
            const unsigned color=shadow.currentColor?(found->textMarker?item.markerInk:item.color):shadow.color;
            auto ink=rgba(color);
            if(ink.a<=0)continue;
            ComPtr<ID2D1SolidColorBrush> brush;
            if(FAILED(target->CreateSolidColorBrush(ink,brush.GetAddressOf())))continue;
            const float dx=x+shadow.x,dy=y+shadow.y;
            if(shadow.blur>0){
                constexpr float directions[][2]={{0,0},{1,0},{-1,0},{0,1},{0,-1},
                    {.707f,.707f},{.707f,-.707f},{-.707f,.707f},{-.707f,-.707f}};
                const float radius=shadow.blur*.5f;
                brush->SetOpacity(1.f-std::pow(1.f-ink.a*.9f,1.f/9.f));
                brush->SetColor(D2D1::ColorF(color&0xffffff,1.f));
                for(const auto& direction:directions)
                    target->DrawGlyphRun(D2D1::Point2F(dx+direction[0]*radius,dy+direction[1]*radius),glyphs,brush.Get(),mode);
            }else target->DrawGlyphRun(D2D1::Point2F(dx,dy),glyphs,brush.Get(),mode);
        }
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE DrawUnderline(void*,FLOAT,FLOAT,const DWRITE_UNDERLINE*,IUnknown*) override {return S_OK;}
    HRESULT STDMETHODCALLTYPE DrawStrikethrough(void*,FLOAT,FLOAT,const DWRITE_STRIKETHROUGH*,IUnknown*) override {return S_OK;}
    HRESULT STDMETHODCALLTYPE DrawInlineObject(void*,FLOAT,FLOAT,IDWriteInlineObject*,BOOL,BOOL,IUnknown*) override {return S_OK;}
};

void drawFittedImage(ID2D1RenderTarget* target,ID2D1Bitmap* bitmap,D2D1_RECT_F rect,const Item& style){
    float width=rect.right-rect.left,height=rect.bottom-rect.top;
    if(width<=0||height<=0)return;
    if(style.objectFit==ObjectFit::Fill){target->DrawBitmap(bitmap,rect,1.f,D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);return;}
    auto source=bitmap->GetSize();
    float scaleX=width/std::max(1.f,source.width),scaleY=height/std::max(1.f,source.height);
    float factor=std::min(scaleX,scaleY);
    if(style.objectFit==ObjectFit::Cover)factor=std::max(scaleX,scaleY);
    else if(style.objectFit==ObjectFit::None)factor=1.f;
    else if(style.objectFit==ObjectFit::ScaleDown)factor=std::min(1.f,factor);
    float drawWidth=source.width*factor,drawHeight=source.height*factor;
    float x=style.objectFromRight?rect.right-drawWidth-style.objectOffsetX:
        rect.left+(width-drawWidth)*style.objectPositionX+style.objectOffsetX;
    float y=style.objectFromBottom?rect.bottom-drawHeight-style.objectOffsetY:
        rect.top+(height-drawHeight)*style.objectPositionY+style.objectOffsetY;
    auto destination=D2D1::RectF(x,y,x+drawWidth,y+drawHeight);
    // Position offsets can push even a contained image outside its content box.
    const bool clip=x<rect.left||y<rect.top||destination.right>rect.right||destination.bottom>rect.bottom;
    if(clip)target->PushAxisAlignedClip(rect,D2D1_ANTIALIAS_MODE_ALIASED);
    target->DrawBitmap(bitmap,destination,1.f,D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
    if(clip)target->PopAxisAlignedClip();
}
} // namespace

Graphics& documentGraphics(){
    static Graphics graphics;
    return graphics;
}

IDWriteTypography* Graphics::typography(FontVariantCaps caps,std::uint64_t on,std::uint64_t off){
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

bool Graphics::init(){

    if(!write&&FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED,__uuidof(IDWriteFactory),
                                         reinterpret_cast<IUnknown**>(write.GetAddressOf()))))return false;
    // A cancelled resource job can release the last page reference off the UI thread.
    if(!factory&&FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_MULTI_THREADED,factory.GetAddressOf())))return false;
    if(!target){
        auto props=D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_SOFTWARE,
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,D2D1_ALPHA_MODE_IGNORE),96,96);
        if(FAILED(factory->CreateDCRenderTarget(&props,&cpuTarget)))return false;
        target=cpuTarget;
        ++generation;
    }
    return true;
}

ID2D1SolidColorBrush* Layout::brush(unsigned value){
    auto& graphics=documentGraphics();
    auto& b=colors[value];
    if(!b)graphics.target->CreateSolidColorBrush(rgba(value),b.GetAddressOf());
    return b.Get();
}

ComPtr<ID2D1GradientStopCollection> Layout::gradientStops(const Item& style){
    auto& graphics=documentGraphics();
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

ID2D1BitmapBrush* Layout::backgroundBrush(const std::wstring& url,BackgroundRepeat repeat){
    auto& graphics=documentGraphics();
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

void Layout::paintBackgroundImage(const Document& doc,const Item& style,D2D1_RECT_F origin,D2D1_RECT_F clip,float first,float last){
    auto& graphics=documentGraphics();
    if(!style.backgroundImage.length)return;
    auto url=std::wstring(doc.read(style.backgroundImage));
    if(auto fragment=url.find(L'#');fragment!=url.npos)url.resize(fragment);
    auto bitmap=imageBitmaps.find(url);
    if(bitmap==imageBitmaps.end())return;
    auto source=bitmap->second->GetSize();
    if(source.width<=0||source.height<=0)return;
    if(origin.right<=origin.left||origin.bottom<=origin.top)return;
    float scaleX=1.f,scaleY=1.f;
    if(style.backgroundSize!=BackgroundSize::Auto){
        float width=(origin.right-origin.left)/source.width,height=(origin.bottom-origin.top)/source.height;
        if(style.backgroundSize==BackgroundSize::Cover||style.backgroundSize==BackgroundSize::Contain){
            float scale=style.backgroundSize==BackgroundSize::Cover?std::max(width,height):std::min(width,height);
            scaleX=scaleY=std::max(0.f,scale);
        }else{
            auto resolve=[](BoxLength length,float basis,float natural){
                if(length.unit==SizeUnit::Auto)return natural;
                if(length.unit==SizeUnit::Percent)return basis*length.value/100.f;
                return length.value;
            };
            float desiredWidth=resolve(style.backgroundWidth,origin.right-origin.left,source.width);
            float desiredHeight=resolve(style.backgroundHeight,origin.bottom-origin.top,source.height);
            bool autoWidth=style.backgroundWidth.unit==SizeUnit::Auto;
            bool autoHeight=style.backgroundHeight.unit==SizeUnit::Auto;
            if(autoWidth&&!autoHeight)desiredWidth=desiredHeight*source.width/source.height;
            if(autoHeight&&!autoWidth)desiredHeight=desiredWidth*source.height/source.width;
            scaleX=std::max(0.f,desiredWidth/source.width);
            scaleY=std::max(0.f,desiredHeight/source.height);
        }
    }
    if(scaleX<=0||scaleY<=0)return;
    const auto flags=unsigned(style.backgroundRepeat);
    unsigned repeatFlags=flags&unsigned(BackgroundRepeat::None);
    const bool roundX=flags&unsigned(BackgroundRepeat::RoundX),roundY=flags&unsigned(BackgroundRepeat::RoundY);
    auto fitTiles=[](float area,float tile){
        return area/std::max(1.f,std::round(area/tile));
    };
    if(roundX)scaleX=fitTiles(origin.right-origin.left,source.width*scaleX)/source.width;
    if(roundY)scaleY=fitTiles(origin.bottom-origin.top,source.height*scaleY)/source.height;
    if(roundX!=roundY){
        const auto opposite=roundX?style.backgroundHeight:style.backgroundWidth;
        if(style.backgroundSize==BackgroundSize::Auto||
           (style.backgroundSize==BackgroundSize::Explicit&&opposite.unit==SizeUnit::Auto)){
            if(roundX)scaleY=scaleX;
            else scaleX=scaleY;
        }
    }
    const float width=source.width*scaleX,height=source.height*scaleY;
    float x=style.backgroundFromRight?origin.right-width-style.backgroundOffsetX:
        origin.left+(origin.right-origin.left-width)*style.backgroundPositionX+style.backgroundOffsetX;
    float y=style.backgroundFromBottom?origin.bottom-height-style.backgroundOffsetY:
        origin.top+(origin.bottom-origin.top-height)*style.backgroundPositionY+style.backgroundOffsetY;
    const bool spaceX=flags&unsigned(BackgroundRepeat::SpaceX),spaceY=flags&unsigned(BackgroundRepeat::SpaceY);
    if(spaceX||spaceY){
        const float countX=spaceX?std::floor((origin.right-origin.left)/width):0.f;
        const float countY=spaceY?std::floor((origin.bottom-origin.top)/height):0.f;
        if(spaceX&&countX<2)repeatFlags|=unsigned(BackgroundRepeat::Vertical);
        if(spaceY&&countY<2)repeatFlags|=unsigned(BackgroundRepeat::Horizontal);
        auto starts=[](float start,float end,float tile,float count,float clipStart,float clipEnd)->std::optional<std::vector<float>>{
            std::vector<float> result;
            if(count<2)return result;
            const float step=(end-start-tile)/(count-1);
            if(step<.25f)return {};
            const float begin=std::max(0.f,std::ceil((clipStart-start-tile)/step));
            const float finish=std::min(count-1,std::floor((clipEnd-start)/step));
            if(finish-begin>4095)return {};
            for(unsigned index=0;float(index)<=finish-begin;++index)result.push_back(start+(begin+index)*step);
            return result;
        };
        const auto visible=D2D1::RectF(std::max(clip.left,0.f),std::max(clip.top,first),
                                     std::min(clip.right,this->width),std::min(clip.bottom,last));
        if(visible.left>=visible.right||visible.top>=visible.bottom)return;
        const auto horizontal=starts(origin.left,origin.right,width,countX,visible.left,visible.right);
        const auto vertical=starts(origin.top,origin.bottom,height,countY,visible.top,visible.bottom);
        if(horizontal&&vertical&&((countX>=2&&horizontal->empty())||(countY>=2&&vertical->empty())))return;
        if(horizontal&&vertical&&(!horizontal->empty()||!vertical->empty())&&
           std::max<size_t>(1,horizontal->size())*std::max<size_t>(1,vertical->size())<=16384){
            const auto& columns=*horizontal;
            const auto& rows=*vertical;
            auto tiled=backgroundBrush(url,BackgroundRepeat(repeatFlags));
            if(!tiled)return;
            auto target=graphics.target.Get();
            auto fill=[&](float tileX,float tileY){
                auto area=visible;
                if(!columns.empty()||(repeatFlags&unsigned(BackgroundRepeat::Vertical))){
                    area.left=std::max(area.left,tileX);
                    area.right=std::min(area.right,tileX+width);
                }
                if(!rows.empty()||(repeatFlags&unsigned(BackgroundRepeat::Horizontal))){
                    area.top=std::max(area.top,tileY);
                    area.bottom=std::min(area.bottom,tileY+height);
                }
                if(area.left>=area.right||area.top>=area.bottom)return;
                tiled->SetTransform(D2D1::Matrix3x2F(scaleX,0,0,scaleY,tileX,tileY));
                target->FillRectangle(area,tiled);
            };
            if(columns.empty())for(float row:rows)fill(x,row);
            else if(rows.empty())for(float column:columns)fill(column,y);
            else for(float column:columns)for(float row:rows)fill(column,row);
            return;
        }
    }
    const auto repeat=BackgroundRepeat(repeatFlags);
    if(repeat!=BackgroundRepeat::None){
        if(auto tiled=backgroundBrush(url,repeat)){
            tiled->SetTransform(D2D1::Matrix3x2F(scaleX,0,0,scaleY,x,y));
            auto fill=clip;
            if(repeat==BackgroundRepeat::Horizontal){
                fill.top=std::max(fill.top,y);
                fill.bottom=std::min(fill.bottom,y+height);
            }else if(repeat==BackgroundRepeat::Vertical){
                fill.left=std::max(fill.left,x);
                fill.right=std::min(fill.right,x+width);
            }
            if(fill.right>fill.left&&fill.bottom>fill.top)graphics.target->FillRectangle(fill,tiled);
        }
        return;
    }
    auto target=graphics.target.Get();
    target->PushAxisAlignedClip(clip,D2D1_ANTIALIAS_MODE_ALIASED);
    target->DrawBitmap(bitmap->second.Get(),D2D1::RectF(x,y,x+width,y+height),
                       1.f,D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
    target->PopAxisAlignedClip();
}

void Layout::paintGradient(const Item& style,D2D1_RECT_F origin,D2D1_RECT_F clip){
    auto& graphics=documentGraphics();
    auto target=graphics.target.Get();
    if(style.backgroundKind==BackgroundKind::LinearGradient||style.backgroundKind==BackgroundKind::RadialGradient){
        float width=origin.right-origin.left,height=origin.bottom-origin.top;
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
            auto center=D2D1::Point2F((origin.left+origin.right)*.5f,(origin.top+origin.bottom)*.5f);
            auto start=D2D1::Point2F(center.x-dx*radius,center.y-dy*radius);
            auto end=D2D1::Point2F(center.x+dx*radius,center.y+dy*radius);
            auto properties=D2D1::LinearGradientBrushProperties(start,end);
            ComPtr<ID2D1LinearGradientBrush> gradient;
            if(SUCCEEDED(target->CreateLinearGradientBrush(properties,stops.Get(),gradient.GetAddressOf())))
                target->FillRectangle(clip,gradient.Get());
        }else{
            float x=style.radialFromRight?origin.right-style.radialOffsetX:
                origin.left+width*style.radialCenterX+style.radialOffsetX;
            float y=style.radialFromBottom?origin.bottom-style.radialOffsetY:
                origin.top+height*style.radialCenterY+style.radialOffsetY;
            float radiusX=style.radialRadiusX,radiusY=style.radialRadiusY;
            if(!style.radialExplicitRadius){
                float farX=std::max(x-origin.left,origin.right-x),farY=std::max(y-origin.top,origin.bottom-y);
                if(style.radialEllipse){
                    constexpr float sqrtTwo=1.4142135623730950488f;
                    radiusX=farX*sqrtTwo;radiusY=farY*sqrtTwo;
                }else radiusX=radiusY=std::hypot(farX,farY);
            }
            auto center=D2D1::Point2F(x,y);
            auto properties=D2D1::RadialGradientBrushProperties(center,D2D1::Point2F(0.f,0.f),radiusX,radiusY);
            ComPtr<ID2D1RadialGradientBrush> gradient;
            if(SUCCEEDED(target->CreateRadialGradientBrush(properties,stops.Get(),gradient.GetAddressOf())))
                target->FillRectangle(clip,gradient.Get());
        }
    }
}

void Layout::paint(const Document& doc,float first,float last,float viewportOffset){
    auto& graphics=documentGraphics();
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
    std::vector<DomNodeId> lineMasks;
    auto lineClip=[&](const Line& line){
        lineMasks.clear();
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
            if(fixedNodes.contains(current))break;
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
            if(common)if(auto clip=clipRectFor(candidate)){
                intersect(result,*clip);
                lineMasks.push_back(candidate);
            }
        }
        return result;
    };
    auto roundedRect=[](const Item& style,D2D1_RECT_F rect){
        const float width=std::max(0.f,rect.right-rect.left),height=std::max(0.f,rect.bottom-rect.top);
        const float x=style.borderRadiusPercent?width*style.borderRadius*.01f:style.borderRadius;
        const float y=style.borderRadiusPercent?height*style.borderRadius*.01f:style.borderRadius;
        return D2D1_ROUNDED_RECT{rect,std::clamp(x,0.f,width*.5f),std::clamp(y,0.f,height*.5f)};
    };
    // Overflow clips at the padding edge. Reuse geometry for all descendants
    // of a visible rounded container during this paint.
    std::unordered_map<DomNodeId,ComPtr<ID2D1RoundedRectangleGeometry>> masks;
    if(!overflowClips.empty())for(auto& box:boxes){
        const auto& s=*box.style;
        if(s.borderRadius<=0||!s.clipsX()||!s.clipsY()||box.y>last||box.y+box.height<first)continue;
        auto found=overflowClips.find(s.domNodeId);
        if(found==overflowClips.end()||masks.contains(s.domNodeId))continue;
        auto r=roundedRect(s,D2D1::RectF(box.x,box.y,box.x+box.width,box.y+box.height));
        r.rect=found->second;
        r.radiusX-=s.border;
        r.radiusY-=s.border;
        if(r.radiusX<=0||r.radiusY<=0)continue;
        ComPtr<ID2D1RoundedRectangleGeometry> geometry;
        if(SUCCEEDED(graphics.factory->CreateRoundedRectangleGeometry(r,geometry.GetAddressOf())))
            masks.emplace(s.domNodeId,std::move(geometry));
    }
    auto maskNode=[&](PaintClip& clip,DomNodeId id){
        auto it=masks.find(id);
        if(it!=masks.end())clip.mask(it->second.Get());
    };
    auto maskBox=[&](PaintClip& clip,const Item& style){
        if(!clip.active||masks.empty()||fixedNodes.contains(style.domNodeId))return;
        auto node=doc.domNode(style.domNodeId);
        auto id=node?node->parent:style.parentDomNodeId;
        for(unsigned depth=0;id&&depth<=domDepthLimit;++depth){
            maskNode(clip,id);
            if(fixedNodes.contains(id))break;
            node=doc.domNode(id);
            id=node?node->parent:0;
        }
    };
    auto shadowInk=[&](unsigned color,float weight,float& previous){
        const float alpha=float(color>>24)/255.f;
        const float coverage=alpha*weight*weight*(3.f-2.f*weight);
        const auto opacity=unsigned(255.f*(coverage-previous)/(1.f-previous)+.5f);
        previous=coverage;
        return opacity?brush((color&0xffffff)|(opacity<<24)):nullptr;
    };
    auto drawShadows=[&](const Item& item,D2D1_RECT_F rect){
        if(!item.shadowCount||rect.left>=rect.right||rect.top>=rect.bottom)return;
        float reach=0;
        for(unsigned i=0;i<item.shadowCount;++i){
            const auto& shadow=item.shadows[i];
            if(shadow.inset)continue;
            reach=std::max(reach,std::max(std::abs(shadow.x),std::abs(shadow.y))+shadow.blur+shadow.spread);
        }
        if(reach<=0)return;
        const auto bounds=D2D1::RectF(rect.left-reach,rect.top-reach,rect.right+reach,rect.bottom+reach);
        ComPtr<ID2D1RectangleGeometry> outer;
        ComPtr<ID2D1RoundedRectangleGeometry> box;
        ComPtr<ID2D1PathGeometry> outside;
        ComPtr<ID2D1GeometrySink> sink;
        ComPtr<ID2D1Layer> layer;
        const auto base=roundedRect(item,rect);
        if(FAILED(graphics.factory->CreateRectangleGeometry(bounds,outer.GetAddressOf()))||
           FAILED(graphics.factory->CreateRoundedRectangleGeometry(base,box.GetAddressOf()))||
           FAILED(graphics.factory->CreatePathGeometry(outside.GetAddressOf()))||
           FAILED(outside->Open(sink.GetAddressOf()))||
           FAILED(outer->CombineWithGeometry(box.Get(),D2D1_COMBINE_MODE_EXCLUDE,nullptr,D2D1_DEFAULT_FLATTENING_TOLERANCE,sink.Get()))||
           FAILED(sink->Close())||FAILED(target->CreateLayer(nullptr,layer.GetAddressOf())))return;
        target->PushLayer(D2D1::LayerParameters(bounds,outside.Get()),layer.Get());
        for(unsigned i=item.shadowCount;i>0;--i){
            const auto& shadow=item.shadows[i-1];
            if(shadow.inset)continue;
            const unsigned color=shadow.currentColor?item.color:shadow.color;
            if(!(color>>24))continue;
            const unsigned steps=shadow.blur>0?8u:1u;
            float previous=0;
            for(unsigned step=0;step<steps;++step){
                const float weight=float(step+1)/steps;
                const float spread=shadow.spread+shadow.blur*(.5f-(float(step)+.5f)/steps);
                const auto shape=D2D1::RectF(rect.left+shadow.x-spread,rect.top+shadow.y-spread,
                    rect.right+shadow.x+spread,rect.bottom+shadow.y+spread);
                if(shape.left>=shape.right||shape.top>=shape.bottom)continue;
                if(auto ink=shadowInk(color,weight,previous)){
                    if(base.radiusX>0&&base.radiusY>0){
                        const auto x=std::clamp(base.radiusX+spread,0.f,(shape.right-shape.left)*.5f);
                        const auto y=std::clamp(base.radiusY+spread,0.f,(shape.bottom-shape.top)*.5f);
                        target->FillRoundedRectangle(D2D1::RoundedRect(shape,x,y),ink);
                    }else target->FillRectangle(shape,ink);
                }
            }
        }
        target->PopLayer();
    };
    auto drawInsetShadows=[&](const Item& item,D2D1_RECT_F rect){
        if(std::none_of(item.shadows.begin(),item.shadows.begin()+item.shadowCount,
                        [](const BoxShadow& shadow){return shadow.inset;}))return;
        auto inner=roundedRect(item,rect);
        const float border=float(item.border);
        auto& bounds=inner.rect;
        bounds.left+=border;bounds.top+=border;
        bounds.right-=border;bounds.bottom-=border;
        if(bounds.left>=bounds.right||bounds.top>=bounds.bottom)return;
        inner.radiusX=std::max(0.f,inner.radiusX-border);
        inner.radiusY=std::max(0.f,inner.radiusY-border);
        ComPtr<ID2D1RoundedRectangleGeometry> paddingBox;
        if(FAILED(graphics.factory->CreateRoundedRectangleGeometry(inner,paddingBox.GetAddressOf())))return;
        for(unsigned i=item.shadowCount;i>0;--i){
            const auto& shadow=item.shadows[i-1];
            if(!shadow.inset)continue;
            const unsigned color=shadow.currentColor?item.color:shadow.color;
            if(!(color>>24))continue;
            if(shadow.x==0&&shadow.y==0&&shadow.blur==0&&shadow.spread<=0)continue;
            const unsigned steps=shadow.blur>0?8u:1u;
            float previous=0;
            for(unsigned step=0;step<steps;++step){
                const float sample=(float(step)+.5f)/steps;
                const float spread=shadow.spread+shadow.blur*(.5f-sample);
                const auto hole=D2D1::RectF(bounds.left+shadow.x+spread,bounds.top+shadow.y+spread,
                    bounds.right+shadow.x-spread,bounds.bottom+shadow.y-spread);
                const float weight=float(step+1)/steps;
                if(hole.left>=hole.right||hole.top>=hole.bottom){
                    if(auto ink=shadowInk(color,weight,previous))target->FillGeometry(paddingBox.Get(),ink);
                    continue;
                }
                const auto radiusX=std::clamp(inner.radiusX-spread,0.f,(hole.right-hole.left)*.5f);
                const auto radiusY=std::clamp(inner.radiusY-spread,0.f,(hole.bottom-hole.top)*.5f);
                ComPtr<ID2D1RoundedRectangleGeometry> cutout;
                ComPtr<ID2D1PathGeometry> ring;
                ComPtr<ID2D1GeometrySink> sink;
                if(FAILED(graphics.factory->CreateRoundedRectangleGeometry(
                       D2D1::RoundedRect(hole,radiusX,radiusY),cutout.GetAddressOf()))||
                   FAILED(graphics.factory->CreatePathGeometry(ring.GetAddressOf()))||
                   FAILED(ring->Open(sink.GetAddressOf()))||
                   FAILED(paddingBox->CombineWithGeometry(cutout.Get(),D2D1_COMBINE_MODE_EXCLUDE,nullptr,
                       D2D1_DEFAULT_FLATTENING_TOLERANCE,sink.Get()))||
                   FAILED(sink->Close()))continue;
                if(auto ink=shadowInk(color,weight,previous))target->FillGeometry(ring.Get(),ink);
            }
        }
    };
    ComPtr<ID2D1StrokeStyle> dottedStroke,dashedStroke;
    auto strokePattern=[&](bool dotted){
        auto& cache=dotted?dottedStroke:dashedStroke;
        if(!cache){
            auto properties=D2D1::StrokeStyleProperties();
            properties.dashStyle=dotted?D2D1_DASH_STYLE_DOT:D2D1_DASH_STYLE_DASH;
            properties.dashCap=dotted?D2D1_CAP_STYLE_ROUND:D2D1_CAP_STYLE_FLAT;
            graphics.factory->CreateStrokeStyle(properties,nullptr,0,cache.GetAddressOf());
        }
        return cache.Get();
    };
    auto drawOutline=[&](const Item& item,D2D1_RECT_F rect){
        using Style=Outline::Style;
        const auto& outline=item.outline;
        if(outline.style==Style::None||outline.width<=0)return;
        auto ink=brush(outline.currentColor?item.color:outline.color);
        if(!ink)return;
        const auto stroke=outline.style==Style::Dotted||outline.style==Style::Dashed?
            strokePattern(outline.style==Style::Dotted):nullptr;
        const auto base=roundedRect(item,rect);
        auto drawStroke=[&](float offset,float width){
            const auto expanded=D2D1::RectF(rect.left-offset,rect.top-offset,rect.right+offset,rect.bottom+offset);
            if(expanded.left>=expanded.right||expanded.top>=expanded.bottom)return;
            if(base.radiusX>0&&base.radiusY>0){
                const auto radiusX=std::clamp(base.radiusX+offset,0.f,(expanded.right-expanded.left)*.5f);
                const auto radiusY=std::clamp(base.radiusY+offset,0.f,(expanded.bottom-expanded.top)*.5f);
                target->DrawRoundedRectangle(D2D1::RoundedRect(expanded,radiusX,radiusY),ink,width,stroke);
            }else target->DrawRectangle(expanded,ink,width,stroke);
        };
        if(outline.style==Style::Double&&outline.width>=3){
            const float stripe=outline.width/3;
            drawStroke(outline.offset+stripe*.5f,stripe);
            drawStroke(outline.offset+stripe*2.5f,stripe);
        }else drawStroke(outline.offset+outline.width*.5f,outline.width);
    };
    auto pushRoundedClip=[&](D2D1_ROUNDED_RECT rounded,ComPtr<ID2D1RoundedRectangleGeometry>& geometry,
                             ComPtr<ID2D1Layer>& layer){
        if(rounded.radiusX<=0||rounded.radiusY<=0)return false;
        if(FAILED(graphics.factory->CreateRoundedRectangleGeometry(rounded,geometry.GetAddressOf()))||
           FAILED(target->CreateLayer(nullptr,layer.GetAddressOf())))return false;
        target->PushLayer(D2D1::LayerParameters(D2D1::InfiniteRect(),geometry.Get()),layer.Get());
        return true;
    };
    auto paintBackground=[&](const Item& style,D2D1_RECT_F borderBox,D2D1_RECT_F contentBox,
                             bool paintColor,size_t boxId){
        if((!paintColor||!style.background)&&style.backgroundKind==BackgroundKind::Solid&&!style.backgroundImage.length)return;
        const float edge=float(style.border);
        const auto paddingBox=D2D1::RectF(borderBox.left+edge,borderBox.top+edge,borderBox.right-edge,borderBox.bottom-edge);
        auto area=[&](BackgroundBox reference){
            if(reference==BackgroundBox::Content)return contentBox;
            if(reference==BackgroundBox::Padding)return paddingBox;
            return borderBox;
        };
        auto origin=area(style.backgroundOrigin);
        auto clipBox=style.backgroundClip;
        if(style.backgroundAttachment==BackgroundAttachment::Fixed){
            origin=D2D1::RectF(0.f,viewportOffset,width,viewportOffset+viewportHeight);
        }else if(style.backgroundAttachment==BackgroundAttachment::Local&&boxId!=LayoutBlock::root){
            const auto scroll=std::lower_bound(scrollContainers.begin(),scrollContainers.end(),boxId,
                [](const ScrollContainer& entry,size_t index){return entry.box>index;});
            if(scroll!=scrollContainers.end()&&scroll->box==boxId){
                origin.left+=scroll->minX-scroll->offset.x;
                origin.right+=scroll->maxX-scroll->offset.x;
                origin.top-=scroll->offset.y;
                origin.bottom+=scroll->maxY-scroll->offset.y;
                if(clipBox==BackgroundBox::Border)clipBox=BackgroundBox::Padding;
            }
        }
        const auto clip=area(clipBox);
        if(clip.right<=clip.left||clip.bottom<=clip.top)return;
        ComPtr<ID2D1RoundedRectangleGeometry> geometry;
        ComPtr<ID2D1Layer> layer;
        bool rounded=false;
        if(clipBox!=BackgroundBox::Border&&style.borderRadius>0){
            const auto border=roundedRect(style,borderBox);
            const float insetX=std::max(clip.left-borderBox.left,borderBox.right-clip.right);
            const float insetY=std::max(clip.top-borderBox.top,borderBox.bottom-clip.bottom);
            const float radiusX=std::clamp(border.radiusX-insetX,0.f,(clip.right-clip.left)*.5f);
            const float radiusY=std::clamp(border.radiusY-insetY,0.f,(clip.bottom-clip.top)*.5f);
            rounded=pushRoundedClip(D2D1::RoundedRect(clip,radiusX,radiusY),geometry,layer);
        }
        if(paintColor&&style.background)
            if(auto solid=brush(style.background)){
                // Keep fractional layout widths, but rasterize straight edges
                // on device pixels so adjacent tracks do not show seams.
                auto previous=target->GetAntialiasMode();
                if(!style.borderRadius)target->SetAntialiasMode(D2D1_ANTIALIAS_MODE_ALIASED);
                target->FillRectangle(clip,solid);
                if(!style.borderRadius)target->SetAntialiasMode(previous);
            }
        paintBackgroundImage(doc,style,origin,clip,first,last);
        paintGradient(style,origin,clip);
        if(rounded)target->PopLayer();
    };
    auto drawDecoration=[&](float left,float right,float y,float thickness,DecorationStyle style,ID2D1Brush* ink){
        const auto stroke=style==DecorationStyle::Dotted||style==DecorationStyle::Dashed?
            strokePattern(style==DecorationStyle::Dotted):nullptr;
        if(style==DecorationStyle::Wavy){
            const float amplitude=std::clamp(thickness,1.f,8.f);
            const float first=std::max(left,-amplitude),last=std::min(right,width+amplitude);
            if(last<=first)return;
            ComPtr<ID2D1PathGeometry> wave;
            ComPtr<ID2D1GeometrySink> sink;
            if(FAILED(graphics.factory->CreatePathGeometry(wave.GetAddressOf()))||
               FAILED(wave->Open(sink.GetAddressOf())))return;
            const float step=std::max(amplitude,(last-first)/2048.f);
            const auto point=[&](float x){
                return D2D1::Point2F(x,y+amplitude*std::sin((x-left)/amplitude*.78539816f));
            };
            sink->BeginFigure(point(first),D2D1_FIGURE_BEGIN_HOLLOW);
            for(float x=first+step;x<last;x+=step)sink->AddLine(point(x));
            sink->AddLine(point(last));
            sink->EndFigure(D2D1_FIGURE_END_OPEN);
            if(SUCCEEDED(sink->Close()))target->DrawGeometry(wave.Get(),ink,thickness);
            return;
        }
        auto draw=[&](float offset){
            target->DrawLine(D2D1::Point2F(left,y+offset),D2D1::Point2F(right,y+offset),ink,thickness,stroke);
        };
        if(style==DecorationStyle::Double){
            draw(-thickness);
            draw(thickness);
        }else draw(0.f);
    };
    auto drawMarkerImage=[&](const Item& item,float x,float y){
        const auto reference=doc.read(item.markerImage());
        if(reference.empty())return false;
        const auto image=imageBitmaps.find(std::wstring(reference.substr(0,reference.find(L'#'))));
        if(image==imageBitmaps.end())return false;
        const auto size=image->second->GetSize();
        if(size.width<=0||size.height<=0)return false;
        const float side=float(item.size);
        const float factor=side/std::max(size.width,size.height);
        const float markerWidth=size.width*factor,markerHeight=size.height*factor;
        x+=(side-markerWidth)*.5f;
        y+=(side-markerHeight)*.5f;
        target->DrawBitmap(image->second.Get(),D2D1::RectF(x,y,x+markerWidth,y+markerHeight),
                           1.f,D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
        return true;
    };
    auto drawPass=[&](const PaintPass* pass){
        const size_t boxCount=pass?pass->boxes.size():boxes.size();
        const size_t lineCount=pass?pass->lines.size():lines.size();
        auto boxIndex=[&](size_t i){return pass?pass->boxes[i]:boxPaintOrder.empty()?i:boxPaintOrder[i];};
        auto lineIndex=[&](size_t i){return pass?pass->lines[i]:linePaintOrder.empty()?i:linePaintOrder[i];};
        const bool sorted=!pass&&linePaintOrder.empty()&&orderedLines;
        const size_t firstLine=sorted?size_t(std::lower_bound(lines.begin(),lines.end(),first,
            [](const Line& line,float y){return line.y+line.height<y;})-lines.begin()):0;
        for(size_t i=0;i<boxCount;++i){
            const size_t boxId=boxIndex(i);
            const auto& box=boxes[boxId];
            const auto& outline=box.style->outline;
            float outset=outline.style==Outline::Style::None?0.f:std::max(0.f,outline.offset+outline.width);
            for(unsigned i=0;i<box.style->shadowCount;++i){
                const auto& shadow=box.style->shadows[i];
                if(shadow.inset)continue;
                outset=std::max(outset,std::abs(shadow.y)+shadow.blur+shadow.spread);
            }
            if(!box.style->visible||box.hideEmptyCell||box.y+box.height+outset<first||box.y-outset>last)continue;
            auto rect=D2D1::RectF(box.x,box.y,box.x+box.width,box.y+box.height);
            auto& s=*box.style;
            PaintClip ancestorClip(target,clipBounds(doc,s.domNodeId?s.domNodeId:s.parentDomNodeId,!s.domNodeId));
            maskBox(ancestorClip,s);
            drawShadows(s,rect);
            ComPtr<ID2D1RoundedRectangleGeometry> roundedGeometry;
            ComPtr<ID2D1Layer> roundedLayer;
            const bool rounded=pushRoundedClip(roundedRect(s,rect),roundedGeometry,roundedLayer);
            const auto contentBox=D2D1::RectF(box.x+s.border+box.padding[3],box.y+s.border+box.padding[0],
                std::max(box.x+s.border+box.padding[3],box.x+box.width-s.border-box.padding[1]),
                std::max(box.y+s.border+box.padding[0],box.y+box.height-s.border-box.padding[2]));
            paintBackground(s,rect,contentBox,boxId!=paperBox,boxId);
            drawInsetShadows(s,rect);
            if(s.image.length||s.imageAlt.length){
                auto url=std::wstring(doc.read(s.image));
                const auto imageRect=contentBox;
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
                drawOutline(s,rect);
                continue;
            }
            if(s.border&&(collapsedCellBorders.empty()||!collapsedCellBorders[boxId])){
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
            const auto markColor=s.flags&Disabled?s.color:s.controlAccent(s.color);
            if(s.control==Control::Checkbox&&(s.flags&Checked)){
                if(auto b=brush(markColor)){
                    auto x=box.x+box.width*.22f,y=box.y+box.height*.52f;
                    target->DrawLine(D2D1::Point2F(x,y),D2D1::Point2F(box.x+box.width*.43f,box.y+box.height*.72f),b,2);
                    target->DrawLine(D2D1::Point2F(box.x+box.width*.43f,box.y+box.height*.72f),
                                     D2D1::Point2F(box.x+box.width*.8f,box.y+box.height*.25f),b,2);
                }
            }else if(s.control==Control::Radio&&(s.flags&Checked)){
                if(auto b=brush(markColor)){
                    auto center=D2D1::Point2F(box.x+box.width*.5f,box.y+box.height*.5f);
                    target->FillEllipse(D2D1::Ellipse(center,std::max(2.f,box.width*.24f),std::max(2.f,box.height*.24f)),b);
                }
            }else if(s.control==Control::Color&&box.width>8&&box.height>8){
                auto edited=doc.formValues.find(s.domNodeId);
                auto value=edited==doc.formValues.end()?doc.read(s.value):std::wstring_view(edited->second);
                if(auto b=brush(0xff000000|simpleColor(value)))
                    target->FillRectangle(D2D1::RectF(box.x+4,box.y+4,box.x+box.width-4,box.y+box.height-4),b);
            }else if(s.control==Control::Range){
                auto state=rangeState(doc,s);
                float left=box.x+8.f,right=std::max(left+1.f,box.x+box.width-8.f);
                float center=box.y+box.height*.5f;
                double scale=std::max({1.0,std::abs(state.minimum),std::abs(state.maximum)});
                double low=state.minimum/scale,high=state.maximum/scale;
                double ratio=high>low?(state.value/scale-low)/(high-low):0.0;
                float progress=float(std::clamp(ratio,0.0,1.0));
                const bool rtl=s.flags&Rtl;
                float thumb=std::lerp(left,right,rtl?1.f-progress:progress);
                auto trackColor=s.flags&Disabled?0xff77737b:0xff5b5662;
                auto fillColor=s.flags&Disabled?0xff77737b:s.controlAccent(0xff9b6bff);
                if(auto b=brush(trackColor))target->DrawLine(D2D1::Point2F(left,center),D2D1::Point2F(right,center),b,4);
                if(auto b=brush(fillColor))target->DrawLine(D2D1::Point2F(rtl?right:left,center),D2D1::Point2F(thumb,center),b,4);
                if(auto b=brush(s.flags&Disabled?0xffb0adb5:0xffeeeaf4))
                    target->FillEllipse(D2D1::Ellipse(D2D1::Point2F(thumb,center),6,6),b);
                if(auto b=brush(fillColor))
                    target->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(thumb,center),6,6),b,1.5f);
            }else if(s.summaryElement){
                if(auto b=brush(s.color)){
                    const bool rtl=s.flags&Rtl;
                    const float x=rtl?box.x+box.width-s.border-box.padding[1]-s.size*.5f:
                                      box.x+s.border+box.padding[3]+s.size*.5f;
                    const float y=box.y+s.border+box.padding[0]+s.size*.62f;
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
            drawOutline(s,rect);
            if(doc.focusedControl==unsigned(&s-doc.items.data())&&(s.control!=Control::None||s.summaryElement)){
                if(auto b=brush(0xff9b6bff))
                    target->DrawRectangle(D2D1::RectF(box.x-2,box.y-2,box.x+box.width+2,box.y+box.height+2),b,2);
            }
            if(doc.focusedNode&&s.domNodeId==doc.focusedNode&&s.hasTabIndex&&s.control==Control::None){
                if(auto b=brush(0xff9b6bff))
                    target->DrawRectangle(D2D1::RectF(box.x-3,box.y-3,box.x+box.width+3,box.y+box.height+3),b,1.5f);
            }
        }
        for(size_t i=0;i<boxCount;++i){
            const auto& box=boxes[boxIndex(i)];
            auto& style=*box.style;
            auto marker=doc.read(style.marker);
            float top=box.y+style.border+box.padding[0];
            float bottom=top+style.size*1.5f;
            if(!style.visible||style.listMarkerInside||(!style.marker.length&&!style.markerImage().length)||bottom<first||top>last)continue;
            bool rtl=style.flags&Rtl;
            float edge=rtl?box.x+box.width+7.f:box.x-7.f;
            const float markerWidth=std::max(40.f,float(marker.size())*style.size);
            const auto rect=D2D1::RectF(rtl?edge:edge-markerWidth,top,rtl?edge+markerWidth:edge,bottom);
            PaintClip ancestorClip(target,clipBounds(doc,style.domNodeId?style.domNodeId:style.parentDomNodeId,!style.domNodeId));
            maskBox(ancestorClip,style);
            if(drawMarkerImage(style,rtl?edge:edge-style.size,top))continue;
            if(marker.empty()||marker.size()>markerTextLimit)continue;
            if(auto ink=brush(style.markerInk)){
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
            if(highlight)for(size_t i=firstLine;i<lineCount;++i){
                const auto& line=lines[lineIndex(i)];
                if(sorted&&line.y>last)break;
                if(line.y+line.height<first||line.y>last)continue;
                PaintClip ancestorClip(target,lineClip(line));
                for(auto id:lineMasks)maskNode(ancestorClip,id);
                for(const auto& run:line.runs){
                    if(run.imageMarker||!run.item->visible||(!doc.findActive&&!run.item->textSelectable))continue;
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
        auto paintLine=[&](const Line& line){
            if(line.y>last||line.y+line.height<first)return;
            PaintClip ancestorClip(target,lineClip(line));
            for(auto id:lineMasks)maskNode(ancestorClip,id);
            if(std::any_of(line.runs.begin(),line.runs.end(),[](const Run& run){
                return run.item->visible&&run.item->textShadowCount&&!run.object();
            })){
                TextShadowRenderer renderer(target,line);
                line.layout->Draw(nullptr,&renderer,line.x,line.y);
            }
            target->DrawTextLayout(D2D1::Point2F(line.x,line.y),line.layout.Get(),ink);
            for(const auto& run:line.runs){
                const auto& item=*run.item;
                if(!item.visible||run.object()||!run.range.length)continue;
                const bool underline=(item.flags&Underline)&&item.customUnderline();
                const bool strike=item.strikeThrough&&item.customDecoration();
                if(!underline&&!strike&&!item.overline)continue;
                const float em=float(item.size);
                const auto thickness=positionInset(item.decorationThickness,em,width,viewportHeight).value_or(std::max(1.f,em/16.f));
                if(thickness<=0)continue;
                const auto underlineOffset=positionInset(item.underlineOffset,em,width,viewportHeight).value_or(em*.1f);
                UINT32 count=0;
                line.layout->HitTestTextRange(run.range.startPosition,run.range.length,
                    line.x,line.y,nullptr,0,&count);
                if(!count)continue;
                std::vector<DWRITE_HIT_TEST_METRICS> metrics(count);
                if(FAILED(line.layout->HitTestTextRange(run.range.startPosition,run.range.length,
                    line.x,line.y,metrics.data(),count,&count)))continue;
                auto decoration=brush(item.customDecorationColor?item.decorationColor:item.color);
                if(!decoration)continue;
                for(UINT32 i=0;i<count;++i){
                    const auto& hit=metrics[i];
                    if(hit.isTrimmed||hit.width<=0)continue;
                    const float relativeTop=hit.top-line.y;
                    auto row=std::upper_bound(line.lineBoxes.begin(),line.lineBoxes.end(),relativeTop+.01f,
                        [](float top,const LineBox& candidate){return top<candidate.top;});
                    const float baseline=row==line.lineBoxes.begin()?hit.top+hit.height*.8f:
                        line.y+(row-1)->top+(row-1)->baseline;
                    const auto draw=[&](float y){
                        drawDecoration(hit.left,hit.left+hit.width,y,thickness,item.decorationStyle,decoration);
                    };
                    if(underline)draw(baseline+underlineOffset+thickness*.5f);
                    if(strike)draw(baseline-em*.3f);
                    if(item.overline)draw(hit.top+1.f+std::max(0.f,(hit.height-em)*.5f));
                }
            }
        };
        for(size_t i=firstLine;i<lineCount;++i){
            const auto& line=lines[lineIndex(i)];
            if(sorted&&line.y>last)break;
            paintLine(line);
        }
        for(size_t i=firstLine;i<lineCount;++i){
            const auto& line=lines[lineIndex(i)];
            if(sorted&&line.y>last)break;
            if(line.y>last||line.y+line.height<first)continue;
            PaintClip ancestorClip(target,lineClip(line));
            for(auto id:lineMasks)maskNode(ancestorClip,id);
            for(const auto& run:line.runs){
                if(!run.item->visible||(!run.imageMarker&&run.item->kind!=Kind::Image))continue;
                const auto bounds=line.objectBounds(run);
                if(!bounds)continue;
                const auto& outer=*bounds;
                if(run.imageMarker){
                    const float x=run.item->flags&Rtl?outer.right-run.item->size:outer.left;
                    drawMarkerImage(*run.item,x,outer.top);
                    continue;
                }
                auto borderBox=D2D1::RectF(outer.left+run.margin[3],outer.top+run.margin[0],
                    outer.right-run.margin[1],outer.bottom-run.margin[2]);
                PaintClip itemClip(target,clipBounds(doc,run.item->domNodeId,true));
                drawShadows(*run.item,borderBox);
                ComPtr<ID2D1RoundedRectangleGeometry> roundedGeometry;
                ComPtr<ID2D1Layer> roundedLayer;
                const bool rounded=pushRoundedClip(roundedRect(*run.item,borderBox),roundedGeometry,roundedLayer);
                const auto imageRect=D2D1::RectF(outer.left+run.imageLeft,outer.top+run.imageTop,
                    outer.left+run.imageLeft+run.imageWidth,outer.top+run.imageTop+run.imageHeight);
                paintBackground(*run.item,borderBox,imageRect,true,LayoutBlock::root);
                drawInsetShadows(*run.item,borderBox);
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
                drawOutline(*run.item,borderBox);
            }
        }
        if(doc.focusedLink)if(auto outline=brush(0xff9b6bff)){
            for(size_t i=firstLine;i<lineCount;++i){
                const auto& focused=lines[lineIndex(i)];
                if(sorted&&focused.y>last)break;
                if(focused.y+focused.height<first||focused.y>last)continue;
                PaintClip ancestorClip(target,lineClip(focused));
                for(auto id:lineMasks)maskNode(ancestorClip,id);
                float left=std::numeric_limits<float>::max(),top=left;
                float right=std::numeric_limits<float>::lowest(),bottom=right;
                for(const auto& run:focused.runs){
                    if(!run.item->visible||run.item->linkId!=doc.focusedLink||!run.range.length)continue;
                    UINT32 count=0;
                    if(FAILED(focused.layout->HitTestTextRange(run.range.startPosition,run.range.length,
                        focused.x,focused.y,nullptr,0,&count))||!count)continue;
                    std::vector<DWRITE_HIT_TEST_METRICS> metrics(count);
                    if(FAILED(focused.layout->HitTestTextRange(run.range.startPosition,run.range.length,
                        focused.x,focused.y,metrics.data(),count,&count)))continue;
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
    };
    auto drawCollapsedBorders=[&](const CollapsedTable& table){
        const auto& outer=boxes[table.box];
        if(outer.y+outer.height<first||outer.y>last)return;
        PaintClip tableClip(target,clipBounds(doc,outer.style->domNodeId,false));
        struct Edge {
            bool vertical,preferred;
            float axis,start,end;
            unsigned width,color;
        };
        std::vector<Edge> edges;
        const bool rtl=outer.style->flags&Rtl;
        for(auto index:table.cells){
            const auto& cell=boxes[index];
            const auto& style=*cell.style;
            const auto border=unsigned(style.border);
            if(!style.visible||!border||cell.y+cell.height+border*.5f<first||cell.y-border*.5f>last)continue;
            const auto clip=clipBounds(doc,style.domNodeId?style.domNodeId:style.parentDomNodeId,!style.domNodeId);
            auto add=[&](bool vertical,bool preferred,float axis,float start,float end){
                if(clip){
                    const float clipMin=vertical?clip->left:clip->top,clipMax=vertical?clip->right:clip->bottom;
                    if(axis<clipMin||axis>clipMax)return;
                    start=std::max(start,vertical?clip->top:clip->left);
                    end=std::min(end,vertical?clip->bottom:clip->right);
                }
                if(vertical){
                    start=std::max(start,first);
                    end=std::min(end,last);
                }else if(axis+border*.5f<first||axis-border*.5f>last)return;
                if(end>start)edges.push_back({vertical,preferred,std::round(axis*64.f)/64.f,start,end,border,style.borderColor});
            };
            add(false,false,cell.y,cell.x,cell.x+cell.width);
            add(false,true,cell.y+cell.height,cell.x,cell.x+cell.width);
            add(true,rtl,cell.x,cell.y,cell.y+cell.height);
            add(true,!rtl,cell.x+cell.width,cell.y,cell.y+cell.height);
        }
        std::stable_sort(edges.begin(),edges.end(),[](const Edge& a,const Edge& b){
            return std::tie(a.vertical,a.axis,a.start)<std::tie(b.vertical,b.axis,b.start);
        });
        auto weaker=[&](size_t a,size_t b){
            const auto& x=edges[a];
            const auto& y=edges[b];
            const auto priorityX=std::tie(x.width,x.preferred),priorityY=std::tie(y.width,y.preferred);
            return priorityX==priorityY?a>b:priorityX<priorityY;
        };
        std::vector<size_t> storage;
        for(size_t begin=0;begin<edges.size();){
            size_t end=begin+1;
            const auto& firstEdge=edges[begin];
            while(end<edges.size()&&edges[end].vertical==firstEdge.vertical&&edges[end].axis==firstEdge.axis)++end;
            storage.clear();
            size_t next=begin;
            float at=firstEdge.start;
            while(next<end||!storage.empty()){
                while(next<end&&edges[next].start<=at){
                    storage.push_back(next++);
                    std::push_heap(storage.begin(),storage.end(),weaker);
                }
                while(!storage.empty()&&edges[storage.front()].end<=at){
                    std::pop_heap(storage.begin(),storage.end(),weaker);
                    storage.pop_back();
                }
                if(storage.empty()){
                    if(next<end)at=edges[next].start;
                    continue;
                }
                const auto& edge=edges[storage.front()];
                const float stop=next<end?std::min(edge.end,edges[next].start):edge.end;
                if(auto ink=brush(edge.color)){
                    const auto from=edge.vertical?D2D1::Point2F(edge.axis,at):D2D1::Point2F(at,edge.axis);
                    const auto to=edge.vertical?D2D1::Point2F(edge.axis,stop):D2D1::Point2F(stop,edge.axis);
                    target->DrawLine(from,to,ink,float(edge.width));
                }
                at=stop;
            }
            begin=end;
        }
    };
    auto drawScrollbar=[&](const ScrollContainer& scroll){
        const auto& box=boxes[scroll.box];
        const auto& style=*box.style;
        if(box.y+box.height<first||box.y>last)return;
        PaintClip clip(target,clipBounds(doc,style.domNodeId?style.domNodeId:style.parentDomNodeId,!style.domNodeId));
        for(bool horizontal:{false,true}){
            const auto bar=scrollbarGeometry(scroll,horizontal);
            if(!bar)continue;
            if(auto fill=brush(style.customScrollbarColors?style.scrollbarTrack:0x305b5964))
                target->FillRectangle(bar->track,fill);
            if(auto fill=brush(style.customScrollbarColors?style.scrollbarThumb:0xb0807b8b)){
                const float radius=(horizontal?bar->thumb.bottom-bar->thumb.top:bar->thumb.right-bar->thumb.left)*.5f;
                target->FillRoundedRectangle(D2D1::RoundedRect(bar->thumb,radius,radius),fill);
            }
        }
    };
    if(paintPasses.empty()){
        drawPass(nullptr);
        for(const auto& table:collapsedTables)drawCollapsedBorders(table);
        for(auto scroll=scrollContainers.rbegin();scroll!=scrollContainers.rend();++scroll)drawScrollbar(*scroll);
    }
    else{
        std::vector<ComPtr<ID2D1Layer>> opacityLayers;
        size_t invisibleDepth=0;
        for(const auto& pass:paintPasses){
            if(pass.kind==PaintPass::Kind::PushOpacity){
                if(invisibleDepth||pass.opacity==0){
                    ++invisibleDepth;
                    continue;
                }
                ComPtr<ID2D1Layer> layer;
                if(SUCCEEDED(target->CreateLayer(nullptr,&layer))){
                    auto parameters=D2D1::LayerParameters();
                    parameters.opacity=pass.opacity;
                    target->PushLayer(parameters,layer.Get());
                }
                opacityLayers.push_back(std::move(layer));
            }else if(pass.kind==PaintPass::Kind::PopOpacity){
                if(invisibleDepth)--invisibleDepth;
                else{
                    if(opacityLayers.back())target->PopLayer();
                    opacityLayers.pop_back();
                }
            }else if(!invisibleDepth){
                if(pass.kind==PaintPass::Kind::Scrollbars){
                    for(auto index:pass.boxes)drawScrollbar(scrollContainers[index]);
                }else if(pass.kind==PaintPass::Kind::TableBorders){
                    for(auto index:pass.boxes)drawCollapsedBorders(collapsedTables[index]);
                }else drawPass(&pass);
            }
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

void Layout::paintViewportScrollbar(const Document& doc,float offset){
    const auto bar=viewportScrollbar(doc,offset);
    if(!bar)return;
    auto target=documentGraphics().target.Get();
    if(auto ink=brush(bar->trackColor))target->FillRectangle(bar->geometry.track,ink);
    if(auto ink=brush(bar->thumbColor)){
        const auto& rect=bar->geometry.thumb;
        const float radius=(rect.right-rect.left)*.5f;
        target->FillRoundedRectangle(D2D1::RoundedRect(rect,radius,radius),ink);
    }
}

void Layout::prepareImages(const Document& doc){
    auto& graphics=documentGraphics();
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

} // namespace web

void releaseDocumentGraphics(){web::documentGraphics()={};}
