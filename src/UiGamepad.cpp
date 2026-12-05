#define WIN32_LEAN_AND_MEAN
#include "UiGamepad.h"
#include "UiLanguage.h"
#include <cstdlib>
#include <cwchar>
#include <cwctype>

namespace {
constexpr GamepadShortcut leftTrigger=1u<<16,rightTrigger=1u<<17;
constexpr GamepadShortcut triggers=leftTrigger|rightTrigger;
constexpr BYTE triggerPress=160,triggerRelease=120;
constexpr ULONGLONG triggerShortcutHold=150;
constexpr WORD dpadVertical=XINPUT_GAMEPAD_DPAD_UP|XINPUT_GAMEPAD_DPAD_DOWN;
constexpr WORD dpadHorizontal=XINPUT_GAMEPAD_DPAD_LEFT|XINPUT_GAMEPAD_DPAD_RIGHT;
constexpr WORD dpadMask=dpadVertical|dpadHorizontal;
constexpr WORD confirmBackMask=XINPUT_GAMEPAD_A|XINPUT_GAMEPAD_B;
struct ShortcutButton {GamepadShortcut mask;std::wstring_view name;};
constexpr ShortcutButton shortcutButtons[]={
    {XINPUT_GAMEPAD_LEFT_THUMB,L"LS"},{XINPUT_GAMEPAD_RIGHT_THUMB,L"RS"},
    {XINPUT_GAMEPAD_LEFT_SHOULDER,L"LB"},{XINPUT_GAMEPAD_RIGHT_SHOULDER,L"RB"},
    {leftTrigger,L"LT"},{rightTrigger,L"RT"},
    {XINPUT_GAMEPAD_START,L"Menu"},{XINPUT_GAMEPAD_BACK,L"View"},
    {XINPUT_GAMEPAD_A,L"A"},{XINPUT_GAMEPAD_B,L"B"},{XINPUT_GAMEPAD_X,L"X"},{XINPUT_GAMEPAD_Y,L"Y"},
    {XINPUT_GAMEPAD_DPAD_UP,L"DPadUp"},{XINPUT_GAMEPAD_DPAD_DOWN,L"DPadDown"},
    {XINPUT_GAMEPAD_DPAD_LEFT,L"DPadLeft"},{XINPUT_GAMEPAD_DPAD_RIGHT,L"DPadRight"}
};
constexpr GamepadShortcut captureMask=[] {
    GamepadShortcut mask=0;
    for(const auto& button:shortcutButtons)mask|=button.mask;
    return mask;
}();
bool oppositeDirections(GamepadShortcut buttons) {
    return (buttons&dpadVertical)==dpadVertical || (buttons&dpadHorizontal)==dpadHorizontal;
}
std::wstring_view trim(std::wstring_view text) {
    while(!text.empty() && std::iswspace(text.front()))text.remove_prefix(1);
    while(!text.empty() && std::iswspace(text.back()))text.remove_suffix(1);
    return text;
}
bool equalButton(std::wstring_view left,std::wstring_view right) {
    return !right.empty() && left.size()==right.size() && _wcsnicmp(left.data(),right.data(),left.size())==0;
}
bool stickInUse(const XINPUT_GAMEPAD& pad) {
    return std::abs(static_cast<int>(pad.sThumbLX))>XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE ||
           std::abs(static_cast<int>(pad.sThumbLY))>XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE;
}

UiGamepadAction getDirection(const XINPUT_GAMEPAD& pad) {
    switch(pad.wButtons & dpadMask) {
    case XINPUT_GAMEPAD_DPAD_UP: return UiGamepadAction::Up;
    case XINPUT_GAMEPAD_DPAD_DOWN: return UiGamepadAction::Down;
    case XINPUT_GAMEPAD_DPAD_LEFT: return UiGamepadAction::Left;
    case XINPUT_GAMEPAD_DPAD_RIGHT: return UiGamepadAction::Right;
    case 0: break;
    default: return UiGamepadAction::None;
    }
    const int x=pad.sThumbLX,y=pad.sThumbLY;
    constexpr int deadzone=16000;
    if(std::abs(x)>std::abs(y) && std::abs(x)>=deadzone)
        return x<0?UiGamepadAction::Left:UiGamepadAction::Right;
    if(std::abs(y)>=deadzone)return y<0?UiGamepadAction::Down:UiGamepadAction::Up;
    return UiGamepadAction::None;
}

WORD stickNavigationDirection(int x,int y,WORD previous) {
    constexpr int start=16000,release=10500,axisMargin=5000;
    const WORD horizontal=x<0?XINPUT_GAMEPAD_DPAD_LEFT:XINPUT_GAMEPAD_DPAD_RIGHT;
    const WORD vertical=y<0?XINPUT_GAMEPAD_DPAD_DOWN:XINPUT_GAMEPAD_DPAD_UP;
    const int absX=std::abs(x),absY=std::abs(y);
    if(previous==horizontal && absX>=release && absY<absX+axisMargin)return horizontal;
    if(previous==vertical && absY>=release && absX<absY+axisMargin)return vertical;
    if(absX>absY && absX>=start)return horizontal;
    if(absY>=start)return vertical;
    return 0;
}
}

bool ParseGamepadShortcut(std::wstring_view text,GamepadShortcut& shortcut) {
    text=trim(text);
    if(text==L"0"){shortcut=0;return true;}
    GamepadShortcut result=0;
    for(;;) {
        const auto split=text.find(L'+');
        const auto token=trim(text.substr(0,split));
        GamepadShortcut flag=0;
        for(const auto& button:shortcutButtons) {
            if(equalButton(token,button.name)) {
                flag=button.mask;
                break;
            }
        }
        if(!flag || (result&flag))return false;
        result|=flag;
        if(split==std::wstring_view::npos)break;
        text.remove_prefix(split+1);
    }
    if(oppositeDirections(result))return false;
    shortcut=result;
    return true;
}

std::wstring GamepadShortcutText(GamepadShortcut shortcut) {
    if(!shortcut)return L"0";
    std::wstring result;
    for(const auto& button:shortcutButtons) {
        if(!(shortcut&button.mask))continue;
        if(!result.empty())result+=L'+';
        result+=button.name;
    }
    return result;
}

namespace {
void moveFocus(HWND window,HWND focus,bool previous) {
    if(const auto next=GetNextDlgTabItem(window,focus,previous))
        SendMessageW(window,WM_NEXTDLGCTL,reinterpret_cast<WPARAM>(next),TRUE);
}
}

void UiGamepad::reset() {
    controller=XUSER_MAX_COUNT;
    buttons=0;
    dialogButton=0;
    blockedButtons=0;
    stickDirection=0;
    dpadDirection=0;
    previousShortcut=0;
    heldTriggers=0;
    shortcutDown=false;
    shortcutAt=0;
    stickBlocked=false;
    navigationActive=false;
    direction=UiGamepadAction::None;
    repeatAt=0;
}

bool UiGamepad::sample(XINPUT_GAMEPAD& pad) {
    XINPUT_STATE state{};
    if(controller<XUSER_MAX_COUNT && readState(controller,&state)==ERROR_SUCCESS) {
        pad=state.Gamepad;
        return true;
    }
    reset();
    for(DWORD index=0;index<XUSER_MAX_COUNT;++index) {
        if(readState(index,&state)!=ERROR_SUCCESS)continue;
        controller=index;
        pad=state.Gamepad;
        buttons=pad.wButtons;
        direction=getDirection(pad);
        blockedButtons=buttons;
        stickBlocked=stickInUse(pad);
        break;
    }
    return false;
}

UiGamepadAction UiGamepad::pollDialog(ULONGLONG now) {
    XINPUT_GAMEPAD pad{};
    if(!sample(pad))return UiGamepadAction::None;
    const auto pressed=pad.wButtons & ~buttons;
    buttons=pad.wButtons;
    if(pressed&XINPUT_GAMEPAD_B)dialogButton=XINPUT_GAMEPAD_B;
    else if(!dialogButton && !(buttons&XINPUT_GAMEPAD_B) && (pressed&XINPUT_GAMEPAD_A))
        dialogButton=XINPUT_GAMEPAD_A;
    if(dialogButton) {
        if(buttons&confirmBackMask)return UiGamepadAction::None;
        // Wait for release so that closing the dialog doesn't pass a held button back to the game.
        const auto action=dialogButton==XINPUT_GAMEPAD_B?UiGamepadAction::Cancel:UiGamepadAction::Confirm;
        dialogButton=0;
        return action;
    }

    const auto next=getDirection(pad);
    if(next!=direction) {
        direction=next;
        repeatAt=now+320;
        return next;
    }
    if(next!=UiGamepadAction::None && repeatAt && now>=repeatAt) {
        repeatAt=now+100;
        return next;
    }
    return UiGamepadAction::None;
}

GamepadShortcut UiGamepad::shortcutButtonsHeld(const XINPUT_GAMEPAD& pad) {
    const bool left=pad.bLeftTrigger>=((heldTriggers&leftTrigger)?triggerRelease:triggerPress);
    const bool right=pad.bRightTrigger>=((heldTriggers&rightTrigger)?triggerRelease:triggerPress);
    heldTriggers=(left?leftTrigger:0)|(right?rightTrigger:0);
    return (pad.wButtons&captureMask)|heldTriggers;
}

bool UiGamepad::pollManagerShortcut(GamepadShortcut shortcut,ULONGLONG now) {
    if(!shortcut){reset();return false;}
    XINPUT_GAMEPAD pad{};
    const bool ready=sample(pad);
    const auto heldButtons=shortcutButtonsHeld(pad);
    const bool held=(heldButtons&shortcut)==shortcut;
    if(!ready || shortcut!=previousShortcut) {
        previousShortcut=shortcut;
        shortcutDown=held;
        shortcutAt=0;
        return false;
    }
    const bool pressed=held && !shortcutDown;
    shortcutDown=held;
    // Releasing an unrelated button must not open the window with the rest of the chord still held.
    if(heldButtons!=shortcut){shortcutAt=0;return false;}
    if(!(shortcut&triggers))return pressed;
    if(pressed)shortcutAt=now+triggerShortcutHold;
    if(!shortcutAt || now<shortcutAt)return false;
    shortcutAt=0;
    return true;
}

bool UiGamepad::shortcutSample(ShortcutSample& current,bool& controllerChanged) {
    XINPUT_GAMEPAD pad{};
    const bool ready=sample(pad);
    controllerChanged=!ready;
    const auto pressed=shortcutButtonsHeld(pad);
    current={oppositeDirections(pressed)?0:pressed,CountShortcutButtons(pressed)};
    return ready || controller<XUSER_MAX_COUNT;
}

bool UiGamepad::navigationButtons(WORD& heldButtons,bool& faceButtonsHeld,bool active) {
    heldButtons=0;
    XINPUT_GAMEPAD pad{};
    const bool ready=sample(pad);
    faceButtonsHeld=(pad.wButtons&confirmBackMask)!=0;
    if(!active || !navigationActive) {
        blockedButtons=pad.wButtons;
        stickBlocked=stickInUse(pad);
        dpadDirection=stickDirection=0;
    }
    navigationActive=active;
    if(!ready || !active)return false;
    blockedButtons&=pad.wButtons;
    if(pad.wButtons&XINPUT_GAMEPAD_B)blockedButtons|=pad.wButtons&XINPUT_GAMEPAD_A;
    pad.wButtons&=static_cast<WORD>(~blockedButtons);
    const WORD confirmOrBack=pad.wButtons&confirmBackMask;
    if(confirmOrBack) {
        blockedButtons|=pad.wButtons&dpadMask;
        if(stickInUse(pad))stickBlocked=true;
        dpadDirection=stickDirection=0;
        heldButtons=confirmOrBack;
        return true;
    }
    if(stickBlocked) {
        stickBlocked=stickInUse(pad);
        pad.sThumbLX=0;pad.sThumbLY=0;
    }
    stickDirection=stickNavigationDirection(pad.sThumbLX,pad.sThumbLY,stickDirection);
    WORD vertical=pad.wButtons&dpadVertical;
    WORD horizontal=pad.wButtons&dpadHorizontal;
    if(vertical==dpadVertical)vertical=0;
    if(horizontal==dpadHorizontal)horizontal=0;
    const WORD dpad=vertical|horizontal;
    if(!(dpadDirection&dpad))dpadDirection=vertical?vertical:horizontal;
    heldButtons=(pad.wButtons&dpadMask)?dpadDirection:stickDirection;
    return true;
}

void PollDialogGamepad(HWND window,UiGamepad& gamepad,WORD listId,WORD listConfirmId) {
    if(GetForegroundWindow()!=window || !IsWindowEnabled(window)) {
        gamepad.reset();
        return;
    }
    ApplyDialogGamepadAction(window,gamepad.pollDialog(GetTickCount64()),listId,listConfirmId);
}

void ApplyDialogGamepadAction(HWND window,UiGamepadAction action,WORD listId,WORD listConfirmId) {
    if(action==UiGamepadAction::None)return;
    const auto focus=GetFocus();
    const auto list=GetDlgItem(window,listId);
    const auto language=GetDlgItem(window,UiLanguageComboId);
    if(action==UiGamepadAction::Cancel) {
        if(language && focus==language && SendMessageW(focus,CB_GETDROPPEDSTATE,0,0))
            SendMessageW(focus,CB_SHOWDROPDOWN,FALSE,0);
        else if(list && !listConfirmId && focus!=list && SendMessageW(list,LB_GETCOUNT,0,0)>0)
            SendMessageW(window,WM_NEXTDLGCTL,reinterpret_cast<WPARAM>(list),TRUE);
        else SendMessageW(window,WM_COMMAND,IDCANCEL,0);
        return;
    }
    if(!IsChild(window,focus))return;
    if(action==UiGamepadAction::Confirm) {
        if(focus==list) {
            if(listConfirmId)SendMessageW(window,WM_COMMAND,listConfirmId,0);
            else moveFocus(window,focus,false);
        } else if(focus==language) {
            const auto dropped=SendMessageW(focus,CB_GETDROPPEDSTATE,0,0);
            SendMessageW(focus,CB_SHOWDROPDOWN,!dropped,0);
        } else {
            wchar_t type[16]{};
            if(IsWindowEnabled(focus) && GetClassNameW(focus,type,16) && _wcsicmp(type,L"Button")==0)
                SendMessageW(focus,BM_CLICK,0,0);
        }
        return;
    }

    const bool vertical=action==UiGamepadAction::Up || action==UiGamepadAction::Down;
    if(vertical && (focus==list || focus==language) && IsWindowEnabled(focus)) {
        // Let the control update its selection, scrolling and existing notification handlers.
        SendMessageW(focus,WM_KEYDOWN,action==UiGamepadAction::Up?VK_UP:VK_DOWN,1);
    } else {
        if(focus==language && SendMessageW(focus,CB_GETDROPPEDSTATE,0,0))
            SendMessageW(focus,CB_SHOWDROPDOWN,FALSE,0);
        moveFocus(window,focus,action==UiGamepadAction::Up || action==UiGamepadAction::Left);
    }
}
