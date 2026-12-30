#include "controls.h"
#include "../engine/network.h"
#include "../navigation.h"

namespace {
struct ErrorCopy {
    const wchar_t* category;
    const wchar_t* title;
    const wchar_t* hint;
};

ErrorCopy errorCopy(const Tab& tab){
    if(tab.crashed)return {L"TAB STOPPED",L"This tab stopped responding",
        L"Reload the page to start a new tab process."};
    const auto& response=*tab.response;
    if(response.failed){
        const auto& error=response.title;
        if(error==L"Offline")return {L"OFFLINE MODE",L"You're offline",
            L"Turn off offline mode in Settings → System, then try again."};
        if(error.find(L"timeout")!=error.npos)return {L"CONNECTION TIMEOUT",L"The server took too long to respond",
            L"Check your connection or try again in a moment."};
        if(error.find(L"Proxy")!=error.npos||error.find(L"proxy")!=error.npos)
            return {L"PROXY ERROR",L"The proxy couldn't be reached",
                L"Check your proxy configuration in Settings → System."};
        if(error.starts_with(L"DNS"))return {L"DNS ERROR",L"We couldn't find that site",
            L"Check the spelling of the address and your internet connection."};
        if(error.starts_with(L"TLS"))return {L"SECURE CONNECTION ERROR",L"We couldn't verify a secure connection",
            L"Check your system date and time or contact the site owner."};
        if(error.find(L"redirect")!=error.npos)return {L"REDIRECT ERROR",L"We couldn't follow this redirect",
            L"Try opening the site's main address."};
        return {L"NETWORK ERROR",L"We couldn't load this page",
            L"Check your internet connection, then try again."};
    }
    switch(response.httpStatus){
    case 401:return {L"HTTP ERROR",L"Sign-in required",L"The server requires credentials for this page."};
    case 403:return {L"HTTP ERROR",L"Access denied",L"The server refused access to this page."};
    case 404:case 410:return {L"HTTP ERROR",L"Page not found",L"The address may have changed or the page may have been removed."};
    case 408:case 504:return {L"HTTP ERROR",L"The request timed out",L"Try the page again in a moment."};
    case 429:return {L"HTTP ERROR",L"Too many requests",L"Wait a while before trying again."};
    default:
        if(response.httpStatus>=500)return {L"HTTP ERROR",L"The site is temporarily unavailable",L"Try again in a moment."};
        return {L"HTTP ERROR",L"The site couldn't process this request",L"Check the address or go back to the previous page."};
    }
}
}

bool isErrorPage(){
    const auto& tab=tabs[active];
    return tab.crashed||(tab.response&&tab.response->done.load()&&
        (tab.response->failed||tab.response->httpStatus>=400));
}

void drawErrorPage(HWND window,HDC dc){
    auto& tab=tabs[active];
    auto copy=errorCopy(tab);
    RECT client{};
    GetClientRect(window,&client);
    const int top=header?px(bookmarksBar?128:96):0;
    const int cardWidth=std::min<int>(px(556),client.right-px(24));
    const bool compact=client.bottom-top<px(266);
    const int cardHeight=px(compact?62:250);
    if(cardWidth<px(140)||client.bottom<=top)return;
    int x=(client.right-cardWidth)/2;
    int y=top+std::max(px(8),(int(client.bottom)-top-cardHeight)/3);
    const int pad=cardWidth<px(330)?px(12):px(24);
    const int left=x+pad,right=x+cardWidth-pad;
    tab.viewport.limit=tab.viewport.offset=0;
    int saved=SaveDC(dc);
    IntersectClipRect(dc,0,top,client.right,client.bottom);
    SetBkMode(dc,TRANSPARENT);
    SelectObject(dc,GetStockObject(DC_BRUSH));
    SelectObject(dc,GetStockObject(DC_PEN));
    auto box=[&](RECT r,int radius,COLORREF fill,COLORREF edge){
        SetDCBrushColor(dc,fill);
        SetDCPenColor(dc,edge);
        RoundRect(dc,r.left,r.top,r.right,r.bottom,px(radius),px(radius));
    };
    auto text=[&](RECT r,const wchar_t* value,COLORREF color,UINT flags){
        SetTextColor(dc,color);
        DrawText(dc,value,-1,&r,DT_NOPREFIX|flags);
    };
    auto ink=appearance::color(RGB(245,242,255));
    auto muted=appearance::color(RGB(190,182,208));
    auto accent=appearance::color(RGB(205,176,255));
    auto surface=appearance::color(RGB(39,32,55));
    auto edge=appearance::color(RGB(86,68,118));
    box({x,y,x+cardWidth,y+cardHeight},22,surface,edge);
    if(compact){
        int actionLeft=right-px(96);
        RECT action{actionLeft,y+px(7),right,y+px(43)};
        SelectObject(dc,ui);
        text({left,y+px(7),actionLeft-px(8),y+px(43)},copy.title,ink,
             DT_SINGLELINE|DT_END_ELLIPSIS|DT_VCENTER);
        box(action,12,appearance::color(RGB(91,63,149)),accent);
        text(action,L"Try again",ink,DT_SINGLELINE|DT_CENTER|DT_VCENTER);
        RECT visible{};
        if(IntersectRect(&visible,&action,&client))links.push_back({visible,retryErrorPage,{}});
        RestoreDC(dc,saved);
        return;
    }
    box({left,y+px(18),left+px(34),y+px(52)},12,appearance::color(RGB(64,46,99)),edge);
    SelectObject(dc,headingFont);
    text({left,y+px(18),left+px(34),y+px(52)},L"!",accent,DT_SINGLELINE|DT_CENTER|DT_VCENTER);
    SelectObject(dc,ui);
    std::wstring category=copy.category;
    if(!tab.crashed&&tab.response->httpStatus>=400)category+=L" "+std::to_wstring(tab.response->httpStatus);
    text({left+px(46),y+px(18),right,y+px(52)},category.c_str(),accent,DT_SINGLELINE|DT_END_ELLIPSIS|DT_VCENTER);
    SelectObject(dc,headingFont);
    text({left,y+px(62),right,y+px(118)},copy.title,ink,DT_WORDBREAK);
    SelectObject(dc,ui);
    text({left,y+px(120),right,y+px(159)},copy.hint,muted,DT_WORDBREAK);
    auto destination=host(tab.location);
    text({left,y+px(163),right,y+px(188)},destination.c_str(),muted,DT_SINGLELINE|DT_END_ELLIPSIS);

    auto button=[&](int from,int to,int id,const wchar_t* label,bool primary){
        RECT area{from,y+px(196),to,y+px(232)},visible{};
        if(!IntersectRect(&visible,&area,&client))return;
        box(area,12,primary?appearance::color(RGB(91,63,149)):surface,primary?accent:edge);
        text(area,label,ink,DT_SINGLELINE|DT_CENTER|DT_VCENTER);
        links.push_back({visible,id,{}});
    };
    button(left,std::min(right,left+px(120)),retryErrorPage,L"Try again",true);
    if(!tab.back.empty()&&right-left>=px(218))
        button(left+px(130),left+px(218),backFromErrorPage,L"Go back",false);
    RestoreDC(dc,saved);
}
