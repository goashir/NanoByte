#pragma once
#include "../shell.h"
namespace downloads {
#ifdef BROWSER_SMOKE_TEST
bool checkDownload();
#endif
void begin(HWND);
void cancel();
bool running();
bool poll();
std::wstring status();
}
