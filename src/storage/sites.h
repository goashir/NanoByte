#pragma once
#include <string>
#include <vector>
#include <unordered_map>
struct sqlite3;
struct Site { std::wstring title,url; std::wstring day{}; double score=0; };
struct HistoryStore {
    sqlite3* db=nullptr;
    std::vector<Site> rows;
    std::unordered_map<std::wstring,size_t> byUrl;
};
void releaseHistoryCache();
bool loadSites();
bool reloadHistory();
void closeSites();
void remember(const Site&);
bool deleteSite(const std::wstring&);
bool clearHistory();
void indexHistory();
const Site* findSite(const std::wstring&);
