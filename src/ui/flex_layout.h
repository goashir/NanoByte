#pragma once
#include "../engine/document.h"

namespace web {
struct FlexMargin {
    float before=0,after=0;
    bool autoBefore=false,autoAfter=false;
};
struct FlexSlot {
    size_t first=0,end=0;
    int order=0;
    float base=0,minimum=0,maximum=1e9f,grow=0,shrink=1;
    float main=0,cross=0,minCross=0,maxCross=1e9f,baseline=0;
    FlexMargin mainMargin,crossMargin;
    FlexAlign align=FlexAlign::Stretch;
    bool autoCross=true,anonymous=false,measured=false,intrinsicMain=false,autoMinMain=false;
    float mainPosition=0,crossPosition=0;
    size_t box=0,firstLine=0,endLine=0;
};
struct FlexLine {
    std::vector<size_t> slots;
    float mainUsed=0,cross=0,ascent=0;
};
struct FlexLayout {
    std::vector<FlexSlot> slots;
    std::vector<FlexLine> lines;
    float mainSize=-1,crossSize=-1,mainGap=0,crossGap=0;
    float contentTop=0,crossMin=0,crossMax=1e9f;
    bool column=false,reverseMain=false,reverseCross=false,wrap=false;
    FlexAlign justify=FlexAlign::Start,alignContent=FlexAlign::Stretch;
    FlexSlot* find(size_t first);
    void resolveMain();
    void resolveCross();
};
} // namespace web
