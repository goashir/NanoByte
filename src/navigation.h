#pragma once
#include "shell.h"
#include "storage/sites.h"

std::wstring searchUrl(std::wstring);
std::wstring encoded(std::wstring);
void navigate(HWND,std::wstring,bool record=true,std::wstring method=L"GET",std::string body={},web::FormEncoding encoding=web::FormEncoding::Url);
void travel(HWND,bool);
void reloadPage(HWND,bool bypassCache=false);
void stopLoading(HWND);
void maintainEngines(HWND);
void scheduleEngines(HWND,web::Time now=GetTickCount64());
constexpr UINT loadingTimer=23;
void tickLoads(HWND,web::Time);
std::wstring cleanUrl(std::wstring);
void copyText(HWND,std::wstring);
bool contains(const std::wstring&,const std::wstring&);
std::wstring host(std::wstring);
enum Source { Saved, Visit, OpenTab, InternalPage, Google, Search };
struct Result {
    Source source;
    Site site;
    int tab=-1;
    HWND peer=nullptr;
    Identity remote=0;
    int height() const { return px(source==Google?32:34); }
};
extern std::vector<Result> results;
extern int chosen,topRow;
extern bool dropdown,syncing;
extern RECT lastResults;
void invalidateResults(HWND);
void dismiss(HWND);
void suggest(HWND);
int bottomRow(HWND);
RECT resultBounds(HWND);
int rowAt(HWND,int,int);
void moveChoice(HWND,int);
void accept(HWND);
void removeSuggestion(HWND);
void completeInput();
void drawResults(HWND,HDC);
void releaseIcons();
Gdiplus::Bitmap* favicon(std::wstring);
void peerTabs(HWND,std::vector<Result>&,const std::wstring&);
void switchPeer(HWND,const Result&);
std::wstring savedTitle(const std::wstring&);
