#include "document.h"
#include <windows.h>
#include <wincodec.h>
#include <wrl/client.h>

namespace web {
// The broker receives exactly one small premultiplied BGRA image. Encoded
// favicon bytes and all codec state stay in the tab's sandbox during decode.
bool decodeIcon(const char* bytes,unsigned size,std::uint32_t* pixels){
    using Microsoft::WRL::ComPtr;
    if(!size||size>htmlLimit)return false;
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
}
