#pragma once
#include <windows.h>

// A UI-thread scratch DC. Grow in small steps during live resize, but release
// oversized buffers after a large size or DPI change.
class Surface {
    HDC dc=nullptr;
    HBITMAP image=nullptr;
    HGDIOBJ original=nullptr;
    int width=0, height=0;
public:
    Surface()=default;
    Surface(const Surface&)=delete;
    Surface& operator=(const Surface&)=delete;
    ~Surface(){
        if(original) SelectObject(dc,original);
        if(image) DeleteObject(image);
        if(dc) DeleteDC(dc);
    }
    HDC acquire(HDC target,int w,int h){
        if(w<=0||h<=0) return nullptr;
        if(!dc) dc=CreateCompatibleDC(target);
        if(!dc) return nullptr;
        if(width>=w&&height>=h&&width<=2*w+128&&height<=2*h+128) return dc;
        int W=(w+63)&~63,H=(h+31)&~31;
        // GDI+ rasterizes on the CPU. Keep its temporary pixels directly
        // accessible and perform a single transfer to the presentation DC.
        BITMAPINFO info{};
        info.bmiHeader={sizeof(BITMAPINFOHEADER),W,-H,1,32,BI_RGB,0,0,0,0,0};
        void* bits=nullptr;
        HBITMAP next=CreateDIBSection(target,&info,DIB_RGB_COLORS,&bits,nullptr,0);
        if(!next) next=CreateCompatibleBitmap(target,W,H);
        if(!next) return nullptr;
        auto old=SelectObject(dc,next);
        if(!old){ DeleteObject(next); return nullptr; }
        if(!original) original=old;
        if(image) DeleteObject(image);
        image=next;
        width=W;
        height=H;
        return dc;
    }
};
