#include "document.h"
#include <windows.h>
#include <wincodec.h>
#include <d2d1_3.h>
#include <d3d11.h>
#include <dxgi.h>
#include <wrl/client.h>
#include <algorithm>
#include <cmath>
#include <cwchar>
#include <cwctype>
#include <cstring>
#include <mutex>
#include <unordered_set>

namespace web {
// The broker receives exactly one small premultiplied BGRA image. Encoded
// favicon bytes and all codec state stay in the tab's sandbox during decode.
bool decodeIcon(const char* bytes,unsigned size,std::uint32_t* pixels){
    using Microsoft::WRL::ComPtr;
    if(!size||size>iconLimit)return false;
    auto init=CoInitializeEx(nullptr,COINIT_MULTITHREADED);
    if(FAILED(init))return false;
    struct Cleanup {~Cleanup(){CoUninitialize();}} cleanup;
    ComPtr<IWICImagingFactory> factory;
    ComPtr<IWICStream> stream;
    ComPtr<IWICBitmapDecoder> decoder;
    ComPtr<IWICBitmapFrameDecode> frame;
    ComPtr<IWICBitmapScaler> scaler;
    ComPtr<IWICFormatConverter> convert;
    UINT width=0,height=0;
    GUID format{};
    return SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&factory)))&&
        SUCCEEDED(factory->CreateStream(&stream))&&
        SUCCEEDED(stream->InitializeFromMemory((BYTE*)bytes,size))&&
        SUCCEEDED(factory->CreateDecoderFromStream(stream.Get(),nullptr,WICDecodeMetadataCacheOnDemand,&decoder))&&
        SUCCEEDED(decoder->GetContainerFormat(&format))&&
        (format==GUID_ContainerFormatIco||format==GUID_ContainerFormatPng||format==GUID_ContainerFormatJpeg||
         format==GUID_ContainerFormatGif)&&
        SUCCEEDED(decoder->GetFrame(0,&frame))&&SUCCEEDED(frame->GetSize(&width,&height))&&
        width&&height&&width<=1024&&height<=1024&&
        SUCCEEDED(factory->CreateBitmapScaler(&scaler))&&
        SUCCEEDED(scaler->Initialize(frame.Get(),iconSide,iconSide,WICBitmapInterpolationModeFant))&&
        SUCCEEDED(factory->CreateFormatConverter(&convert))&&
        SUCCEEDED(convert->Initialize(scaler.Get(),GUID_WICPixelFormat32bppPBGRA,WICBitmapDitherTypeNone,
                                      nullptr,0,WICBitmapPaletteTypeCustom))&&
        SUCCEEDED(convert->CopyPixels(nullptr,iconSide*4,iconSide*iconSide*4,(BYTE*)pixels));
}
bool decodeImage(const char* bytes,unsigned size,ImageData& output){
    using Microsoft::WRL::ComPtr;
    output={};
    if(!size||size>imageLimit)return false;
    auto init=CoInitializeEx(nullptr,COINIT_MULTITHREADED);
    if(FAILED(init))return false;
    struct Cleanup {~Cleanup(){CoUninitialize();}} cleanup;
    ComPtr<IWICImagingFactory> factory;
    ComPtr<IWICStream> stream;
    ComPtr<IWICBitmapDecoder> decoder;
    ComPtr<IWICBitmapFrameDecode> frame;
    ComPtr<IWICBitmapScaler> scaler;
    ComPtr<IWICFormatConverter> convert;
    UINT width=0,height=0;
    if(FAILED(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&factory)))||
       FAILED(factory->CreateStream(&stream))||
       FAILED(stream->InitializeFromMemory((BYTE*)bytes,size))||
       FAILED(factory->CreateDecoderFromStream(stream.Get(),nullptr,WICDecodeMetadataCacheOnDemand,&decoder))||
       FAILED(decoder->GetFrame(0,&frame))||FAILED(frame->GetSize(&width,&height))||
       !width||!height||width>32768||height>32768||std::uint64_t(width)*height>(64ull<<20))return false;
    constexpr double pixelLimit=1024.*1024.;
    double ratio=std::min({1.0,1024.0/std::max(width,height),std::sqrt(pixelLimit/(double(width)*height))});
    UINT scaledWidth=std::max(1u,UINT(std::floor(width*ratio)));
    UINT scaledHeight=std::max(1u,UINT(std::floor(height*ratio)));
    if(FAILED(factory->CreateBitmapScaler(&scaler))||
       FAILED(scaler->Initialize(frame.Get(),scaledWidth,scaledHeight,WICBitmapInterpolationModeFant))||
       FAILED(factory->CreateFormatConverter(&convert))||
       FAILED(convert->Initialize(scaler.Get(),GUID_WICPixelFormat32bppPBGRA,WICBitmapDitherTypeNone,
                                  nullptr,0,WICBitmapPaletteTypeCustom)))return false;
    output.width=scaledWidth;
    output.height=scaledHeight;
    output.pixels.resize(size_t(scaledWidth)*scaledHeight);
    if(FAILED(convert->CopyPixels(nullptr,scaledWidth*4,UINT(output.pixels.size()*4),
                                  reinterpret_cast<BYTE*>(output.pixels.data())))){
        output={};
        return false;
    }
    return true;
}
bool supportsImageMime(std::wstring_view mime){
    static std::once_flag loaded;
    static std::unordered_set<std::wstring> supported;
    std::call_once(loaded,[]{
        auto init=CoInitializeEx(nullptr,COINIT_MULTITHREADED);
        if(FAILED(init))return;
        struct Cleanup {~Cleanup(){CoUninitialize();}} cleanup;
        using Microsoft::WRL::ComPtr;
        ComPtr<IWICImagingFactory> factory;
        ComPtr<IEnumUnknown> codecs;
        if(FAILED(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&factory)))||
           FAILED(factory->CreateComponentEnumerator(WICDecoder,WICComponentEnumerateDefault,&codecs)))return;
        for(;;){
            IUnknown* raw=nullptr;
            ULONG fetched=0;
            if(codecs->Next(1,&raw,&fetched)!=S_OK||!raw)break;
            ComPtr<IUnknown> unknown;unknown.Attach(raw);
            ComPtr<IWICBitmapCodecInfo> codec;
            if(FAILED(unknown.As(&codec)))continue;
            UINT chars=0;
            codec->GetMimeTypes(0,nullptr,&chars);
            if(!chars||chars>16384)continue;
            std::wstring values(chars,L'\0');
            if(FAILED(codec->GetMimeTypes(chars,values.data(),&chars)))continue;
            if(auto terminator=values.find(L'\0');terminator!=values.npos)values.resize(terminator);
            size_t start=0;
            while(start<values.size()){
                auto end=values.find_first_of(L";,",start);
                auto value=std::wstring_view(values).substr(start,end==values.npos?values.size()-start:end-start);
                while(!value.empty()&&std::iswspace(value.front()))value.remove_prefix(1);
                while(!value.empty()&&std::iswspace(value.back()))value.remove_suffix(1);
                std::wstring key(value);
                for(auto& c:key)c=std::towlower(c);
                if(!key.empty())supported.insert(std::move(key));
                if(end==values.npos)break;
                start=end+1;
            }
        }
    });
    std::wstring key(mime);
    for(auto& c:key)c=std::towlower(c);
    return supported.contains(key);
}
namespace {
using Microsoft::WRL::ComPtr;
ComPtr<ID2D1Device5> svgDevice(){
    static ComPtr<ID2D1Device5> device=[](){
        ComPtr<ID3D11Device> d3d;
        ComPtr<ID3D11DeviceContext> immediate;
        D3D_FEATURE_LEVEL level{};
        if(FAILED(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_WARP,nullptr,D3D11_CREATE_DEVICE_BGRA_SUPPORT,
                                    nullptr,0,D3D11_SDK_VERSION,&d3d,&level,&immediate)))return ComPtr<ID2D1Device5>{};
        ComPtr<IDXGIDevice> dxgi;
        if(FAILED(d3d.As(&dxgi)))return ComPtr<ID2D1Device5>{};
        ComPtr<ID2D1Factory1> factory;
        if(FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_MULTI_THREADED,__uuidof(ID2D1Factory1),nullptr,
                                    reinterpret_cast<void**>(factory.GetAddressOf()))))return ComPtr<ID2D1Device5>{};
        ComPtr<ID2D1Device> base;
        if(FAILED(factory->CreateDevice(dxgi.Get(),&base)))return ComPtr<ID2D1Device5>{};
        ComPtr<ID2D1Device5> result;
        if(FAILED(base.As(&result)))return ComPtr<ID2D1Device5>{};
        return result;
    }();
    return device;
}
std::wstring svgAttribute(ID2D1SvgElement* root,PCWSTR name){
    UINT32 length=0;
    if(FAILED(root->GetAttributeValueLength(name,D2D1_SVG_ATTRIBUTE_STRING_TYPE_SVG,&length))||!length||length>256)return {};
    std::wstring value(size_t(length)+1,L'\0');
    if(FAILED(root->GetAttributeValue(name,D2D1_SVG_ATTRIBUTE_STRING_TYPE_SVG,value.data(),UINT32(value.size()))))return {};
    value.resize(wcsnlen(value.c_str(),value.size()));
    return value;
}
bool svgDimensions(ID2D1SvgElement* root,unsigned& width,unsigned& height){
    auto view=svgAttribute(root,L"viewBox");
    if(!view.empty()){
        const wchar_t* cursor=view.c_str();
        double values[4]{};
        for(double& value:values){
            while(*cursor==L' '||*cursor==L'\t'||*cursor==L'\r'||*cursor==L'\n'||*cursor==L',')++cursor;
            wchar_t* end=nullptr;
            value=std::wcstod(cursor,&end);
            if(end==cursor||!std::isfinite(value))return false;
            cursor=end;
        }
        if(values[2]>0&&values[3]>0&&values[2]<=1e12&&values[3]<=1e12){
            double ratio=std::min({1.0,1024.0/std::max(values[2],values[3]),
                                   std::sqrt(1024.0*1024.0/(values[2]*values[3]))});
            width=std::clamp(unsigned(std::floor(values[2]*ratio)),1u,1024u);
            height=std::clamp(unsigned(std::floor(values[3]*ratio)),1u,1024u);
            return true;
        }
    }
    auto length=[](const std::wstring& text)->unsigned{
        if(text.empty())return 0;
        wchar_t* end=nullptr;
        auto value=std::wcstod(text.c_str(),&end);
        if(end==text.c_str()||!std::isfinite(value)||value<=0||value>32768)return 0;
        auto unit=end;
        while(*unit==L' '||*unit==L'\t')++unit;
        if(*unit&&wcscmp(unit,L"px")&&wcscmp(unit,L"PX"))return 0;
        return std::clamp(unsigned(std::lround(value)),1u,1024u);
    };
    width=length(svgAttribute(root,L"width"));
    height=length(svgAttribute(root,L"height"));
    if(!width&&!height){width=height=256;return true;}
    if(!width)width=height;
    if(!height)height=width;
    return true;
}
}
bool decodeSvgImage(const char* bytes,unsigned size,ImageData& output){
    output={};
    if(!bytes||size<4||size>imageLimit)return false;
    auto init=CoInitializeEx(nullptr,COINIT_MULTITHREADED);
    if(FAILED(init))return false;
    struct Cleanup {~Cleanup(){CoUninitialize();}} cleanup;
    auto device=svgDevice();
    if(!device)return false;
    ComPtr<ID2D1DeviceContext5> context;
    ComPtr<ID2D1SvgDocument> svg;
    ComPtr<ID2D1SvgElement> root;
    ComPtr<IWICImagingFactory> factory;
    ComPtr<IWICStream> stream;
    if(FAILED(device->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE,&context))||
       FAILED(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&factory)))||
       FAILED(factory->CreateStream(&stream))||FAILED(stream->InitializeFromMemory((BYTE*)bytes,size))||
       FAILED(context->CreateSvgDocument(stream.Get(),D2D1_SIZE_F{256,256},&svg)))return false;
    svg->GetRoot(&root);
    unsigned width=0,height=0;
    if(!root||!svgDimensions(root.Get(),width,height)||FAILED(svg->SetViewportSize(D2D1_SIZE_F{float(width),float(height)})))return false;
    D2D1_BITMAP_PROPERTIES1 targetProperties{};
    targetProperties.pixelFormat={DXGI_FORMAT_B8G8R8A8_UNORM,D2D1_ALPHA_MODE_PREMULTIPLIED};
    targetProperties.dpiX=targetProperties.dpiY=96;
    targetProperties.bitmapOptions=D2D1_BITMAP_OPTIONS_TARGET;
    ComPtr<ID2D1Bitmap1> target;
    if(FAILED(context->CreateBitmap(D2D1_SIZE_U{width,height},nullptr,0,&targetProperties,&target)))return false;
    context->SetTarget(target.Get());
    context->BeginDraw();
    context->Clear(D2D1_COLOR_F{0,0,0,0});
    context->DrawSvgDocument(svg.Get());
    auto drawn=context->EndDraw();
    context->SetTarget(nullptr);
    if(FAILED(drawn))return false;
    D2D1_BITMAP_PROPERTIES1 readProperties=targetProperties;
    readProperties.bitmapOptions=D2D1_BITMAP_OPTIONS_CPU_READ|D2D1_BITMAP_OPTIONS_CANNOT_DRAW;
    ComPtr<ID2D1Bitmap1> readback;
    if(FAILED(context->CreateBitmap(D2D1_SIZE_U{width,height},nullptr,0,&readProperties,&readback))||
       FAILED(readback->CopyFromBitmap(nullptr,target.Get(),nullptr)))return false;
    D2D1_MAPPED_RECT mapped{};
    if(FAILED(readback->Map(D2D1_MAP_OPTIONS_READ,&mapped)))return false;
    output.width=width;
    output.height=height;
    output.pixels.resize(size_t(width)*height);
    for(unsigned y=0;y<height;++y)
        std::memcpy(output.pixels.data()+size_t(y)*width,mapped.bits+size_t(y)*mapped.pitch,size_t(width)*4);
    readback->Unmap();
    return true;
}
}
