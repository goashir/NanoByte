#pragma once
#include "document.h"

namespace web {
// The channel has 16 transfer slots. Extra sheets are scheduled in waves,
// without increasing the shared memory region or the document byte budget.
inline constexpr unsigned sheetSourceLimit=32;
static_assert(sheetSourceLimit>=sheetLimit);
}
