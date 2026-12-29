#pragma once
#include "../shell.h"
namespace downloads {
#ifdef BROWSER_SMOKE_TEST
bool checkDownload();
bool checkHttps();
enum class TransferCheck { Pause, Disconnect, Switch };
bool checkTransfer(std::wstring,TransferCheck mode=TransferCheck::Pause);
#endif
struct Row {
    Identity id;
    std::wstring name,detail,action;
    int percent;
};
std::vector<Row> rows();
Row row(Identity);
void begin(HWND);
void control(Identity,bool cancel);
bool pending();
bool stopping();
bool poll();
std::wstring status();
void options(HWND,Identity,POINT);
void restore();
bool park();
void shutdown();
}
