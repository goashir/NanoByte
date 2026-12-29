#pragma once
void manageTools(HWND w,POINT p){
    std::vector<MenuRow> rows={{-1,L"Extension Manager",L""},{0,L"",L""}};
    for(int i=0;i<8;i++)
        rows.push_back({100+i,toolNames[i],status[i]==2?L"Disable":status[i]?L"Enable":L"Add"});
    int cmd=trackPopup(w,p,std::move(rows),245);
    if(cmd>=100&&cmd<108){
        int& state=status[cmd-100];
        state=state==2?1:2;
        applyTools(w,true);
    }
}
void customize(HWND w,POINT p,int index){
    if(index<0){manageTools(w,p);return;}
    int tool=buttons[index];
    int cmd=trackPopup(w,p,{
        {-1,toolNames[tool],L""},{0,L"",L""},
        {21,L"Manage Extension",L""},{22,L"Disable",L""},{23,L"Remove Extension",L""},
        {0,L"",L""},{24,L"Bookmarks",L"Ctrl+B"},{25,L"History",L"Ctrl+H"},
        {0,L"",L""},{26,L"Customize Toolbar...",L""}
    },240);
    if(cmd==21) manageTools(w,p);
    if(cmd==26) openPage(w,10);
    if(cmd==24) library::show(w,library::Bookmarks);
    if(cmd==25) library::show(w,library::History);
    if(cmd==22||cmd==23){
        status[tool]=cmd==22?1:0;
        applyTools(w,true);
    }
}
void saveScreenshot(HWND w){
    RECT r;
    GetClientRect(w,&r);
    int top=header?px(96):0;
    int W=r.right,H=r.bottom-top;
    if(W<=0||H<=0) return;
    UpdateWindow(w);
    Gdiplus::Bitmap image(W,H,PixelFormat32bppRGB);
    bool ok=false;
    {
        Gdiplus::Graphics g(&image);
        HDC src=GetDC(w),dst=g.GetHDC();
        ok=BitBlt(dst,0,0,W,H,src,0,top,SRCCOPY);
        g.ReleaseHDC(dst);
        ReleaseDC(w,src);
    }
    wchar_t file[MAX_PATH]=L"Browser.png";
    OPENFILENAME of{};
    of.lStructSize=sizeof(of);
    of.hwndOwner=w;
    of.lpstrFile=file;
    of.nMaxFile=MAX_PATH;
    of.lpstrFilter=L"PNG image\0*.png\0\0";
    of.lpstrDefExt=L"png";
    of.Flags=OFN_OVERWRITEPROMPT|OFN_NOCHANGEDIR|OFN_PATHMUSTEXIST;
    if(!GetSaveFileName(&of)) return;
    const CLSID png={0x557cf406,0x1a04,0x11d3,{0x9a,0x73,0,0,0xf8,0x1e,0xf3,0x2e}};
    if(!ok||image.Save(file,&png,nullptr)!=Gdiplus::Ok)
        MessageBox(w,L"Could not save screenshot.",L"Screenshot",MB_ICONWARNING);
}
void pageMenu(HWND w,POINT p){
    int cmd=trackPopup(w,p,{
        {40,L"",L""},{0,L"",L""},
        {-1,L"Save Page As...",L"Ctrl+S"},{-1,L"Select All",L"Ctrl+A"},
        {0,L"",L""},{41,L"Take Screenshot",L""},
        {-1,L"Move Section to Mini Window",L"Beta"},{0,L"",L""},
        {-1,L"View Page Source",L"Ctrl+U"},{-1,L"Inspect",L"F12"},
        {0,L"",L""},{-1,L"Translate This Page",L""},
        {42,L"Downloads",L"Ctrl+J"},{43,L"Extensions",L"\u203A"}
    },323);
    if(cmd==40) toggleMark(w);
    if(cmd==41) saveScreenshot(w);
    if(cmd==42) library::show(w,library::Downloads);
    if(cmd==43) manageTools(w,p);
}
