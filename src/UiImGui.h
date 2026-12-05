#pragma once
#include "UiLanguage.h"
#include "ShortcutCapture.h"
#include "../vendor/imgui/imgui.h"
#include <functional>
#include <string>
#include <string_view>

// A frame returns 0 to keep the modal open or a Win32 dialog command to close it.
using UiImGuiFrame=std::function<int(HWND,float)>;
INT_PTR ShowImGuiDialog(HWND owner,const wchar_t* title,int width,int height,const UiImGuiFrame& frame);
void UiImGuiCaptureInput(HWND window,bool recording,ShortcutCapture* keyboard=nullptr);

std::string UiUtf8(std::wstring_view text);
std::wstring UiWide(std::string_view text);
std::string UiCaption(UiText text);
void UiImGuiHeader(UiText title,UiText subtitle,float scale);
bool UiImGuiLanguage(HWND window,float scale);
void UiImGuiFooter(float scale,UiText confirm,UiText cancel,UiText move=UiText::PadMove);
bool UiImGuiPartnerRow(const std::string& text,bool selected,float scale);
bool UiImGuiButton(UiText label,ImVec2 size,bool available=true,bool primary=false);
bool UiImGuiBack(bool popupWasOpen,bool editing=false);
