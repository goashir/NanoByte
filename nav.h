#pragma once
constexpr LPCWSTR engines[]={L"Google",L"Bing",L"DuckDuckGo"};

bool bookmarksBar=false;
std::wstring encoded(std::wstring text){
    std::string bytes(text.size()*4,0);
    int n=WideCharToMultiByte(CP_UTF8,0,text.data(),text.size(),bytes.data(),bytes.size(),nullptr,nullptr);
    std::wstring out;
    for(int i=0;i<n;++i){
        unsigned char c=bytes[i];
        if(isalnum(c)||c=='-'||c=='_'||c=='.') out+=wchar_t(c);
        else{ wchar_t b[4]; swprintf(b,4,L"%%%02X",unsigned(c)); out+=b; }
    }
    return out;
}
std::wstring searchUrl(std::wstring q){
    constexpr LPCWSTR urls[]={L"https://www.google.com/search?q=",L"https://www.bing.com/search?q=",L"https://duckduckgo.com/?q="};
    int provider=engine;
    for(int i=0;i<3;i++) if(q.starts_with(i==0?L"!g ":i==1?L"!b ":L"!d ")){
        provider=i; q.erase(0,3); break;
    }
    return urls[provider]+encoded(q);
}
void showInternal(HWND w);
void navigate(HWND w,std::wstring url,bool record=true){
    if(url.empty()||url.size()>32767) return;
    auto& t=tabs[active];
    if(record&&url!=t.location){
        t.back.push_back(t.location);
        if(t.back.size()>100) t.back.erase(t.back.begin());
        t.forward.clear();
    }
    t.location=url;
    t.address=url;
    t.googleSearch=false;
    activate(w,active);
    SetFocus(w);
    showInternal(w);
}
void travel(HWND w,bool reverse){
    auto& t=tabs[active];
    auto& from=reverse?t.back:t.forward;
    if(from.empty()) return;
    (reverse?t.forward:t.back).push_back(t.location);
    auto url=from.back();
    from.pop_back();
    navigate(w,url.empty()?L"about:newtab":url,false);
}
std::wstring cleanUrl(std::wstring url){
    size_t q=url.find(L'?');
    if(q==url.npos) return url;
    auto end=url.find(L'#');
    if(end<q) return url;
    std::wstring out=url.substr(0,q);
    std::wistringstream in(url.substr(q+1,end-q-1));
    std::wstring part;
    bool first=true;
    while(std::getline(in,part,L'&')){
        auto key=part.substr(0,part.find(L'='));
        for(auto& c:key) c=towlower(c);
        if(key.starts_with(L"utm_")||key==L"fbclid"||key==L"gclid"||key==L"msclkid") continue;
        out+=first?L"?":L"&"; first=false; out+=part;
    }
    return end==url.npos?out:out+url.substr(end);
}
void copyText(HWND w,std::wstring text){
    if(!OpenClipboard(w)) return;
    size_t n=(text.size()+1)*sizeof(wchar_t);
    auto mem=GlobalAlloc(GMEM_MOVEABLE,n);
    if(auto p=GlobalLock(mem)){
        memcpy(p,text.c_str(),n); GlobalUnlock(mem);
        EmptyClipboard();
        if(!SetClipboardData(CF_UNICODETEXT,mem)) GlobalFree(mem);
    }else if(mem) GlobalFree(mem);
    CloseClipboard();
}
