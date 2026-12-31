#pragma once
#include "markup.h"

namespace web::markup {
inline constexpr std::wstring_view inlineSvgPrefix=L"data:image/svg+xml;base64,";
inline constexpr size_t inlineSvgLimit=16384;
std::wstring inlineSvg(Element*,unsigned color);
std::string svgPayload(std::wstring_view url);
}
