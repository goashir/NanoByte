// An isolated interop probe, never linked into NanoByte.exe. Both renderers
// draw the same ten menu labels to a DIB, including one changing highlight.
#include <windows.h>
#include <d2d1.h>
#include <dwrite.h>
#include <wrl/client.h>
#include <algorithm>
#include <cstdio>
#include <vector>
#include "../src/ui/surface.h"

using Microsoft::WRL::ComPtr;
static constexpr int W=360,H=340;
static constexpr LPCWSTR labels[]={L"New tab",L"Private window",L"History",L"Bookmarks",
    L"Downloads",L"Extensions",L"Customize toolbar",L"Settings",L"About",L"Exit"};

struct Direct {
    ComPtr<ID2D1Factory> factory;
    ComPtr<IDWriteFactory> writer;
    ComPtr<ID2D1DCRenderTarget> target;
    ComPtr<ID2D1SolidColorBrush> text,highlight;
    ComPtr<IDWriteTextFormat> font;
    bool setup(HDC dc){
        RECT bounds{0,0,W,H};
        auto props=D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_DEFAULT,
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,D2D1_ALPHA_MODE_IGNORE),96,96);
        return SUCCEEDED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED,factory.GetAddressOf()))&&
            SUCCEEDED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED,__uuidof(IDWriteFactory),
                reinterpret_cast<IUnknown**>(writer.GetAddressOf())))&&
            SUCCEEDED(factory->CreateDCRenderTarget(&props,target.GetAddressOf()))&&
            SUCCEEDED(target->BindDC(dc,&bounds))&&
            SUCCEEDED(target->CreateSolidColorBrush(D2D1::ColorF(0xfaf8ff),text.GetAddressOf()))&&
            SUCCEEDED(target->CreateSolidColorBrush(D2D1::ColorF(0x493d73),highlight.GetAddressOf()))&&
            SUCCEEDED(writer->CreateTextFormat(L"Segoe UI",nullptr,DWRITE_FONT_WEIGHT_NORMAL,
                DWRITE_FONT_STYLE_NORMAL,DWRITE_FONT_STRETCH_NORMAL,14,L"en-US",font.GetAddressOf()))&&
            SUCCEEDED(font->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER));
    }
    bool frame(int row){
        target->BeginDraw();
        target->Clear(D2D1::ColorF(0x2d2456));
        auto box=D2D1::RoundedRect(D2D1::RectF(5,row*34,W-5,row*34+34),6,6);
        target->FillRoundedRectangle(&box,highlight.Get());
        for(int i=0;i<10;i++)
            target->DrawText(labels[i],UINT32(wcslen(labels[i])),font.Get(),
                D2D1::RectF(14,i*34,W-14,i*34+34),text.Get());
        return SUCCEEDED(target->EndDraw());
    }
};

int main(){
    Surface buffer;
    HDC screen=GetDC(nullptr);
    HDC dc=buffer.acquire(screen,W,H);
    ReleaseDC(nullptr,screen);
    Direct d;
    if(!dc||!d.setup(dc)){puts("Direct2D DC target unavailable");return 1;}
    auto font=CreateFontW(-14,0,0,0,FW_NORMAL,FALSE,FALSE,FALSE,DEFAULT_CHARSET,
        OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,DEFAULT_PITCH,L"Segoe UI");
    auto saved=SaveDC(dc);
    SelectObject(dc,font);
    auto brush=(HBRUSH)GetStockObject(DC_BRUSH);
    SelectObject(dc,brush);
    SelectObject(dc,GetStockObject(NULL_PEN));
    SetBkMode(dc,TRANSPARENT);
    SetTextColor(dc,RGB(250,248,255));
    auto native=[&](int row){
        RECT r{0,0,W,H};
        SetDCBrushColor(dc,RGB(45,36,86));
        FillRect(dc,&r,brush);
        SetDCBrushColor(dc,RGB(73,61,115));
        RoundRect(dc,5,row*34,W-5,row*34+34,12,12);
        for(int i=0;i<10;i++){
            RECT line{14,i*34,W-14,i*34+34};
            DrawTextW(dc,labels[i],-1,&line,DT_SINGLELINE|DT_VCENTER|DT_NOPREFIX);
        }
        return true;
    };
    LARGE_INTEGER frequency{};
    QueryPerformanceFrequency(&frequency);
    auto now=[](){ LARGE_INTEGER t{}; QueryPerformanceCounter(&t); return t.QuadPart; };
    std::vector<int> times[2];
    for(int round=-20;round<300;round++){
        for(int i=0;i<2;++i){
            int backend=(round+i)&1,row=(round+20)%10;
            auto start=now();
            if(!(backend?d.frame(row):native(row))) return 2;
            GdiFlush();
            auto us=int((now()-start)*1000000/frequency.QuadPart);
            if(GetPixel(dc,W-10,row*34+17)!=RGB(73,61,115)) return 3;
            if(round>=0) times[backend].push_back(us);
        }
    }
    for(int i=0;i<2;++i){
        auto& t=times[i];
        std::sort(t.begin(),t.end());
        printf("%s: p50 %d us / p95 %d us\n",i?"Direct2D DC + DirectWrite":"GDI",t[150],t[284]);
    }
    RestoreDC(dc,saved);
    DeleteObject(font);
}
