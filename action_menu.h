#pragma once
struct MenuRow { int command; LPCWSTR name; LPCWSTR shortcut; };
constexpr MenuRow actions[]={
    {1,L"New Tab",L"Ctrl+T"},
    {5,L"New Private Tab",L"Ctrl+Shift+P"},
    {2,L"Reopen Closed Tab",L"Ctrl+Shift+T"},
    {3,L"Close Tab",L"Ctrl+W"},
    {0,L"",L""},
    {13,L"History",L"Ctrl+H"},
    {16,L"Toggle Bookmark",L"Ctrl+D"},
    {14,L"Bookmarks",L"Ctrl+B"},
    {15,L"Downloads",L"Ctrl+J"},
    {10,L"Extensions",L"\u203A"},
    {0,L"",L""},
    {6,L"Import Data...",L""},
    {7,L"Export Data...",L""},
    {12,L"Fullscreen",L"F11"},
    {0,L"",L""},
    {8,L"Settings",L""},
    {9,L"Advanced",L"\u203A"},
    {11,L"About",L""},
    {0,L"",L""},
    {4,L"Exit",L"Alt+F4"}
};
constexpr COLORREF panel=RGB(45,36,86);
void drawMenuRow(const DRAWITEMSTRUCT& d){
    const auto& row=actions[d.itemData-1];
    RECT r=d.rcItem;
    HDC h=d.hDC;
    int saved=SaveDC(h);
    auto brush=(HBRUSH)GetStockObject(DC_BRUSH);
    SetDCBrushColor(h,panel);
    FillRect(h,&r,brush);
    if(!row.command){
        int y=(r.top+r.bottom)/2;
        RECT divider{r.left+px(5),y,r.right-px(5),y+1};
        SetDCBrushColor(h,d.itemData==5?RGB(159,112,215):RGB(89,78,129));
        FillRect(h,&divider,brush);
    }else{
        bool disabled=d.itemState&(ODS_DISABLED|ODS_GRAYED);
        if(!disabled&&(d.itemState&ODS_SELECTED)){
            SelectObject(h,GetStockObject(NULL_PEN));
            SelectObject(h,brush);
            SetDCBrushColor(h,RGB(72,61,114));
            RoundRect(h,r.left+px(4),r.top,r.right-px(4),r.bottom,px(10),px(10));
        }
        auto f=font(13,L"Segoe UI");
        SelectObject(h,f);
        SetBkMode(h,TRANSPARENT);
        r.left+=px(13);
        r.right-=px(13);
        SetTextColor(h,disabled?RGB(147,138,178):RGB(251,249,255));
        DrawText(h,row.command==12&&full?L"Exit Fullscreen":row.name,-1,&r,DT_SINGLELINE|DT_VCENTER);
        SetTextColor(h,disabled?RGB(147,138,178):RGB(192,180,231));
        DrawText(h,row.shortcut,-1,&r,DT_RIGHT|DT_SINGLELINE|DT_VCENTER);
        RestoreDC(h,saved);
        DeleteObject(f);
        return;
    }
    RestoreDC(h,saved);
}
int trackActions(HWND w,POINT p){
    HMENU m=CreatePopupMenu();
    auto background=CreateSolidBrush(panel);
    MENUINFO info{};
    info.cbSize=sizeof(info);
    info.fMask=MIM_BACKGROUND|MIM_STYLE;
    info.dwStyle=MNS_NOCHECK;
    info.hbrBack=background;
    SetMenuInfo(m,&info);
    for(size_t i=0;i<std::size(actions);++i){
        auto& row=actions[i];
        UINT flags=MF_OWNERDRAW;
        if(!row.command) flags|=MF_SEPARATOR;
        if(row.command==2&&closed.empty()) flags|=MF_GRAYED;
        AppendMenu(m,flags,row.command,reinterpret_cast<LPCWSTR>(i+1));
    }
    int cmd=TrackPopupMenu(m,TPM_RIGHTALIGN|TPM_RETURNCMD,p.x,p.y,0,w,nullptr);
    DestroyMenu(m);
    DeleteObject(background);
    return cmd;
}
