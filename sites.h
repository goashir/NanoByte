#pragma once
#include <map>

struct sqlite3;
struct sqlite3_stmt;
extern "C" {
int sqlite3_open16(const void*,sqlite3**);
int sqlite3_close(sqlite3*);
int sqlite3_exec(sqlite3*,const char*,int(*)(void*,int,char**,char**),void*,char**);
int sqlite3_prepare_v2(sqlite3*,const char*,int,sqlite3_stmt**,const char**);
int sqlite3_bind_text16(sqlite3_stmt*,int,const void*,int,void(*)(void*));
int sqlite3_step(sqlite3_stmt*);
int sqlite3_finalize(sqlite3_stmt*);
}

struct Site { std::wstring title,url; };
std::vector<Site> history;
sqlite3* db=nullptr;
std::wstring wide(const char* text){
    int n=MultiByteToWideChar(CP_UTF8,0,text,-1,nullptr,0);
    std::wstring s(n,0);
    MultiByteToWideChar(CP_UTF8,0,text,-1,s.data(),n);
    if(n) s.pop_back();
    return s;
}
bool reloadHistory();
bool loadSites(){
    auto dir=markFile().parent_path();
    std::error_code ec;
    std::filesystem::create_directories(dir,ec);
    if(ec||sqlite3_open16((dir/L"sites.sqlite").c_str(),&db)) return false;
    auto res=FindResourceW(nullptr,MAKEINTRESOURCEW(2),RT_RCDATA);
    if(!res) return false;
    auto data=LockResource(LoadResource(nullptr,res));
    if(!data) return false;
    std::string sql(static_cast<const char*>(data),SizeofResource(nullptr,res));
    int seeded=0;
    if(sqlite3_exec(db,"PRAGMA user_version",[](void* data,int,char** row,char**){
        *static_cast<int*>(data)=atoi(row[0]); return 0;
    },&seeded,nullptr)) return false;
    if(!seeded&&sqlite3_exec(db,sql.c_str(),nullptr,nullptr,nullptr)) return false;
    return reloadHistory();
}
bool reloadHistory(){
    std::vector<Site> recent;
    if(!db||sqlite3_exec(db,"SELECT title,url FROM sites ORDER BY visited DESC,rowid LIMIT 1000",
        [](void* context,int,char** row,char**){
            static_cast<std::vector<Site>*>(context)->push_back({wide(row[0]),wide(row[1])});
            return 0;
        },&recent,nullptr)) return false;
    history.swap(recent);
    return true;
}
void remember(const Site& item){
    if(!db||tabs[active].privateMode||item.url.empty()) return;
    sqlite3_stmt* stmt=nullptr;
    if(sqlite3_prepare_v2(db,"INSERT OR REPLACE INTO sites(title,url,visited) VALUES(?,?,(SELECT coalesce(max(visited),0)+1 FROM sites))",-1,&stmt,nullptr)) return;
    sqlite3_bind_text16(stmt,1,item.title.c_str(),-1,nullptr);
    sqlite3_bind_text16(stmt,2,item.url.c_str(),-1,nullptr);
    int status=sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    if(status!=101) return;
    std::erase_if(history,[&](auto& h){return h.url==item.url;});
    history.insert(history.begin(),item);
    if(history.size()>1000) history.pop_back();
}
