#include "sites.h"
#include "sqlite.h"
#include "../shell.h"

void indexHistory(){
    auto& [db,history,byUrl]=browser().history;
    byUrl.clear();
    byUrl.reserve(history.size());
    for(size_t i=0;i<history.size();++i) byUrl.try_emplace(history[i].url,i);
}
const Site* findSite(const std::wstring& url){
    auto& [db,history,byUrl]=browser().history;
    auto it=byUrl.find(url);
    return it==byUrl.end()?nullptr:&history[it->second];
}
void releaseHistoryCache(){
    auto db=browser().history.db;
    if(db)sqlite3_exec(db,"PRAGMA shrink_memory",nullptr,nullptr,nullptr);
}
void closeSites(){
    auto& db=browser().history.db;
    if(db) sqlite3_close(db);
    db=nullptr;
}
bool clearHistory(){
    auto& [db,history,byUrl]=browser().history;
    if(!db||sqlite3_exec(db,"DELETE FROM sites",nullptr,nullptr,nullptr)) return false;
    std::vector<Site>().swap(history);
    releaseHistoryCache();
    indexHistory();
    return true;
}
bool deleteSite(const std::wstring& url){
    auto& [db,history,byUrl]=browser().history;
    sqlite3_stmt* stmt=nullptr;
    if(!db||sqlite3_prepare_v2(db,"DELETE FROM sites WHERE url=?",-1,&stmt,nullptr)) return false;
    sqlite3_bind_text16(stmt,1,url.c_str(),-1,nullptr);
    int result=sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    if(result!=101) return false;
    std::erase_if(history,[&](auto& h){return h.url==url;});
    indexHistory();
    return true;
}
std::wstring wide(const char* text){
    int n=MultiByteToWideChar(CP_UTF8,0,text,-1,nullptr,0);
    std::wstring s(n,0);
    MultiByteToWideChar(CP_UTF8,0,text,-1,s.data(),n);
    if(n) s.pop_back();
    return s;
}
bool reloadHistory();
bool loadSites(){
    auto& db=browser().history.db;
    auto dir=markFile().parent_path();
    std::error_code ec;
    std::filesystem::create_directories(dir,ec);
    if(ec||sqlite3_open16((dir/L"sites.sqlite").c_str(),&db)) return false;
    if(sqlite3_exec(db,"PRAGMA busy_timeout=3000; PRAGMA cache_size=-12288; PRAGMA temp_store=MEMORY;",nullptr,nullptr,nullptr)) return false;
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
    if(sqlite3_exec(db,"CREATE TABLE IF NOT EXISTS frequency(url TEXT PRIMARY KEY REFERENCES sites(url) ON DELETE CASCADE,n INTEGER,last INTEGER); PRAGMA foreign_keys=ON; CREATE INDEX IF NOT EXISTS recent_visits ON sites(visited DESC);",nullptr,nullptr,nullptr)) return false;
    return reloadHistory();
}
bool reloadHistory(){
    auto& [db,history,byUrl]=browser().history;
    std::vector<Site> recent;
    if(!db||sqlite3_exec(db,"SELECT s.title,s.url,coalesce(date(f.last,'unixepoch','localtime'),'Sample sites'),coalesce(1.0*f.n/(1+max(0,strftime('%s','now')-f.last)/86400.0),0) FROM sites s LEFT JOIN frequency f ON f.url=s.url ORDER BY s.visited DESC,s.rowid LIMIT 1000",
        [](void* context,int,char** row,char**){
            static_cast<std::vector<Site>*>(context)->push_back({wide(row[0]),wide(row[1]),wide(row[2]),atof(row[3])});
            return 0;
        },&recent,nullptr)) return false;
    history.swap(recent);
    indexHistory();
    return true;
}
void remember(const Site& item){
    auto db=browser().history.db;
    if(!db||tabs[active].privateMode||item.url.empty()) return;
    sqlite3_stmt* stmt=nullptr;
    if(sqlite3_exec(db,"BEGIN IMMEDIATE",nullptr,nullptr,nullptr))return;
    auto rollback=[&]{sqlite3_exec(db,"ROLLBACK",nullptr,nullptr,nullptr);};
    if(sqlite3_prepare_v2(db,"INSERT INTO sites(title,url,visited) VALUES(?,?,(SELECT coalesce(max(visited),0)+1 FROM sites)) ON CONFLICT(url) DO UPDATE SET visited=excluded.visited,title=excluded.title",-1,&stmt,nullptr)){rollback();return;}
    sqlite3_bind_text16(stmt,1,item.title.c_str(),-1,nullptr);
    sqlite3_bind_text16(stmt,2,item.url.c_str(),-1,nullptr);
    int status=sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    if(status!=101){rollback();return;}
    if(!sqlite3_prepare_v2(db,"INSERT INTO frequency VALUES(?,1,strftime('%s','now')) ON CONFLICT(url) DO UPDATE SET n=n+1,last=excluded.last",-1,&stmt,nullptr)){
        sqlite3_bind_text16(stmt,1,item.url.c_str(),-1,nullptr);
        status=sqlite3_step(stmt);sqlite3_finalize(stmt);
    }else{rollback();return;}
    if(status!=101||sqlite3_exec(db,"COMMIT",nullptr,nullptr,nullptr)){rollback();return;}
    reloadHistory();
}
