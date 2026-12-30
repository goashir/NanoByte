#pragma once
#include "document.h"
#include "markup_text.h"
#include <optional>

namespace web::markup {
inline constexpr size_t gridTrackLimit=128;
enum class GridSizing {Auto, Fixed, Fraction, MinContent, MaxContent, FitContent};
struct GridBreadth {GridSizing kind=GridSizing::Auto;BoxLength length;float fraction=0;};
struct GridTrack {GridBreadth min,max;bool collapsible=false;};
struct GridTracks {
    std::vector<GridTrack> tracks;
    std::vector<std::vector<std::string>> names{{}};
};
struct GridLineValue {int line=0;unsigned span=0;std::string name;};
struct GridArea {std::string name;size_t row=0,column=0,rows=0,columns=0;};
struct GridAreas {size_t rows=0,columns=0;std::vector<GridArea> named;};
struct GridSpace {double available=-1,gap=0,width=0,height=0;};
std::optional<GridTracks> parseGridTracks(Name raw,int font,GridSpace space={});
std::optional<GridLineValue> parseGridLine(Name raw);
std::optional<GridAreas> parseGridAreas(Name raw);
std::vector<Name> cssComponents(Name value,char separator=0);
} // namespace web::markup
