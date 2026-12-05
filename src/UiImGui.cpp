#define WIN32_LEAN_AND_MEAN
#include "UiImGui.h"
#include "UiGamepad.h"
#include "PartnerHotkey.h"
#include "../vendor/imgui/backends/imgui_impl_dx11.h"
#include "../vendor/imgui/backends/imgui_impl_win32.h"
#include <d3d11.h>
#include <dwmapi.h>
#include <wrl/client.h>
#include <algorithm>
#include <atomic>
#include <cwchar>

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND,UINT,WPARAM,LPARAM);

namespace {
using Microsoft::WRL::ComPtr;
constexpr wchar_t dialogClass[]=L"CrimsonDesert.Partner.ImGuiDialog";
constexpr UINT_PTR frameTimer=1;
std::atomic_flag dialogOpen=ATOMIC_FLAG_INIT;
constexpr ImVec4 canvas{0.070f,0.085f,0.086f,1};
constexpr ImVec4 panel{0.104f,0.125f,0.123f,1};
constexpr ImVec4 line{0.266f,0.306f,0.280f,1};
constexpr ImVec4 ink{0.955f,0.943f,0.906f,1};
constexpr ImVec4 muted{0.687f,0.733f,0.695f,1};
constexpr ImVec4 gold{0.948f,0.808f,0.528f,1};
constexpr ImVec4 hover{0.220f,0.269f,0.235f,1};
constexpr ImVec4 selectedFill{0.293f,0.252f,0.156f,1};

struct CurrentContext {
    ImGuiContext* previous=ImGui::GetCurrentContext();
    explicit CurrentContext(ImGuiContext* context){ImGui::SetCurrentContext(context);}
    ~CurrentContext(){ImGui::SetCurrentContext(previous);}
};

void applyStyle(float scale) {
    auto& style=ImGui::GetStyle();
    ImGui::StyleColorsDark(&style);
    style.WindowPadding={24,22};
    style.FramePadding={12,8};
    style.ItemSpacing={10,8};
    style.WindowBorderSize=0;
    style.ChildBorderSize=1;
    style.PopupBorderSize=1;
    style.ChildRounding=9;
    style.FrameRounding=6;
    style.PopupRounding=7;
    style.ScrollbarSize=11;
    style.ScaleAllSizes(scale);
    style.FontSizeBase=16*scale;
    auto* colors=style.Colors;
    colors[ImGuiCol_Text]=ink;
    colors[ImGuiCol_TextDisabled]=muted;
    colors[ImGuiCol_WindowBg]=canvas;
    colors[ImGuiCol_ChildBg]=panel;
    colors[ImGuiCol_PopupBg]=panel;
    colors[ImGuiCol_Border]=line;
    colors[ImGuiCol_Separator]=line;
    colors[ImGuiCol_FrameBg]={0.150f,0.173f,0.159f,1};
    colors[ImGuiCol_FrameBgHovered]=hover;
    colors[ImGuiCol_FrameBgActive]=hover;
    colors[ImGuiCol_Button]=colors[ImGuiCol_FrameBg];
    colors[ImGuiCol_ButtonHovered]=hover;
    colors[ImGuiCol_ButtonActive]=selectedFill;
    colors[ImGuiCol_Header]=selectedFill;
    colors[ImGuiCol_HeaderHovered]=hover;
    colors[ImGuiCol_HeaderActive]=selectedFill;
    colors[ImGuiCol_NavCursor]=gold;
    colors[ImGuiCol_ScrollbarBg]=panel;
    colors[ImGuiCol_ScrollbarGrab]=line;
    colors[ImGuiCol_TextSelectedBg]={0.570f,0.451f,0.253f,0.65f};
}

bool loadFonts(ImGuiIO& io) {
    wchar_t windows[MAX_PATH]{};
    if(!GetWindowsDirectoryW(windows,MAX_PATH))return false;
    const auto path=std::wstring(windows)+L"\\Fonts\\";
    for(const auto* filename:{L"msyh.ttc",L"simsun.ttc",L"msjh.ttc"}) {
        const auto font=path+filename;
        if(GetFileAttributesW(font.c_str())==INVALID_FILE_ATTRIBUTES)continue;
        io.FontDefault=io.Fonts->AddFontFromFileTTF(UiUtf8(font).c_str());
        if(io.FontDefault)return true;
    }
    return false;
}

void addGamepadState(ImGuiIO& io,WORD buttons,bool connected) {
    if(connected)io.BackendFlags|=ImGuiBackendFlags_HasGamepad;
    else io.BackendFlags&=~ImGuiBackendFlags_HasGamepad;
    const struct {ImGuiKey key;WORD button;} mapped[]={
        {ImGuiKey_GamepadFaceDown,XINPUT_GAMEPAD_A},{ImGuiKey_GamepadFaceRight,XINPUT_GAMEPAD_B},
        {ImGuiKey_GamepadDpadLeft,XINPUT_GAMEPAD_DPAD_LEFT},{ImGuiKey_GamepadDpadRight,XINPUT_GAMEPAD_DPAD_RIGHT},
        {ImGuiKey_GamepadDpadUp,XINPUT_GAMEPAD_DPAD_UP},{ImGuiKey_GamepadDpadDown,XINPUT_GAMEPAD_DPAD_DOWN}
    };
    for(const auto& item:mapped)io.AddKeyEvent(item.key,(buttons&item.button)!=0);
}

struct Dialog {
    HWND window=nullptr;
    HWND owner=nullptr;
    bool ownerEnabled=false;
    bool platformReady=false,rendererReady=false,closed=false,accepted=false,closeRequested=false;
    bool recording=false;
    ShortcutCapture* keyboardCapture=nullptr;
    ImGuiContext* context=nullptr;
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> graphics;
    ComPtr<IDXGISwapChain> swap;
    ComPtr<ID3D11RenderTargetView> target;
    UiGamepad gamepad;
    UINT width=0,height=0;
    float scale=1;

    ~Dialog() {
        if(window)DestroyWindow(window);
        if(context) {
            CurrentContext use(context);
            if(rendererReady)ImGui_ImplDX11_Shutdown();
            if(platformReady)ImGui_ImplWin32_Shutdown();
            ImGui::DestroyContext(context);
        }
        if(ownerEnabled && IsWindow(owner)) {
            EnableWindow(owner,TRUE);
            SetActiveWindow(owner);
        }
    }

    bool initGraphics() {
        DXGI_SWAP_CHAIN_DESC description{};
        description.BufferDesc.Format=DXGI_FORMAT_R8G8B8A8_UNORM;
        description.BufferCount=2;
        description.BufferUsage=DXGI_USAGE_RENDER_TARGET_OUTPUT;
        description.OutputWindow=window;
        description.SampleDesc.Count=1;
        description.Windowed=TRUE;
        description.SwapEffect=DXGI_SWAP_EFFECT_DISCARD;
        for(const auto driver:{D3D_DRIVER_TYPE_HARDWARE,D3D_DRIVER_TYPE_WARP}) {
            if(SUCCEEDED(D3D11CreateDeviceAndSwapChain(nullptr,driver,nullptr,0,nullptr,0,D3D11_SDK_VERSION,
                &description,swap.ReleaseAndGetAddressOf(),device.ReleaseAndGetAddressOf(),nullptr,graphics.ReleaseAndGetAddressOf()))) {
                ComPtr<IDXGIFactory> factory;
                if(SUCCEEDED(swap->GetParent(IID_PPV_ARGS(factory.GetAddressOf()))))
                    factory->MakeWindowAssociation(window,DXGI_MWA_NO_ALT_ENTER);
                return true;
            }
        }
        return false;
    }

    bool init() {
        if(!initGraphics())return false;
        auto* previous=ImGui::GetCurrentContext();
        context=ImGui::CreateContext();
        ImGui::SetCurrentContext(previous);
        CurrentContext use(context);
        auto& io=ImGui::GetIO();
        io.IniFilename=nullptr;
        io.LogFilename=nullptr;
        io.ConfigFlags|=ImGuiConfigFlags_NavEnableKeyboard|ImGuiConfigFlags_NavEnableGamepad;
        io.ConfigNavCursorVisibleAlways=true;
        io.ConfigNavEscapeClearFocusItem=false;
        if(!loadFonts(io))return false;
        applyStyle(scale);
        platformReady=ImGui_ImplWin32_Init(window);
        if(!platformReady)return false;
        rendererReady=ImGui_ImplDX11_Init(device.Get(),graphics.Get());
        return rendererReady && ImGui_ImplDX11_CreateDeviceObjects();
    }

    bool draw(const UiImGuiFrame& frame,int& result) {
        if(closeRequested)result=IDCANCEL;
        WORD buttons=0;
        bool faceButtonsHeld=false;
        const bool navActive=(!recording || keyboardCapture) && GetForegroundWindow()==window;
        const bool connected=gamepad.navigationButtons(buttons,faceButtonsHeld,navActive);
        const auto finish=[&] {
            if(!faceButtonsHeld){accepted=true;closed=true;}
            return true;
        };
        if(result)return finish();

        RECT bounds{};
        if(!GetClientRect(window,&bounds) || bounds.right<=0 || bounds.bottom<=0 || IsIconic(window))return true;
        const auto w=static_cast<UINT>(bounds.right),h=static_cast<UINT>(bounds.bottom);
        if(w!=width || h!=height) {
            graphics->OMSetRenderTargets(0,nullptr,nullptr);
            target.Reset();
            if(FAILED(swap->ResizeBuffers(0,w,h,DXGI_FORMAT_UNKNOWN,0)))return false;
            ComPtr<ID3D11Texture2D> buffer;
            if(FAILED(swap->GetBuffer(0,IID_PPV_ARGS(buffer.GetAddressOf()))) ||
               FAILED(device->CreateRenderTargetView(buffer.Get(),nullptr,target.GetAddressOf())))return false;
            width=w;height=h;
        }
        CurrentContext use(context);
        ImGui_ImplDX11_NewFrame();
        ImGui_ImplWin32_NewFrame();
        addGamepadState(ImGui::GetIO(),buttons,connected);
        ImGui::NewFrame();
        ImGui::SetNextWindowPos({0,0});
        ImGui::SetNextWindowSize(ImGui::GetIO().DisplaySize);
        ImGui::Begin("##partner-dialog",nullptr,ImGuiWindowFlags_NoDecoration|ImGuiWindowFlags_NoSavedSettings|
            ImGuiWindowFlags_NoBringToFrontOnFocus|ImGuiWindowFlags_NoMove);
        result=frame(window,scale);
        ImGui::End();
        ImGui::Render();
        if(result)return finish();
        const float clear[]={canvas.x,canvas.y,canvas.z,canvas.w};
        graphics->OMSetRenderTargets(1,target.GetAddressOf(),nullptr);
        graphics->ClearRenderTargetView(target.Get(),clear);
        ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
        return SUCCEEDED(swap->Present(1,0));
    }
};

LRESULT CALLBACK dialogProc(HWND window,UINT message,WPARAM wp,LPARAM lp) {
    auto* dialog=reinterpret_cast<Dialog*>(GetWindowLongPtrW(window,GWLP_USERDATA));
    if(message==WM_NCCREATE) {
        dialog=static_cast<Dialog*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
        SetWindowLongPtrW(window,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(dialog));
    }
    if(message==WM_CLOSE && dialog){dialog->closeRequested=true;return 0;}
    if(message==WM_NCDESTROY && dialog){dialog->closed=true;dialog->window=nullptr;SetWindowLongPtrW(window,GWLP_USERDATA,0);}
    if(message==WM_ERASEBKGND)return 1;
    if(message==WM_PAINT){PAINTSTRUCT paint{};BeginPaint(window,&paint);EndPaint(window,&paint);return 0;}
    if(dialog && dialog->keyboardCapture) {
        if(message==WM_KEYDOWN || message==WM_KEYUP || message==WM_SYSKEYDOWN || message==WM_SYSKEYUP) {
            if(GetForegroundWindow()==window)dialog->keyboardCapture->sample(ReadPartnerHotkeySample(GetKeyState));
            return 0;
        }
        if(message==WM_CHAR || message==WM_SYSCHAR || message==WM_IME_CHAR)return 0;
    }
    if(dialog && dialog->platformReady) {
        CurrentContext use(dialog->context);
        if(const auto event=ImGui_ImplWin32_WndProcHandler(window,message,wp,lp))return event;
    }
    return DefWindowProcW(window,message,wp,lp);
}

HINSTANCE windowModule() {
    HMODULE module=nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
        dialogClass,&module);
    return module;
}

bool registerDialogClass(HINSTANCE module) {
    WNDCLASSW type{};
    type.lpfnWndProc=dialogProc;
    type.hInstance=module;
    type.hCursor=LoadCursor(nullptr,IDC_ARROW);
    type.lpszClassName=dialogClass;
    return RegisterClassW(&type)!=0 || GetLastError()==ERROR_CLASS_ALREADY_EXISTS;
}

void footerKey(const char* key,UiText text,float scale) {
    const auto size=ImGui::CalcTextSize(key);
    const ImVec2 pos=ImGui::GetCursorScreenPos();
    ImGui::GetWindowDrawList()->AddRectFilled(pos,{pos.x+size.x+14*scale,pos.y+size.y+7*scale},
        ImGui::GetColorU32(hover),4*scale);
    ImGui::GetWindowDrawList()->AddText({pos.x+7*scale,pos.y+3*scale},ImGui::GetColorU32(gold),key);
    ImGui::Dummy({size.x+14*scale,size.y+7*scale});
    ImGui::SameLine(0,7*scale);
    ImGui::TextColored(muted,"%s",UiCaption(text).c_str());
}
}

INT_PTR ShowImGuiDialog(HWND owner,const wchar_t* title,int width,int height,const UiImGuiFrame& frame) {
    if(dialogOpen.test_and_set())return IDCANCEL;
    struct Slot {~Slot(){dialogOpen.clear();}} slot;
    const auto module=windowModule();
    if(!module || !registerDialogClass(module))return -1;
    Dialog dialog;
    dialog.owner=owner;
    const auto dpi=owner?GetDpiForWindow(owner):GetDpiForSystem();
    MONITORINFO monitor{sizeof(monitor)};
    if(!GetMonitorInfoW(MonitorFromWindow(owner,MONITOR_DEFAULTTOPRIMARY),&monitor))return -1;
    const auto& work=monitor.rcWork;
    dialog.scale=(std::min)({dpi?dpi/96.0f:1.0f,(work.right-work.left-20.0f)/width,(work.bottom-work.top-54.0f)/height});
    constexpr DWORD style=WS_POPUP|WS_CAPTION|WS_SYSMENU;
    constexpr DWORD exStyle=WS_EX_DLGMODALFRAME;
    RECT bounds{0,0,static_cast<LONG>(width*dialog.scale),static_cast<LONG>(height*dialog.scale)};
    AdjustWindowRectExForDpi(&bounds,style,FALSE,exStyle,dpi?dpi:96);
    dialog.window=CreateWindowExW(exStyle,dialogClass,title,style,work.left,work.top,
        bounds.right-bounds.left,bounds.bottom-bounds.top,owner,nullptr,module,&dialog);
    if(!dialog.window || !dialog.init())return -1;
    const BOOL dark=TRUE;
    DwmSetWindowAttribute(dialog.window,20,&dark,sizeof(dark));
    CenterUiDialog(dialog.window,owner);
    if(!SetTimer(dialog.window,frameTimer,16,nullptr))return -1;
    dialog.ownerEnabled=owner && IsWindowEnabled(owner);
    if(dialog.ownerEnabled)EnableWindow(owner,FALSE);
    ShowWindow(dialog.window,SW_SHOWNORMAL);
    SetActiveWindow(dialog.window);
    SetFocus(dialog.window);
    int result=0;
    bool presented=false;
    while(!dialog.closed) {
        MSG message{};
        const auto got=GetMessageW(&message,nullptr,0,0);
        if(got<=0){if(!got)PostQuitMessage(static_cast<int>(message.wParam));break;}
        if(message.hwnd==dialog.window && message.message==WM_TIMER && message.wParam==frameTimer) {
            if(!dialog.draw(frame,result))return presented?IDCANCEL:-1;
            presented=true;
        } else {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
        if(owner && !IsWindow(owner))break;
    }
    return dialog.accepted?result:IDCANCEL;
}

void UiImGuiCaptureInput(HWND window,bool recording,ShortcutCapture* keyboard) {
    auto* dialog=reinterpret_cast<Dialog*>(GetWindowLongPtrW(window,GWLP_USERDATA));
    if(!dialog)return;
    dialog->recording=recording;
    dialog->keyboardCapture=keyboard;
    dialog->gamepad.suspendNavigation();
    ImGui::GetIO().ClearInputKeys();
    ImGui::GetIO().ClearEventsQueue();
}

std::string UiUtf8(std::wstring_view text) {
    if(text.empty())return {};
    const auto length=static_cast<int>(text.size());
    const auto bytes=WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,text.data(),length,nullptr,0,nullptr,nullptr);
    if(bytes<=0)return {};
    std::string value(static_cast<std::size_t>(bytes),'\0');
    WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,text.data(),length,value.data(),bytes,nullptr,nullptr);
    return value;
}

std::wstring UiWide(std::string_view text) {
    if(text.empty())return {};
    const auto length=static_cast<int>(text.size());
    const auto count=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,text.data(),length,nullptr,0);
    if(count<=0)return {};
    std::wstring value(static_cast<std::size_t>(count),L'\0');
    MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,text.data(),length,value.data(),count);
    return value;
}

std::string UiCaption(UiText text) {
    std::wstring value=UiString(text);
    if(const auto mnemonic=value.find(L"(&");mnemonic!=std::wstring::npos &&
       value.size()>=mnemonic+4 && value[mnemonic+3]==L')')value.erase(mnemonic,4);
    value.erase(std::remove(value.begin(),value.end(),L'&'),value.end());
    return UiUtf8(value);
}

void UiImGuiHeader(UiText title,UiText subtitle,float scale) {
    ImGui::PushFont(nullptr,28*scale);
    ImGui::TextUnformatted(UiCaption(title).c_str());
    ImGui::PopFont();
    ImGui::PushStyleColor(ImGuiCol_Text,muted);
    ImGui::TextWrapped("%s",UiCaption(subtitle).c_str());
    ImGui::PopStyleColor();
    ImGui::Dummy({0,4*scale});
    ImGui::Separator();
    ImGui::Dummy({0,4*scale});
}

bool UiImGuiLanguage(HWND window,float scale) {
    const auto current=GetUiLanguage();
    const auto active=UiCaption(current==UiLanguage::Chinese?UiText::ChineseOption:UiText::EnglishOption);
    ImGui::TextColored(muted,"%s",UiCaption(UiText::LanguageLabel).c_str());
    ImGui::SetNextItemWidth((std::min)(176*scale,ImGui::GetContentRegionAvail().x));
    bool ok=true;
    if(ImGui::BeginCombo("##language",active.c_str())) {
        for(const auto choice:{UiLanguage::Chinese,UiLanguage::English}) {
            const auto option=UiCaption(choice==UiLanguage::Chinese?UiText::ChineseOption:UiText::EnglishOption);
            if(ImGui::Selectable(option.c_str(),choice==current) && choice!=current)ok=SaveUiLanguage(choice,window);
            if(choice==current)ImGui::SetItemDefaultFocus();
        }
        ImGui::EndCombo();
    }
    return ok;
}

void UiImGuiFooter(float scale,UiText confirm,UiText cancel,UiText move) {
    ImGui::Separator();
    ImGui::Dummy({0,2*scale});
    footerKey("D-PAD / LS",move,scale);
    if(confirm!=UiText::Count){ImGui::SameLine(0,15*scale);footerKey("A",confirm,scale);}
    ImGui::SameLine(0,15*scale);footerKey("B",cancel,scale);
}

bool UiImGuiPartnerRow(const std::string& text,bool selected,float scale) {
    const bool activated=ImGui::Selectable("##partner",selected,ImGuiSelectableFlags_AllowDoubleClick,{0,36*scale});
    const auto min=ImGui::GetItemRectMin(),max=ImGui::GetItemRectMax();
    auto* draw=ImGui::GetWindowDrawList();
    if(selected)draw->AddRectFilled({min.x+3*scale,min.y+7*scale},{min.x+6*scale,max.y-7*scale},ImGui::GetColorU32(gold),1.5f*scale);
    const auto font=ImGui::GetFontSize();
    const ImVec4 clip{min.x,min.y,max.x-8*scale,max.y};
    draw->AddText(nullptr,0,{min.x+14*scale,(min.y+max.y-font)/2},ImGui::GetColorU32(ink),text.c_str(),nullptr,0,&clip);
    return activated;
}

bool UiImGuiButton(UiText label,ImVec2 size,bool available,bool primary) {
    if(primary) {
        ImGui::PushStyleColor(ImGuiCol_Button,gold);
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered,ImVec4{1,0.879f,0.668f,1});
        ImGui::PushStyleColor(ImGuiCol_ButtonActive,ImVec4{0.83f,0.69f,0.435f,1});
        ImGui::PushStyleColor(ImGuiCol_Text,canvas);
        ImGui::PushStyleColor(ImGuiCol_NavCursor,ink);
    }
    const auto caption=UiCaption(label)+"###button"+std::to_string(static_cast<unsigned>(label));
    ImGui::BeginDisabled(!available);
    const bool clicked=ImGui::Button(caption.c_str(),size);
    ImGui::EndDisabled();
    if(primary)ImGui::PopStyleColor(5);
    return clicked;
}

bool UiImGuiBack(bool popupWasOpen,bool editing) {
    return !popupWasOpen && !editing && !ImGui::IsPopupOpen(nullptr,ImGuiPopupFlags_AnyPopup) &&
        (ImGui::IsKeyPressed(ImGuiKey_Escape,false)||ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight,false));
}
