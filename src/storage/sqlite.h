#pragma once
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


std::wstring wide(const char*);
