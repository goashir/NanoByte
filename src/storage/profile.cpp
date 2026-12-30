#include "../shell.h"

bool validProfile(const std::wstring& name){
    return !name.empty()&&name.size()<=42&&std::all_of(name.begin(),name.end(),[](wchar_t c){
        return iswalnum(c)||c=='_'||c=='-';
    });
}
std::filesystem::path profileRoot(){
#ifdef BROWSER_SMOKE_TEST
    auto root=_wgetenv(L"BROWSER_TEST_ID");
#else
    auto root=_wgetenv(L"LOCALAPPDATA");
#endif
    if(!root) return {};
    auto path=std::filesystem::path(root)/L"BrowserShell";
#ifdef BROWSER_SMOKE_TEST
    path=std::filesystem::path(L"build")/L"qa"/path;
#endif
    return path;
}
std::filesystem::path markFile(){
    auto root=profileRoot();
    if(root.empty())return {};
    auto& name=browser().profile;
    return (name==L"Default"?root:root/L"Profiles"/name)/L"bookmarks.txt";
}
void loadMarks(){
    std::ifstream file(markFile(),std::ios::binary);
    if(!file) return;
    auto& bookmarks=browser().bookmarks;
    bookmarks.clear();
    std::string line;
    while(std::getline(file,line)){
        int n=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,line.data(),line.size(),nullptr,0);
        if(n<=0) continue;
        std::wstring address(n,0);
        MultiByteToWideChar(CP_UTF8,0,line.data(),line.size(),address.data(),n);
        bookmarks.insert(address);
    }
}
void toggleMark(HWND w){
    const auto address=markAddress();
    auto& list=marks();
    if(!list.erase(address)) list.insert(address);
    refresh(w);
    InvalidateRect(w,nullptr,FALSE);
    saveMarks(w);
}
void saveMarks(HWND w){
    auto& list=marks();
    if(tabs[active].privateMode) return;
    auto path=markFile();
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(),ec);
    if(!ec){
        auto temp=path;
        temp+=L"."+std::to_wstring(browser().uid)+L".tmp";
        std::ofstream out(temp,std::ios::binary);
        for(auto& item:list){
            std::string bytes(item.size()*4,0);
            int n=WideCharToMultiByte(CP_UTF8,0,item.data(),item.size(),bytes.data(),bytes.size(),nullptr,nullptr);
            out.write(bytes.data(),n)<<'\n';
        }
        out.close();
        if(out&&MoveFileExW(temp.c_str(),path.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)) return;
        DeleteFile(temp.c_str());
    }
    MessageBox(w,L"Bookmark changes are only available in this session.",L"Bookmarks",MB_ICONWARNING);
}
void transfer(HWND w,bool importing){
    wchar_t path[MAX_PATH]{};
    OPENFILENAME of{};
    of.lStructSize=sizeof(of);
    of.hwndOwner=w;
    of.lpstrFile=path;
    of.nMaxFile=MAX_PATH;
    of.lpstrFilter=L"Tab addresses (UTF-8)\0*.txt\0\0";
    of.lpstrDefExt=L"txt";
    of.Flags=OFN_NOCHANGEDIR|OFN_PATHMUSTEXIST|(importing?OFN_FILEMUSTEXIST:OFN_OVERWRITEPROMPT);
    if(!(importing?GetOpenFileName(&of):GetSaveFileName(&of))) return;
    bool ok=false;
    if(importing){
        std::ifstream file{std::filesystem::path(path),std::ios::binary};
        std::vector<Tab> incoming;
        std::string line;
        file.seekg(0,std::ios::end);
        if(file && file.tellg()<=1024*1024){
            file.seekg(0);
            while(std::getline(file,line)){
                if(line.starts_with("\xef\xbb\xbf")) line.erase(0,3);
                if(!line.empty()&&line.back()=='\r') line.pop_back();
                if(line.empty()) continue;
                int n=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,line.data(),line.size(),nullptr,0);
                if(!n||n>32767||line.find('\0')!=line.npos||incoming.size()>=1000){
                    incoming.clear(); break;
                }
                auto& s=incoming.emplace_back().address;
                s.resize(n);
                MultiByteToWideChar(CP_UTF8,0,line.data(),line.size(),s.data(),n);
            }
            if(!incoming.empty()&&!file.bad()){
                snapshot();
                if(privateWindow) for(auto& t:incoming) t.privateMode=true;
                tabs.insert(tabs.end(),incoming.begin(),incoming.end());
                animate(w);
                activate(w,count()-1);
                ok=true;
            }
        }
    }else{
        std::ofstream file{std::filesystem::path(path),std::ios::binary};
        for(auto& tab:tabs){
            if(tab.privateMode||tab.address.empty()) continue;
            auto& s=tab.address;
            std::string bytes(s.size()*4,0);
            int n=WideCharToMultiByte(CP_UTF8,0,s.data(),s.size(),bytes.data(),bytes.size(),nullptr,nullptr);
            file.write(bytes.data(),n)<<"\r\n";
        }
        file.close();
        ok=bool(file);
    }
    if(!ok) MessageBox(w,importing?L"Use a UTF-8 text file with one address per line (up to 1 MB and 1000 tabs).":L"Could not save tab addresses.",L"NanoByte",MB_ICONWARNING);
}
void preferences(HWND w){
    applyTools(w,!privateWindow);
    if(!privateWindow){
        std::ofstream out(markFile().parent_path()/L"preferences.txt");
        out<<engine<<' '<<bookmarksBar<<' '<<liveTitles;
        for(int i:order) out<<' '<<i;
        out<<' '<<int(pagePrintingEnabled);
    }
}
void readPreferences(){
    std::ifstream in(markFile().parent_path()/L"preferences.txt");
    int n;
    if(in>>n>>bookmarksBar>>liveTitles) engine=std::clamp(n,0,2);
    std::vector<int> values;
    while(values.size()<8&&in>>n&&n>=0&&n<8&&std::find(values.begin(),values.end(),n)==values.end()) values.push_back(n);
    if(values.size()==8){
        order=values;
        pagePrintingEnabled=bool(in>>n)&&n==1;
    }
}
