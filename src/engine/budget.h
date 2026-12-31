#pragma once
#include <cstddef>

// Static per-window targets in MiB. Cache capacity is allocated on demand.
namespace budget {
inline constexpr std::size_t MiB=1u<<20;
inline constexpr std::size_t window=3072, pressure=window*15/16;
inline constexpr std::size_t workers=8, worker=160, sheets=12;
inline constexpr std::size_t http=128, fonts=32, images=40, pageFonts=32;
inline constexpr std::size_t previews=24, favicons=48, toolbarFonts=32, sqlite=16, dns=2;
inline constexpr auto planned=workers*(worker+sheets+images+pageFonts)
    +2*(http+fonts+dns)+previews+favicons+toolbarFonts+sqlite;
static_assert(planned+640<=window); // Leave room for layouts, drawing and transfers.
constexpr std::size_t cacheMiB(std::size_t used){
    return used>=pressure?0:used>=window*7/8?8:used>=window*3/4?32:used>=window/2?64:http;
}
static_assert(cacheMiB(1535)==128&&cacheMiB(1536)==64&&cacheMiB(2304)==32&&
              cacheMiB(2688)==8&&cacheMiB(2880)==0);
}
