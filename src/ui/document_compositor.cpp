#include "document_graphics.h"
#include <algorithm>

namespace web {
void Graphics::resetTarget(){
    target.Reset();
    cpuTarget.Reset();
    surface.Reset();
    surfaceWidth=surfaceHeight=0;
    ++generation;
}

bool Graphics::bind(HDC dc,const RECT& area){
    const unsigned width=unsigned(area.right-area.left),height=unsigned(area.bottom-area.top);
    if(!softwareOnly&&width<=8192&&height<=8192&&uint64_t(width)*height<=16u*1024*1024){
        if(!gpu&&FAILED(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_HARDWARE,nullptr,
            D3D11_CREATE_DEVICE_BGRA_SUPPORT,nullptr,0,D3D11_SDK_VERSION,&gpu,nullptr,nullptr)))
            softwareOnly=true;
        if(!softwareOnly&&(!surface||surfaceWidth<width||surfaceHeight<height)){
            // Reuse a surface that covers the dirty rectangle, including during scrolling.
            const auto grownWidth=std::max(width,surfaceWidth);
            const auto grownHeight=std::max(height,surfaceHeight);
            resetTarget();
            D3D11_TEXTURE2D_DESC desc{};
            desc.Width=uint64_t(grownWidth)*grownHeight<=16u*1024*1024?grownWidth:width;
            desc.Height=desc.Width==grownWidth&&uint64_t(grownWidth)*grownHeight<=16u*1024*1024?grownHeight:height;
            desc.MipLevels=desc.ArraySize=desc.SampleDesc.Count=1;
            desc.Format=DXGI_FORMAT_B8G8R8A8_UNORM;
            desc.BindFlags=D3D11_BIND_RENDER_TARGET;
            desc.MiscFlags=D3D11_RESOURCE_MISC_GDI_COMPATIBLE;
            ComPtr<ID3D11Texture2D> texture;
            auto props=D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_HARDWARE,
                D2D1::PixelFormat(desc.Format,D2D1_ALPHA_MODE_IGNORE),96,96);
            if(SUCCEEDED(gpu->CreateTexture2D(&desc,nullptr,&texture))&&SUCCEEDED(texture.As(&surface))&&
               SUCCEEDED(factory->CreateDxgiSurfaceRenderTarget(surface.Get(),&props,&target))){
                surfaceWidth=desc.Width;
                surfaceHeight=desc.Height;
            }else{
                resetTarget();
                softwareOnly=true;
            }
        }
        if(surface&&target)return true;
    }
    if(!cpuTarget){
        resetTarget();
        auto props=D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_SOFTWARE,
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,D2D1_ALPHA_MODE_IGNORE),96,96);
        if(FAILED(factory->CreateDCRenderTarget(&props,&cpuTarget)))return false;
        target=cpuTarget;
    }
    const auto result=cpuTarget->BindDC(dc,&area);
    if(FAILED(result))resetTarget();
    return SUCCEEDED(result);
}

HRESULT Graphics::present(HDC dc,const RECT& area,HRESULT result){
    if(surface&&SUCCEEDED(result)){
        HDC source{};
        result=surface->GetDC(FALSE,&source);
        if(SUCCEEDED(result)){
            POINT origin{};
            GetViewportOrgEx(dc,&origin);
            const bool copied=BitBlt(dc,area.left-origin.x,area.top-origin.y,area.right-area.left,area.bottom-area.top,
                source,0,0,SRCCOPY);
            RECT unchanged{};
            result=surface->ReleaseDC(&unchanged);
            if(!copied&&SUCCEEDED(result))result=E_FAIL;
        }
    }
    if(FAILED(result)){
        softwareOnly=true;
        resetTarget();
        gpu.Reset();
    }
    return result;
}
} // namespace web
