#pragma once
#include <string>
#include <vector>
struct Site { std::wstring title,url; std::wstring day{}; double score=0; };
extern std::vector<Site> history;
bool loadSites();
bool reloadHistory();
void closeSites();
void remember(const Site&);
bool deleteSite(const std::wstring&);
bool clearHistory();
void indexHistory();
const Site* findSite(const std::wstring&);
