#pragma once
#include <windows.h>
#include <Xinput.h>
#include <string>
#include <string_view>
#include "ShortcutCapture.h"

enum class UiGamepadAction { None, Up, Down, Left, Right, Confirm, Cancel };
using GamepadShortcut=DWORD;
constexpr GamepadShortcut DefaultGamepadShortcut=XINPUT_GAMEPAD_LEFT_THUMB|XINPUT_GAMEPAD_RIGHT_SHOULDER;
constexpr wchar_t DefaultGamepadShortcutText[]=L"LS+RB";
bool ParseGamepadShortcut(std::wstring_view text,GamepadShortcut& shortcut);
std::wstring GamepadShortcutText(GamepadShortcut shortcut);

// Choose one connected controller and sample its initial state before accepting presses.
class UiGamepad {
public:
    UiGamepad()=default;
    explicit UiGamepad(DWORD (WINAPI* read)(DWORD,XINPUT_STATE*)):readState(read){}

    UiGamepadAction pollDialog(ULONGLONG now);
    bool pollManagerShortcut(GamepadShortcut shortcut,ULONGLONG now=GetTickCount64());
    bool shortcutSample(ShortcutSample& sample,bool& controllerChanged);
    bool navigationButtons(WORD& heldButtons,bool& faceButtonsHeld,bool active=true);
    void suspendNavigation(){navigationActive=false;}
    void reset();

private:
    bool sample(XINPUT_GAMEPAD& pad);
    GamepadShortcut shortcutButtonsHeld(const XINPUT_GAMEPAD& pad);
    DWORD (WINAPI* readState)(DWORD,XINPUT_STATE*)=XInputGetState;
    DWORD controller=XUSER_MAX_COUNT;
    WORD buttons=0;
    WORD dialogButton=0;
    WORD blockedButtons=0;
    WORD stickDirection=0;
    WORD dpadDirection=0;
    GamepadShortcut previousShortcut=0;
    GamepadShortcut heldTriggers=0;
    bool shortcutDown=false;
    ULONGLONG shortcutAt=0;
    bool stickBlocked=false;
    bool navigationActive=false;
    UiGamepadAction direction=UiGamepadAction::None;
    ULONGLONG repeatAt=0;
};

constexpr UINT_PTR UiGamepadTimer=0xDB01;
constexpr UINT UiGamepadInterval=33;
void PollDialogGamepad(HWND window,UiGamepad& gamepad,WORD listId,WORD listConfirmId);
void ApplyDialogGamepadAction(HWND window,UiGamepadAction action,WORD listId,WORD listConfirmId);
