#pragma once
#include "../shell.h"

namespace permissions {
constexpr int button=37;
bool visible();
bool indicated();
LPCWSTR glyph();
bool pending();
void dismiss();
void toggle(HWND);
void simulate(HWND);
void navigated(HWND);
void receive(HWND,int,Identity);
bool relay(HWND,const MSG&);
}
