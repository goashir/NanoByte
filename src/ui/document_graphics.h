#pragma once
#include "../engine/document.h"
#include <d2d1.h>
#include <d3d11.h>
#include <dxgi.h>
#include <dwrite_1.h>
#include <wrl/client.h>

namespace web {
using Microsoft::WRL::ComPtr;
struct Graphics {
    ComPtr<IDWriteFactory> write;
    ComPtr<IDWriteTextFormat> documentFormat;
    std::unordered_map<std::uint64_t,ComPtr<IDWriteTypography>> fontVariantTypography;
    ComPtr<ID2D1Factory> factory;
    ComPtr<ID2D1RenderTarget> target;
    ComPtr<ID2D1DCRenderTarget> cpuTarget;
    ComPtr<ID3D11Device> gpu;
    ComPtr<IDXGISurface1> surface;
    unsigned surfaceWidth=0,surfaceHeight=0;
    bool softwareOnly=false;
    bool bind(HDC dc,const RECT& area);
    HRESULT present(HDC dc,const RECT& area,HRESULT result);
    void resetTarget();
    unsigned generation=0;
    IDWriteTypography* typography(FontVariantCaps caps,std::uint64_t on,std::uint64_t off);
    bool init();
};

// The UI thread owns one Direct2D target and DirectWrite factory.
Graphics& documentGraphics();
} // namespace web
