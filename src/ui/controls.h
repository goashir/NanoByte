#pragma once
#include "../shell.h"

struct Link { RECT r; int id; std::wstring value; };
extern std::vector<Link> links;
extern int movingTool,dropTool;
int toolTarget(int,int);
void toolAction(HWND,int);
void pageClick(HWND,int,std::wstring);
void drawPage(HWND,HDC);
inline constexpr int retryErrorPage=901,backFromErrorPage=902,onlineFromErrorPage=903;
bool isErrorPage();
void drawErrorPage(HWND,HDC);
void releaseChromeFonts();
void releaseDocumentGraphics();
void drawChrome(HDC,HWND);
void paintHeader(HWND,HDC);
void paintContent(HWND,HDC,RECT);
bool animateViewportScroll(HWND,int target);
bool paintDocument(HWND,HDC,RECT,web::Document&);
void invalidateDocumentUpdate(HWND,web::Document&);
std::wstring documentLink(int,int,bool* newContext=nullptr);
std::wstring focusedDocumentLink(POINT* clientPoint=nullptr);
std::wstring documentStatusLink(int,int);
bool beginDocumentSelection(HWND,int,int);
bool updateDocumentSelection(HWND,int,int);
bool documentSelectionActive();
bool documentSelectionExtended();
void endDocumentSelection();
void clearDocumentSelection(HWND);
bool selectAllDocumentText(HWND);
bool copyDocumentSelection(HWND);
std::wstring documentFindQuery();
bool findDocumentText(HWND,std::wstring,bool backwards=false,bool restart=false);
int formControlAt(int,int);
int formControlAt(int,int,POINT*);
bool activateFormControl(int,POINT);
int tabIndexElementAt(int,int);
std::vector<unsigned> visibleLazyImages(const web::Document&,float,float,float);
bool beginRangeInput(HWND,int,int);
bool moveRangeInput(HWND,int,int);
bool endRangeInput(HWND,int,int);
void cancelRangeInput();
bool activateFormControl(int);
bool openSelectMenu(HWND,int,int,int);
bool selectFormOption(int,int);
bool buildFormRequest(const web::Document&,int,std::wstring&,std::wstring&,std::string&);
bool submitForm(HWND,int);
bool resetForm(HWND,int);
bool openFormEditor(HWND,int);
bool focusFormControl(HWND,int);
bool focusDocumentElement(HWND,int);
bool focusDocumentBoundary(HWND,bool);
bool handleDocumentKey(HWND,WPARAM,bool);
void clearDocumentFocus(HWND);
bool handleFormEditorCommand(HWND,WPARAM,LPARAM);
bool isFormEditor(HWND);
void hideFormEditor(HWND);
void drawNotice(HDC,int,int);

struct MenuRow { int command; std::wstring name, shortcut; bool disabled=false; };
int trackPopup(HWND,POINT,std::vector<MenuRow>,int,bool alignRight=false,int initial=-1);
int trackActions(HWND,POINT);
void showMenu(HWND);
void addressMenu(HWND,POINT);
void customize(HWND,POINT,int);
void pageMenu(HWND,POINT);
void viewPageSource(HWND);
void printPage(HWND);
void linkMenu(HWND,POINT,std::wstring);
void tabMenu(HWND,int,POINT);
void overflowMenu(HWND,POINT);

namespace library {
void tickDownloads();
void downloaded(BrowserEvent);
void recolor();
void simulate(HWND);
enum Page { Downloads, Bookmarks, History };
constexpr UINT ready=WM_APP+47;
extern HWND pane,query;
void show(HWND,Page);
void hide();
void complete();
bool visible();
bool keys(MSG&);
void arrange();
void filter();
}

namespace tooltip {
constexpr UINT timer=24;
void watch(HWND,int);
void hide(HWND);
void show(HWND,POINT,std::wstring);
void fire(HWND);
void relay(HWND,const MSG&);
}

LRESULT CALLBACK procedure(HWND,UINT,WPARAM,LPARAM);
void runLoop(HWND);


struct Prompt { LPCWSTR title; std::wstring value; };
bool prompt(HWND,Prompt&);
void resetPageFont();
void releasePageFont();
namespace toolDrag {
constexpr UINT timer=28;
extern bool active;
extern float lift;
void begin(HWND,int,int,int,bool);
void move(HWND,int,int);
void cancel(HWND);
void tick(HWND);
bool lifted(int,bool);
int delta(bool);
int shift(int,bool);
}
void bookmarkEditor(HWND);
void bookmarkTree(HWND);
void readTree();
void clearPrivateTree();

extern std::wstring settingsQuery;
extern bool settingsTyping;
inline constexpr int searchSettings=66;
extern int settingsSection;
void openNetworkSettings(HWND);
std::wstring networkTransportLabel();
std::wstring networkDnsLabel();
std::wstring networkProxyLabel();
inline unsigned long long cpuTime(){
    FILETIME creation{},exit{},kernel{},user{};
    GetThreadTimes(GetCurrentThread(),&creation,&exit,&kernel,&user);
    auto ticks=[](FILETIME t){return (ULONGLONG(t.dwHighDateTime)<<32)|t.dwLowDateTime;};
    return ticks(kernel)+ticks(user);
}
