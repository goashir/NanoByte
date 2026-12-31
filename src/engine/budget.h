#pragma once
#include <cstddef>

// Static per-window targets in MiB. Cache capacity is allocated on demand.
namespace budget {
inline constexpr std::size_t MiB=1u<<20;
inline constexpr std::size_t window=2048, pressure=window*15/16;
inline constexpr std::size_t workers=6, worker=128, sheets=12;
inline constexpr std::size_t http=96, fonts=24, images=32, pageFonts=24;
inline constexpr std::size_t previews=16, favicons=48, toolbarFonts=32, sqlite=16, dns=2;
inline constexpr auto planned=workers*(worker+sheets+images+pageFonts)
    +2*(http+fonts+dns)+previews+favicons+toolbarFonts+sqlite;
static_assert(planned+512<=window); // Leave room for layouts, drawing and transfers.
constexpr std::size_t cacheMiB(std::size_t used){
    return used>=pressure?0:used>=window*7/8?8:used>=window*3/4?24:used>=window/2?48:http;
}
static_assert(cacheMiB(1023)==96&&cacheMiB(1024)==48&&cacheMiB(1536)==24&&
              cacheMiB(1792)==8&&cacheMiB(1920)==0);
}
