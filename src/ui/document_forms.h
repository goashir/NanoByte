#pragma once
#include "controls.h"
#include <optional>

// Internal bridge between document navigation, form data and the native editor.
namespace forms {
std::wstring normalizeFormText(std::wstring_view input);
std::wstring formFieldValue(const web::Document& doc,const web::Item& field,size_t index);
std::optional<std::wstring> steppedValue(const web::Document& doc,unsigned index,int direction);
bool submitFormOnEnter(HWND window,web::Document& doc,int controlIndex);

void syncEditor(HWND window,const Tab& tab,const web::Layout& layout);
bool resumeEditor(HWND window,web::Document& doc,int index);
bool handleTextKey(HWND window,web::Document& doc,WPARAM key);
} // namespace forms
