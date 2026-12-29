#pragma once
#include "shell.h"

namespace windows {
struct Transfer {
    DWORD version;
    Identity uid;
    int zoom;
    POINT point;
    bool priv, sound, muted, googleSearch;
    wchar_t address[32768],location[32768],group[48];
    int color;
    LONG ready;
};
extern Transfer* incoming;
constexpr UINT checkTimer=7;
RECT placement(POINT);
bool receive(LPWSTR);
void check(HWND);
void detach(HWND,int,POINT);
}
namespace drag {
constexpr UINT scrollTimer=6;
struct Gesture {
    int index=-1, target=-1, offset=0, direction=0;
    POINT start{}, point{};
    bool moving=false, outside=false;
};
extern Gesture state;
void cancel(HWND);
void begin(int,int,int);
void move(HWND,int,int);
void scroll(HWND);
int preview(int);
void finish(HWND,Gesture);
}
