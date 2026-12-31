#pragma once
#include "sqlite.h"
#include "../engine/document.h"
#include <string>
#include <mutex>
#include <optional>
#include <ctime>
#include <atomic>
#include <vector>

namespace net {
struct Cached {
    std::wstring title,etag;
    std::string bytes;
    long long until=0;
    std::wstring modified;
    bool revalidate=false;
    std::wstring acceptEncoding,mime;
    size_t cost() const {return bytes.size()+(title.size()+etag.size()+modified.size()+acceptEncoding.size()+mime.size())*sizeof(wchar_t);}
};
class DiskCache {
    sqlite3* db=nullptr;
    std::mutex guard;
    struct Query {
        sqlite3_stmt* q=nullptr;
        Query(sqlite3* db,const char* sql,const std::wstring& url){
            if(!sqlite3_prepare_v2(db,sql,-1,&q,nullptr))sqlite3_bind_text16(q,1,url.c_str(),-1,nullptr);
        }
        ~Query(){sqlite3_finalize(q);}
        std::wstring text(int i){
            auto p=static_cast<const wchar_t*>(sqlite3_column_text16(q,i));
            return p?p:L"";
        }
    };
    void exec(const char* sql){sqlite3_exec(db,sql,nullptr,nullptr,nullptr);}
public:
    ~DiskCache(){if(db)sqlite3_close(db);}
    void open(const std::wstring& path){
        if(db||path.empty())return;
        if(sqlite3_open16(path.c_str(),&db)){if(db)sqlite3_close(db);db=nullptr;return;}
        exec("PRAGMA page_size=4096;PRAGMA max_page_count=262144;PRAGMA busy_timeout=100;"
             "PRAGMA cache_size=-3072;PRAGMA secure_delete=ON;"
             "CREATE TABLE IF NOT EXISTS pages(url TEXT PRIMARY KEY,title TEXT,etag TEXT,body BLOB,"
             "expires INTEGER,modified TEXT,strict INTEGER,touched INTEGER,encoding TEXT,mime TEXT);"
             "CREATE INDEX IF NOT EXISTS recency ON pages(touched)");
        // Earlier versions stored only responses with no Vary field.
        if(sqlite3_exec(db,"SELECT encoding FROM pages LIMIT 0",nullptr,nullptr,nullptr)==1)
            exec("ALTER TABLE pages ADD COLUMN encoding TEXT");
        if(sqlite3_exec(db,"SELECT mime FROM pages LIMIT 0",nullptr,nullptr,nullptr)==1)
            exec("ALTER TABLE pages ADD COLUMN mime TEXT");
    }
    void clear(){std::lock_guard lock(guard);if(db)exec("DELETE FROM pages");}
    template<class Predicate> void eraseIf(Predicate matches){
        std::lock_guard lock(guard);
        if(!db)return;
        std::vector<std::wstring> keys;
        {
            Query query(db,"SELECT url FROM pages",L"");
            if(!query.q)return;
            while(sqlite3_step(query.q)==100){
                auto key=query.text(0);
                if(matches(key))keys.push_back(std::move(key));
            }
        }
        if(sqlite3_exec(db,"BEGIN IMMEDIATE",nullptr,nullptr,nullptr)!=0)return;
        for(const auto& key:keys){
            Query del(db,"DELETE FROM pages WHERE url=?",key);
            if(!del.q||sqlite3_step(del.q)!=101){exec("ROLLBACK");return;}
        }
        if(sqlite3_exec(db,"COMMIT",nullptr,nullptr,nullptr)!=0)exec("ROLLBACK");
    }
    std::optional<Cached> get(const std::wstring& key,const std::wstring& encoding){
        std::lock_guard lock(guard);
        if(!db)return {};
        Cached v;
        {
            // Legacy rows lack the media type needed to select the parser.
            Query s(db,"SELECT title,etag,body,expires,modified,strict,encoding,mime FROM pages WHERE url=? AND mime IS NOT NULL",key);
            if(!s.q||sqlite3_step(s.q)!=100)return {};
            v.acceptEncoding=s.text(6);v.mime=s.text(7);
            if(!v.acceptEncoding.empty()&&v.acceptEncoding!=encoding)return {};
            v.title=s.text(0);v.etag=s.text(1);v.modified=s.text(4);
            if(v.etag.size()>1024||v.modified.size()>128||v.etag.find_first_of(L"\r\n")!=v.etag.npos||
               v.modified.find_first_of(L"\r\n")!=v.modified.npos)return {};
            auto n=sqlite3_column_bytes(s.q,2);
            if(n>int(web::imageLimit)||v.mime.size()>511)return {};
            if(n)v.bytes.assign(static_cast<const char*>(sqlite3_column_blob(s.q,2)),n);
            v.until=sqlite3_column_int64(s.q,3);v.revalidate=sqlite3_column_int64(s.q,5)!=0;
        }
        Query touch(db,"UPDATE pages SET touched=strftime('%s','now') WHERE url=?",key);
        if(touch.q)sqlite3_step(touch.q);
        return v;
    }
    void put(const std::wstring& key,const Cached* v,
             const std::atomic<unsigned long long>& current,unsigned long long expected){
        std::lock_guard lock(guard);
        if(!db||current!=expected)return;
        if(!v){
            Query del(db,"DELETE FROM pages WHERE url=?",key);
            if(del.q)sqlite3_step(del.q);
            return;
        }
        for(int attempt=0;attempt<2;++attempt){
            Query s(db,"INSERT OR REPLACE INTO pages(url,title,etag,body,expires,modified,strict,touched,encoding,mime) "
                       "VALUES(?,?,?,?,?,?,?,strftime('%s','now'),?,?)",key);
            if(!s.q)return;
            sqlite3_bind_text16(s.q,2,v->title.c_str(),-1,nullptr);
            sqlite3_bind_text16(s.q,3,v->etag.c_str(),-1,nullptr);
            sqlite3_bind_blob(s.q,4,v->bytes.data(),int(v->bytes.size()),nullptr);
            sqlite3_bind_int64(s.q,5,v->until);
            sqlite3_bind_text16(s.q,6,v->modified.c_str(),-1,nullptr);
            sqlite3_bind_int64(s.q,7,v->revalidate);
            sqlite3_bind_text16(s.q,8,v->acceptEncoding.c_str(),-1,nullptr);
            sqlite3_bind_text16(s.q,9,v->mime.c_str(),-1,nullptr);
            if(sqlite3_step(s.q)!=13)return; // SQLITE_FULL
            exec("DELETE FROM pages WHERE rowid IN (SELECT rowid FROM pages ORDER BY touched LIMIT 256)");
        }
    }
};
}
