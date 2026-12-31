#pragma once
#include "document.h"
#include <dwrite_3.h>
#include <wrl/client.h>

namespace web {
struct WebFont {
    Microsoft::WRL::ComPtr<IDWriteFactory5> factory;
    Microsoft::WRL::ComPtr<IDWriteInMemoryFontFileLoader> loader;
    Microsoft::WRL::ComPtr<IDWriteFontCollection1> collection;
    Microsoft::WRL::ComPtr<IDWriteFontFace> face;
    std::wstring family;
    std::vector<DWRITE_UNICODE_RANGE> coverage;
    size_t bytes=0;
    bool registered=false;
    ~WebFont();
    bool contains(std::uint32_t codePoint) const;
};

std::shared_ptr<const WebFont> unpackWebFont(std::string_view data,FontContainer expected);
std::wstring webFontKey(const Document& doc,const FontFaceRule& rule);
bool sameWebFontRules(const Document& previous,const Document& current);
std::vector<size_t> requiredWebFonts(const Document& doc);
void applyDocumentFont(IDWriteTextLayout& layout,const Document& doc,const Item& item,
                       std::wstring_view text,DWRITE_TEXT_RANGE range);
} // namespace web
