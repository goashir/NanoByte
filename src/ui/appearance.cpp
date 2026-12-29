#include "../engine/network.h"
#include "permissions.h"
#include "controls.h"
#include "../navigation.h"
#include <codecvt>
#include <iomanip>

namespace appearance {
int theme=0,accent=0;
bool light=false;
std::vector<std::pair<std::wstring,std::wstring>> providers;
LPCWSTR provider(){return engine<3?engines[engine]:providers[engine-3].first.c_str();}
COLORREF color(COLORREF value){
    int r=GetRValue(value),g=GetGValue(value),b=GetBValue(value);
    bool violet=b>g+10&&b>r+4&&r>=g;
    if(violet&&accent){
        constexpr int tones[][3]={{0,0,0},{46,166,224},{20,185,151},{242,124,159},{232,151,46}};
        int spread=b-g;
        auto& t=tones[accent];
        r=g+t[0]*spread/255;
        b=g+t[2]*spread/255;
        g+=t[1]*spread/255;
    }
    if(light){
        int l=(r*3+g*6+b)/10;
        int base=l<88?std::max(155,272-l):std::max(25,202-l*3/4);
        auto channel=[&](int v){return std::clamp(base+(v-l)*2/3,0,255);};
        return RGB(channel(r),channel(g),channel(b));
    }
    return RGB(r,g,b);
}
unsigned paint(unsigned argb){
    auto c=color(RGB(argb>>16,argb>>8,argb));
    return (argb&0xff000000)|(GetRValue(c)<<16)|(GetGValue(c)<<8)|GetBValue(c);
}
void resolve(){
    DWORD value=0,size=sizeof(value);
    light=theme==1||(theme==2&&RegGetValueW(HKEY_CURRENT_USER,
        L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
        L"AppsUseLightTheme",RRF_RT_REG_DWORD,nullptr,&value,&size)==ERROR_SUCCESS&&value);
    page=color(RGB(28,27,34));field=color(RGB(25,22,37));
    DeleteObject(fieldBrush);fieldBrush=CreateSolidBrush(field);
}
void apply(HWND w){
    resolve();
    auto old=(HBRUSH)SetClassLongPtr(w,GCLP_HBRBACKGROUND,(LONG_PTR)CreateSolidBrush(page));
    if(old) DeleteObject(old);
    BOOL dark=!light;
    DwmSetWindowAttribute(w,DWMWA_USE_IMMERSIVE_DARK_MODE,&dark,sizeof(dark));
    DwmSetWindowAttribute(w,DWMWA_CAPTION_COLOR,&page,sizeof(page));
    library::recolor();
    RedrawWindow(w,nullptr,nullptr,RDW_INVALIDATE|RDW_ALLCHILDREN);
}
static auto file(){return markFile().parent_path()/L"appearance.txt";}
static bool valid(const std::wstring& url){
    return url.starts_with(L"https://")&&url.find(L"%s")!=url.npos;
}
void load(){
    std::wifstream in(file());
    in.imbue(std::locale(std::locale::classic(),new std::codecvt_utf8_utf16<wchar_t>));
    int selected=-1;
    in>>theme>>accent>>selected;
    theme=std::clamp(theme,0,2);accent=std::clamp(accent,0,4);
    std::wstring title,url;
    while(in>>std::quoted(title)>>std::quoted(url))
        if(!title.empty()&&valid(url)) providers.emplace_back(title,url);
    if(selected>=3&&selected<3+int(providers.size())) engine=selected;
    resolve();
}
void save(){
    if(privateWindow) return;
    std::wofstream out(file());
    out.imbue(std::locale(std::locale::classic(),new std::codecvt_utf8_utf16<wchar_t>));
    out<<theme<<' '<<accent<<' '<<engine<<'\n';
    for(auto& p:providers) out<<std::quoted(p.first)<<' '<<std::quoted(p.second)<<'\n';
}
void manage(HWND w){
    POINT pt;GetCursorPos(&pt);
    std::vector<MenuRow> items;
    for(int i=0;i<3+int(providers.size());++i)
        items.push_back({100+i,i<3?engines[i]:providers[i-3].first,i==engine?L"Default":L""});
    items.push_back({10,L"Add search engine...",L"+"});
    if(engine>=3){
        items.push_back({11,L"Edit current engine...",L""});
        items.push_back({12,L"Remove current engine",L""});
    }
    int id=trackPopup(w,pt,items,310);
    if(!id) return;
    if(id>=100) engine=id-100;
    else if(id==12){providers.erase(providers.begin()+engine-3);engine=0;}
    else{
        Prompt name{L"Search engine name",id==11?providers[engine-3].first:L""};
        Prompt url{L"HTTPS search URL with %s",id==11?providers[engine-3].second:L"https://example.com/search?q=%s"};
        if(!prompt(w,name)||!prompt(w,url)) return;
        if(!valid(url.value)){MessageBox(w,L"Enter an HTTPS URL containing %s.",L"Search",MB_OK);return;}
        if(id==10){engine=3+int(providers.size());providers.emplace_back();}
        providers[engine-3]={name.value,url.value};
    }
    save();preferences(w);
}
void site(HWND w){
    if(permissions::indicated()){permissions::toggle(w);return;}
    auto& t=tabs[active];
    std::wstring info=host(t.location)+L"\n";
    if(net::offline())info+=L"Working offline\n";
    if(auto p=t.response){
        if(p->done)info+=p->title+L"\n"+p->url;
        else info+=L"Connecting...";
    }else info+=L"Local preview";
    info+=L"\n\nNo device access granted.";
    MessageBox(w,info.c_str(),L"Site information",MB_OK);
}
}
