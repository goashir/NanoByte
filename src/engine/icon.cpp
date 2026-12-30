#include "document.h"
#include <windows.h>
#include <wincodec.h>
#include <wrl/client.h>
#include <algorithm>
#include <cmath>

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
    GUID format{};
    if(FAILED(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&factory)))||
       FAILED(factory->CreateStream(&stream))||
       FAILED(stream->InitializeFromMemory((BYTE*)bytes,size))||
       FAILED(factory->CreateDecoderFromStream(stream.Get(),nullptr,WICDecodeMetadataCacheOnDemand,&decoder))||
       FAILED(decoder->GetContainerFormat(&format))||
       (format!=GUID_ContainerFormatPng&&format!=GUID_ContainerFormatJpeg&&format!=GUID_ContainerFormatGif)||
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
}
