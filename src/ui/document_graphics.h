#pragma once
#include "../engine/document.h"
#include <d2d1.h>
#include <dwrite_1.h>
#include <wrl/client.h>

namespace web {
using Microsoft::WRL::ComPtr;
struct Graphics {
    ComPtr<IDWriteFactory> write;
    ComPtr<IDWriteTextFormat> documentFormat;
    std::unordered_map<std::uint64_t,ComPtr<IDWriteTypography>> fontVariantTypography;
    ComPtr<ID2D1Factory> factory;
    ComPtr<ID2D1DCRenderTarget> target;
    unsigned generation=0;
    IDWriteTypography* typography(FontVariantCaps caps,std::uint64_t on,std::uint64_t off);
    bool init();
};

// The UI thread owns one Direct2D target and DirectWrite factory.
Graphics& documentGraphics();
} // namespace web
