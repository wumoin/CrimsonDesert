#define WIN32_LEAN_AND_MEAN
#include "PartnerManager.h"
#include "UiGamepad.h"
#include "UiImGui.h"
#include "UiLanguage.h"
#include "PartnerHotkey.h"
#include "PartnerSummon.h"
#include "PluginFeatures.h"
#include "../vendor/imgui/imgui_internal.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdio>
#include <cwctype>
#include <map>
#include <mutex>
#include <string>
#include <tuple>
#include <vector>

namespace {
constexpr WORD listId=100, preferenceId=101, automaticId=102, nameId=103;
constexpr WORD saveNameId=104, resetNameId=105, statusId=106, preferenceTextId=107, originalNameId=108;
constexpr WORD summonId=109,recallId=110,featureSettingsId=111,featureFirstId=300;
constexpr unsigned maxNameLength=30;
struct FeatureText {UiText label,description;};
constexpr FeatureText featureText[]={
    {UiText::FeatureEnabled,UiText::FeatureEnabledDetail},
    {UiText::FeatureFriendly,UiText::FeatureFriendlyDetail},
    {UiText::FeatureMarriageable,UiText::FeatureMarriageableDetail},
    {UiText::FeatureLivingTogether,UiText::FeatureLivingTogetherDetail},
    {UiText::FeatureAffinity,UiText::FeatureAffinityDetail},
    {UiText::FeatureTribe,UiText::FeatureTribeDetail},
    {UiText::FeatureMarriageCommit,UiText::FeatureMarriageCommitDetail},
    {UiText::FeatureBeautyPicker,UiText::FeatureBeautyPickerDetail},
    {UiText::FeatureSpawnAll,UiText::FeatureSpawnAllDetail}
};
static_assert(std::size(featureText)==static_cast<unsigned>(PluginFeature::Count));
using NameId=std::tuple<std::uint16_t,DWORD,std::uint16_t>;
std::map<NameId,std::wstring> names;
SRWLOCK namesLock=SRWLOCK_INIT;
MarriageCommitTarget marriage{};
PartnerNameTarget nativeNames{};
PluginLog logger=nullptr;
SavePreferredPartner savePreference=nullptr;
void(*notifySettingsChanged)()=nullptr;
std::wstring settingsPath;
volatile LONG enabled=0,preferenceEnabled=0;
std::atomic<HWND> gameWindow{nullptr},managerWindow{nullptr};
constexpr wchar_t previousProcProperty[]=L"CohabitationGateExperiment.PartnerManager.PreviousWndProc";
UINT dispatchMessage=0;
std::atomic<bool> uiReady{false};
bool keyWasDown=false;
UiGamepad managerGamepad;
std::atomic<GamepadShortcut> managerShortcut{DefaultGamepadShortcut};
std::mutex shortcutLock;
PartnerHotkey polledHotkey{};
bool hotkeyConfigValid=true;
bool shortcutConfigValid=true;
ULONGLONG lastUpdate=0;

std::wstring managerTitle(UiLanguage language=GetUiLanguage()) {
    return std::wstring(UiString(UiText::ManagerTitle,language))+L" · "+PartnerHotkeyLabel();
}
std::string hotkeyLogLabel(bool gamepad=false) {
    const auto label=gamepad?GamepadShortcutText(managerShortcut.load()):PartnerHotkeyLabel();std::string result;
    for(const auto character:label)result+=static_cast<char>(character); // 热键标签只包含 ASCII。
    return result;
}
void reloadGamepadShortcut() {
    const std::lock_guard<std::mutex> lock(shortcutLock);
    wchar_t value[128]{};
    const auto length=GetPrivateProfileStringW(L"UI",L"ManagerGamepadShortcut",DefaultGamepadShortcutText,
        value,static_cast<DWORD>(std::size(value)),settingsPath.c_str());
    GamepadShortcut parsed=DefaultGamepadShortcut;
    const bool valid=length<std::size(value)-1 && ParseGamepadShortcut(value,parsed);
    const auto previous=managerShortcut.exchange(parsed);
    if(logger && (previous!=parsed || valid!=shortcutConfigValid)) {
        const auto line=valid?std::string("PARTNER MANAGER GAMEPAD CONFIG: ManagerGamepadShortcut=")+hotkeyLogLabel(true):
            std::string("PARTNER MANAGER GAMEPAD CONFIG: invalid ManagerGamepadShortcut; using LS+RB.");
        logger(line.c_str());
    }
    shortcutConfigValid=valid;
}
bool saveGamepadShortcut(GamepadShortcut shortcut) {
    const std::lock_guard<std::mutex> lock(shortcutLock);
    if(!WritePrivateProfileStringW(L"UI",L"ManagerGamepadShortcut",GamepadShortcutText(shortcut).c_str(),settingsPath.c_str()))return false;
    managerShortcut=shortcut;
    shortcutConfigValid=true;
    return true;
}
bool saveFeature(PluginFeature feature,bool value) {
    if(!WritePluginFeature(settingsPath.c_str(),feature,value))return false;
    if(notifySettingsChanged)notifySettingsChanged();
    return true;
}

bool read(void* out,const void* at,std::size_t size) {
    SIZE_T copied=0;
    return at && ReadProcessMemory(GetCurrentProcess(),at,out,size,&copied) && copied==size;
}
template<class T> bool field(const void* at,unsigned offset,T& out) {
    return at && offset<=65536 && read(&out,static_cast<const char*>(at)+offset,sizeof(out));
}
NameId nameIdFor(std::uint16_t playable,const BeautyPartnerOption& partner) {
    return {playable,partner.key,partner.character};
}
std::wstring customName(std::uint16_t playable,const BeautyPartnerOption& partner) {
    AcquireSRWLockShared(&namesLock);
    const auto it=names.find(nameIdFor(playable,partner));
    std::wstring value=it==names.end()?L"":it->second;
    ReleaseSRWLockShared(&namesLock);
    return value;
}
bool normalizeName(std::wstring& value) {
    const auto first=value.find_first_not_of(L" \t\r\n\u3000");
    if(first==std::wstring::npos)return false;
    const auto last=value.find_last_not_of(L" \t\r\n\u3000");
    value=value.substr(first,last-first+1);
    if(value.size()>maxNameLength)return false;
    for(std::size_t i=0;i<value.size();++i) {
        const auto c=static_cast<unsigned>(value[i]);
        if(c<32 || (c>=0x7f && c<=0x9f))return false;
        if(c>=0xd800 && c<=0xdbff) {
            if(++i>=value.size() || value[i]<0xdc00 || value[i]>0xdfff)return false;
        } else if(c>=0xdc00 && c<=0xdfff)return false;
    }
    return true;
}
// 十六进制保存 UTF-16，防止 INI 对引号、分号和前后空格的解释改变用户名字。
std::wstring encodeName(const std::wstring& value) {
    constexpr wchar_t digits[]=L"0123456789ABCDEF";std::wstring encoded=L"v1:";
    for(const auto c:value)for(int shift=12;shift>=0;shift-=4)encoded+=digits[(c>>shift)&15];
    return encoded;
}
bool decodeName(const std::wstring& encoded,std::wstring& value) {
    value.clear();
    if(encoded.compare(0,3,L"v1:") || encoded.size()<=3 || (encoded.size()-3)%4 || encoded.size()>3+maxNameLength*4)return false;
    for(std::size_t i=3;i<encoded.size();i+=4) {
        unsigned c=0;
        for(unsigned j=0;j<4;++j) {
            const auto digit=encoded[i+j];unsigned n=16;
            if(digit>=L'0' && digit<=L'9')n=digit-L'0';
            else if(digit>=L'A' && digit<=L'F')n=digit-L'A'+10;
            else if(digit>=L'a' && digit<=L'f')n=digit-L'a'+10;
            if(n==16)return false;c=(c<<4)|n;
        }
        value+=static_cast<wchar_t>(c);
    }
    auto normalized=value;
    return normalizeName(normalized) && normalized==value;
}
std::wstring storedKey(std::uint16_t playable,const BeautyPartnerOption& partner) {
    return std::to_wstring(playable)+L"."+std::to_wstring(partner.key)+L"."+std::to_wstring(partner.character);
}
void loadNames() {
    std::vector<wchar_t> section(65536);
    const auto length=GetPrivateProfileSectionW(L"PartnerNames",section.data(),static_cast<DWORD>(section.size()),settingsPath.c_str());
    if(length>=section.size()-2){if(logger)logger("PARTNER NAMES REFUSED: name section exceeds limit.");return;}
    for(const wchar_t* at=section.data();*at;at+=wcslen(at)+1) {
        unsigned playable=0,character=0;unsigned long key=0;int consumed=0;
        if(swscanf_s(at,L"%u.%lu.%u=%n",&playable,&key,&character,&consumed)!=3 || consumed<=0 ||
            playable>=64 || !key || key==MAXDWORD || character>=0xffff)continue;
        std::wstring value;
        if(decodeName(at+consumed,value))names[{static_cast<std::uint16_t>(playable),key,static_cast<std::uint16_t>(character)}]=value;
    }
}
bool saveName(std::uint16_t playable,const BeautyPartnerOption& partner,const std::wstring& value) {
    if(settingsPath.empty() || playable>=64 || !partner.key || partner.key==MAXDWORD || partner.character==0xffff)return false;
    // 名字编码只包含 ASCII，可写入现有 INI，不改变其编码和中文注释。
    const auto key=storedKey(playable,partner),encoded=encodeName(value);
    if(!WritePrivateProfileStringW(L"PartnerNames",key.c_str(),value.empty()?nullptr:encoded.c_str(),settingsPath.c_str()))return false;
    AcquireSRWLockExclusive(&namesLock);
    if(value.empty())names.erase(nameIdFor(playable,partner));else names[nameIdFor(playable,partner)]=value;
    ReleaseSRWLockExclusive(&namesLock);
    if(logger) {
        char line[160];sprintf_s(line,"PARTNER NAME %s: playable=%u key=%lu character=%u; plugin name configuration saved.",
            value.empty()?"RESET":"SAVED",static_cast<unsigned>(playable),partner.key,static_cast<unsigned>(partner.character));logger(line);
    }
    return true;
}

void* clientActor(DWORD id) {
    if(!id || !nativeNames.clientWorld)return nullptr;
    void* world=nullptr;void* manager=nullptr;void* registry=nullptr;void* buckets=nullptr;void* entries=nullptr;
    DWORD count=0;
    if(!read(&world,nativeNames.clientWorld,sizeof(world)) || !field(world,nativeNames.managerOffset,manager) ||
        !field(manager,nativeNames.registryOffset,registry) || !field(registry,nativeNames.bucketCountOffset,count) ||
        !count || count>65536 || !field(registry,nativeNames.bucketsOffset,buckets) || !buckets ||
        !field(registry,nativeNames.entriesOffset,entries) || !entries)return nullptr;
    const auto bucket=static_cast<const BYTE*>(buckets)+(id%count)*256ull;
    DWORD items=0;if(!field(bucket,0,items) || items>31)return nullptr;
    for(DWORD i=0;i<items;++i) {
        DWORD key=0,index=0;
        if(!field(bucket,8+i*8,key) || !field(bucket,12+i*8,index))return nullptr;
        if(key!=id)continue;
        void* entry=nullptr;void* actor=nullptr;DWORD actual=0;
        if(index>1000000 || !read(&entry,static_cast<const BYTE*>(entries)+index*8ull,8) ||
            !field(entry,4,actual) || actual!=id || !field(entry,8,actor) ||
            !field(actor,marriage.runtime.actorIdOffset,actual) || actual!=id)return nullptr;
        return actor;
    }
    return nullptr;
}
bool nameField(void* actor,const BeautyPartnerOption& partner,void*& status) {
    void* components=nullptr;void* save=nullptr;DWORD key=0;std::uint16_t character=0xffff;
    return field(actor,marriage.npcKeyOffsets[0],components) && field(components,nativeNames.statusOffset,status) &&
        field(status,0x30,character) && character==partner.character &&
        field(status,marriage.npcKeyOffsets[2],save) && field(save,marriage.npcKeyOffsets[3],key) && key==partner.key;
}
struct AppliedName {
    void* actor=nullptr;void* status=nullptr;
    std::uint16_t playable=0xffff;
    BeautyPartnerOption partner;
    std::wstring original,value;
};
std::vector<AppliedName> appliedNames;
bool readNativeName(void* status,std::wstring& value) {
    void* string=nullptr;const wchar_t* text=nullptr;DWORD length=0;
    if(!field(status,nativeNames.nameOffset,string) || !field(string,0,text) || !text || !field(string,8,length))return false;
    // 原生字符串以 MAXDWORD 表示长度尚未缓存，并非无效名字。
    // 普通 NPC 的默认名字经常使用这种格式，逐个字符读取到终止符并限制长度。
    if(length==MAXDWORD) {
        std::wstring observed;
        for(unsigned i=0;i<=256;++i) {
            wchar_t character=0;
            if(!read(&character,text+i,sizeof(character)))return false;
            if(!character){value=std::move(observed);return true;}
            if(i==256)return false;
            observed+=character;
        }
        return false;
    }
    if(length>256)return false;
    std::vector<wchar_t> buffer(static_cast<std::size_t>(length)+1);
    if(!read(buffer.data(),text,buffer.size()*sizeof(wchar_t)) || buffer.back())return false;
    value.assign(buffer.data(),length);return true;
}
bool assignName(void* status,const std::wstring& value) {
    // 仅操作客户端实例的原生显示名；游戏字符串的分配和引用计数仍由原函数负责。
    nativeNames.assign(static_cast<BYTE*>(status)+nativeNames.nameOffset,value.c_str());
    std::wstring current;return readNativeName(status,current) && current==value;
}
void logAppliedName(const char* action,const AppliedName& item) {
    if(!logger)return;
    char line[192];sprintf_s(line,"PARTNER NAME %s: playable=%u key=%lu character=%u actor=0x%08lx; native client name verified.",
        action,static_cast<unsigned>(item.playable),item.partner.key,static_cast<unsigned>(item.partner.character),item.partner.actorId);
    logger(line);
}
void applyNames() {
    if(!nativeNames.assign)return;
    PartnerUiContext context{};std::vector<BeautyPartnerOption> partners;
    const bool contextValid=ReadPartnerUiContext(context) && ReadBeautyPartners(context.component,context.playable,partners);
    const bool apply=InterlockedCompareExchange(&enabled,0,0)!=0 && contextValid;
    for(auto it=appliedNames.begin();it!=appliedNames.end();) {
        void* status=nullptr;
        if(clientActor(it->partner.actorId)!=it->actor || !nameField(it->actor,it->partner,status) || status!=it->status) {
            it=appliedNames.erase(it);continue;
        }
        const auto found=std::find_if(partners.begin(),partners.end(),[&](const auto& partner) {
            return partner.key==it->partner.key && partner.character==it->partner.character && partner.actorId==it->partner.actorId;
        });
        const auto desired=apply && context.playable==it->playable && found!=partners.end()?customName(context.playable,*found):L"";
        std::wstring current;
        if(!readNativeName(status,current)){++it;continue;}
        if(desired.empty()) {
            // 原版已更新名字时保留其新值；只还原本插件最后一次写入的值。
            if(current==it->value) {
                if(!assignName(status,it->original)){++it;continue;}
                logAppliedName("RESTORED",*it);
            }
            it=appliedNames.erase(it);continue;
        }
        if(current!=desired) {
            if(!assignName(status,desired)){++it;continue;}
            logAppliedName("APPLIED",*it);
        }
        it->value=desired;++it;
    }
    if(!apply)return;
    for(const auto& partner:partners) {
        const auto value=customName(context.playable,partner);
        if(value.empty() || !partner.actorId)continue;
        void* actor=clientActor(partner.actorId);void* status=nullptr;
        if(!actor || !nameField(actor,partner,status))continue;
        if(std::any_of(appliedNames.begin(),appliedNames.end(),[&](const auto& item){return item.status==status;}))continue;
        AppliedName item{actor,status,context.playable,partner,L"",value};
        if(!readNativeName(status,item.original))continue;
        if(assignName(status,value)){logAppliedName("APPLIED",item);appliedNames.push_back(std::move(item));}
    }
}

void word(std::vector<BYTE>& out,WORD v){out.push_back(static_cast<BYTE>(v));out.push_back(static_cast<BYTE>(v>>8));}
void dword(std::vector<BYTE>& out,DWORD v){word(out,static_cast<WORD>(v));word(out,static_cast<WORD>(v>>16));}
void text(std::vector<BYTE>& out,const wchar_t* v){do{word(out,static_cast<WORD>(*v));}while(*v++);}
void control(std::vector<BYTE>& out,DWORD style,short x,short y,short w,short h,WORD id,WORD type,const wchar_t* title) {
    while(out.size()%4)out.push_back(0);
    dword(out,style|WS_CHILD|WS_VISIBLE);dword(out,0);word(out,x);word(out,y);word(out,w);word(out,h);word(out,id);
    word(out,0xffff);word(out,type);text(out,title);word(out,0);
}
std::vector<BYTE> dialogLayout() {
    std::vector<BYTE> layout;
    dword(layout,WS_POPUP|WS_CAPTION|WS_SYSMENU|DS_MODALFRAME|DS_SETFONT);dword(layout,0);word(layout,17);
    word(layout,0);word(layout,0);word(layout,360);word(layout,371);word(layout,0);word(layout,0);text(layout,managerTitle().c_str());
    word(layout,10);text(layout,L"Microsoft YaHei UI");
    control(layout,0,152,10,90,14,UiLanguageLabelId,0x82,UiString(UiText::LanguageLabel));
    control(layout,WS_TABSTOP|WS_VSCROLL|CBS_DROPDOWNLIST,244,7,104,80,UiLanguageComboId,0x85,L"");
    control(layout,0,12,34,336,14,200,0x82,UiString(UiText::ManagerHelp));
    control(layout,WS_BORDER|WS_VSCROLL|WS_TABSTOP|LBS_NOTIFY|LBS_NOINTEGRALHEIGHT,12,53,336,105,listId,0x83,L"");
    control(layout,0,12,166,336,24,preferenceTextId,0x82,L"");
    control(layout,WS_TABSTOP,12,193,104,22,preferenceId,0x80,UiString(UiText::SetPreferred));
    control(layout,WS_TABSTOP,126,193,104,22,automaticId,0x80,UiString(UiText::Automatic));
    control(layout,WS_TABSTOP,12,225,104,22,summonId,0x80,UiString(UiText::SummonSelected));
    control(layout,WS_TABSTOP,126,225,104,22,recallId,0x80,UiString(UiText::RecallSelected));
    control(layout,0,12,257,336,14,originalNameId,0x82,L"");
    control(layout,0,12,278,42,14,201,0x82,UiString(UiText::NameLabel));
    control(layout,WS_BORDER|WS_TABSTOP|ES_AUTOHSCROLL,56,275,292,20,nameId,0x81,L"");
    control(layout,WS_TABSTOP|BS_DEFPUSHBUTTON,12,302,104,22,saveNameId,0x80,UiString(UiText::SaveName));
    control(layout,WS_TABSTOP,126,302,104,22,resetNameId,0x80,UiString(UiText::ResetName));
    control(layout,0,12,333,144,28,statusId,0x82,UiString(UiText::StatusDefault));
    control(layout,WS_TABSTOP,162,336,107,22,featureSettingsId,0x80,UiString(UiText::FeatureSettings));
    control(layout,WS_TABSTOP,278,336,70,22,IDCANCEL,0x80,UiString(UiText::Close));
    return layout;
}

void showWindowsFeatureSettings(HWND owner) {
    static constexpr WORD descriptionId=featureFirstId-1;
    static constexpr WORD friendlyWarningId=featureFirstId-2;
    std::vector<BYTE> layout;
    dword(layout,WS_POPUP|WS_CAPTION|WS_SYSMENU|DS_MODALFRAME|DS_SETFONT);dword(layout,0);
    word(layout,static_cast<WORD>(std::size(featureText)+4));
    word(layout,0);word(layout,0);word(layout,308);word(layout,290);word(layout,0);word(layout,0);
    text(layout,UiString(UiText::FeatureSettings));word(layout,10);text(layout,L"Microsoft YaHei UI");
    constexpr auto friendly=static_cast<WORD>(PluginFeature::Friendly);
    for(WORD index=0;index<std::size(featureText);++index) {
        const auto y=static_cast<short>(10+index*19+(index>friendly?24:0));
        control(layout,WS_TABSTOP|BS_AUTOCHECKBOX,14,y,280,16,
            static_cast<WORD>(featureFirstId+index),0x80,UiString(featureText[index].label));
        if(index==friendly)control(layout,0,26,static_cast<short>(y+16),268,22,
            friendlyWarningId,0x82,UiString(UiText::FeatureFriendlyWarning));
    }
    control(layout,0,14,207,280,42,descriptionId,0x82,UiString(featureText[0].description));
    control(layout,0,14,256,201,30,statusId,0x82,UiString(UiText::FeatureHelp));
    control(layout,WS_TABSTOP,219,256,75,21,IDCANCEL,0x80,UiString(UiText::Close));
    struct FeatureDialogInput {
        UiGamepad gamepad;
        int shown=featureFirstId,focused=0;
        POINT cursor{};
    } input;
    DialogBoxIndirectParamW(GetModuleHandleW(nullptr),reinterpret_cast<const DLGTEMPLATE*>(layout.data()),owner,
        [](HWND window,UINT message,WPARAM wp,LPARAM lp)->INT_PTR {
            if(message==WM_INITDIALOG) {
                SetWindowLongPtrW(window,DWLP_USER,lp);
                for(WORD index=0;index<std::size(featureText);++index)
                    CheckDlgButton(window,featureFirstId+index,ReadPluginFeature(settingsPath.c_str(),static_cast<PluginFeature>(index))?BST_CHECKED:BST_UNCHECKED);
                SetTimer(window,UiGamepadTimer,UiGamepadInterval,nullptr);
                CenterUiDialog(window,GetParent(window));
                return TRUE;
            }
            if(message==WM_TIMER && wp==UiGamepadTimer) {
                auto* input=reinterpret_cast<FeatureDialogInput*>(GetWindowLongPtrW(window,DWLP_USER));
                PollDialogGamepad(window,input->gamepad,0,0);
                if(GetForegroundWindow()!=window)return TRUE;
                const int focused=GetDlgCtrlID(GetFocus());
                int candidate=focused!=input->focused?focused:input->shown;
                input->focused=focused;
                POINT cursor{};
                if(GetCursorPos(&cursor) && (cursor.x!=input->cursor.x || cursor.y!=input->cursor.y)) {
                    input->cursor=cursor;
                    ScreenToClient(window,&cursor);
                    const int hovered=GetDlgCtrlID(ChildWindowFromPointEx(window,cursor,CWP_SKIPINVISIBLE|CWP_SKIPDISABLED));
                    if(hovered>=featureFirstId && hovered<featureFirstId+static_cast<int>(std::size(featureText)))candidate=hovered;
                }
                if(candidate>=featureFirstId && candidate<featureFirstId+static_cast<int>(std::size(featureText)) && candidate!=input->shown) {
                    SetDlgItemTextW(window,descriptionId,UiString(featureText[candidate-featureFirstId].description));
                    input->shown=candidate;
                }
                return TRUE;
            }
            if(message==WM_CLOSE || (message==WM_COMMAND && LOWORD(wp)==IDCANCEL)){EndDialog(window,IDCANCEL);return TRUE;}
            if(message!=WM_COMMAND || HIWORD(wp)!=BN_CLICKED)return FALSE;
            const WORD id=LOWORD(wp);
            if(id<featureFirstId || id>=featureFirstId+std::size(featureText))return FALSE;
            const auto feature=static_cast<PluginFeature>(id-featureFirstId);
            const bool checked=IsDlgButtonChecked(window,id)==BST_CHECKED;
            const bool saved=saveFeature(feature,checked);
            if(!saved)CheckDlgButton(window,id,checked?BST_UNCHECKED:BST_CHECKED);
            SetDlgItemTextW(window,statusId,UiString(saved?UiText::FeatureHelp:UiText::ConfigSaveFailed));
            return TRUE;
        },reinterpret_cast<LPARAM>(&input));
}
struct ManagerDialog {
    PartnerUiContext context;
    std::vector<BeautyPartnerOption> partners;
    int selected=-1;
    DWORD preferred=0;
    bool stale=false;
    UiText status=UiText::StatusDefault;
    UiGamepad gamepad{};
};
void setStatus(HWND window,UiText message) {
    if(auto* data=reinterpret_cast<ManagerDialog*>(GetWindowLongPtrW(window,DWLP_USER)))data->status=message;
    SetDlgItemTextW(window,statusId,UiString(message));
}
void updatePreference(HWND window,ManagerDialog& data) {
    const auto label=data.preferred?UiString(UiText::PreferredIdPrefix)+std::to_wstring(data.preferred):std::wstring(UiString(UiText::PreferredAutomatic));
    SetDlgItemTextW(window,preferenceTextId,label.c_str());
}
void fillList(HWND window,ManagerDialog& data) {
    const auto top=SendDlgItemMessageW(window,listId,LB_GETTOPINDEX,0,0);
    SendDlgItemMessageW(window,listId,WM_SETREDRAW,FALSE,0);
    SendDlgItemMessageW(window,listId,LB_RESETCONTENT,0,0);
    for(unsigned i=0;i<data.partners.size();++i) {
        const auto& partner=data.partners[i];
        auto label=PartnerDisplayName(data.context.playable,partner,i)+L"  ["+std::to_wstring(partner.key)+L"]";
        if(partner.key==data.preferred)label+=UiString(UiText::PreferredMark);
        SendDlgItemMessageW(window,listId,LB_ADDSTRING,0,reinterpret_cast<LPARAM>(label.c_str()));
    }
    SendDlgItemMessageW(window,listId,LB_SETCURSEL,data.selected,0);
    SendDlgItemMessageW(window,listId,LB_SETTOPINDEX,top==LB_ERR?0:top,0);
    SendDlgItemMessageW(window,listId,WM_SETREDRAW,TRUE,0);InvalidateRect(GetDlgItem(window,listId),nullptr,TRUE);
    updatePreference(window,data);
}
void updateOriginalName(HWND window,const ManagerDialog& data) {
    if(data.selected<0){SetDlgItemTextW(window,originalNameId,UiString(UiText::EmptyPartners));return;}
    const auto& partner=data.partners[static_cast<std::size_t>(data.selected)];
    const auto original=ReadPartnerOriginalName(partner,static_cast<unsigned>(data.selected));
    SetDlgItemTextW(window,originalNameId,(UiString(UiText::OriginalNamePrefix)+original).c_str());
}
void refreshManagerLanguage(HWND window,ManagerDialog& data) {
    SetWindowTextW(window,managerTitle().c_str());
    struct Label{WORD id;UiText text;};
    for(const auto& label:{Label{UiLanguageLabelId,UiText::LanguageLabel},{200,UiText::ManagerHelp},
        {preferenceId,UiText::SetPreferred},{automaticId,UiText::Automatic},{201,UiText::NameLabel},
        {saveNameId,UiText::SaveName},{resetNameId,UiText::ResetName},{summonId,UiText::SummonSelected},{recallId,UiText::RecallSelected},{IDCANCEL,UiText::Close}})
        SetDlgItemTextW(window,label.id,UiString(label.text));
    RefreshUiLanguageSelector(window);fillList(window,data);updateOriginalName(window,data);
    SetDlgItemTextW(window,statusId,UiString(data.status));
    // 不调用 updateSelection：语言切换不重填名字框，保留未保存输入和编辑选区。
}
void updatePartnerActionState(HWND window,const ManagerDialog& data) {
    const bool valid=data.selected>=0 && !data.stale && InterlockedCompareExchange(&enabled,0,0);
    const bool available=valid && !IsPartnerSummonBusy();
    EnableWindow(GetDlgItem(window,summonId),available && IsPartnerSummonReady());
    EnableWindow(GetDlgItem(window,recallId),available && IsPartnerRecallReady());
}
void updateSelection(HWND window,ManagerDialog& data,bool updateName=true) {
    const auto selected=SendDlgItemMessageW(window,listId,LB_GETCURSEL,0,0);
    data.selected=selected>=0 && static_cast<std::size_t>(selected)<data.partners.size()?static_cast<int>(selected):-1;
    const bool valid=data.selected>=0 && !data.stale && InterlockedCompareExchange(&enabled,0,0);
    EnableWindow(GetDlgItem(window,preferenceId),valid && InterlockedCompareExchange(&preferenceEnabled,0,0));
    EnableWindow(GetDlgItem(window,automaticId),!data.stale && InterlockedCompareExchange(&enabled,0,0) && InterlockedCompareExchange(&preferenceEnabled,0,0));
    for(const auto id:{nameId,saveNameId,resetNameId})EnableWindow(GetDlgItem(window,id),valid && nativeNames.assign);
    updatePartnerActionState(window,data);
    if(!updateName)return;
    updateOriginalName(window,data);
    if(data.selected<0){SetDlgItemTextW(window,nameId,L"");return;}
    const auto& partner=data.partners[static_cast<std::size_t>(data.selected)];
    const auto original=ReadPartnerOriginalName(partner,static_cast<unsigned>(data.selected));
    const auto value=customName(data.context.playable,partner);
    SetDlgItemTextW(window,nameId,(value.empty()?original:value).c_str());
}
bool verifyContext(ManagerDialog& data) {
    if(data.stale)return false;
    PartnerUiContext current{};std::vector<BeautyPartnerOption> partners;
    if(!ReadPartnerUiContext(current) || current.actor!=data.context.actor ||
        current.component!=data.context.component || current.playable!=data.context.playable ||
        !ReadBeautyPartners(current.component,current.playable,partners) || partners.size()!=data.partners.size() ||
        !std::equal(partners.begin(),partners.end(),data.partners.begin(),[](const auto& a,const auto& b){return a.key==b.key && a.character==b.character;})) {
        data.stale=true;data.status=UiText::ContextChanged;return false;
    }
    return true;
}
bool verifyContext(HWND window,ManagerDialog& data) {
    if(verifyContext(data))return true;
    updateSelection(window,data);setStatus(window,data.status);return false;
}

WORD applyManagerAction(ManagerDialog& data,WORD id,std::wstring value={}) {
    if(!verifyContext(data))return 0;
    if(!InterlockedCompareExchange(&enabled,0,0)){data.status=UiText::FeatureDisabledNotice;return 0;}
    if(id==summonId || id==recallId) {
        if(data.selected<0)return 0;
        if(!(id==summonId?IsPartnerSummonReady():IsPartnerRecallReady())){data.status=UiText::SummonUnavailable;return 0;}
        if(IsPartnerSummonBusy()){data.status=UiText::SummonBusy;return 0;}
        return id;
    }
    if(id==preferenceId || id==automaticId) {
        if(!InterlockedCompareExchange(&preferenceEnabled,0,0)){data.status=UiText::PreferenceNeedsCommit;return 0;}
        if(id==preferenceId && data.selected<0)return 0;
        const DWORD key=id==automaticId?0:data.partners[static_cast<std::size_t>(data.selected)].key;
        if(!savePreference || !savePreference(key)){data.status=UiText::ConfigSaveFailed;return 0;}
        data.preferred=key;
        data.status=key?UiText::PreferredSaved:UiText::AutomaticSaved;
        return 0;
    }
    if(data.selected<0 || !nativeNames.assign)return 0;
    const auto& partner=data.partners[static_cast<std::size_t>(data.selected)];
    if(id==saveNameId && !normalizeName(value)){data.status=UiText::InvalidName;return 0;}
    if(id==resetNameId)value.clear();
    if(!saveName(data.context.playable,partner,value)){data.status=UiText::ConfigSaveFailed;return 0;}
    applyNames();
    data.status=id==resetNameId?UiText::NameReset:UiText::NameSaved;
    return 0;
}

INT_PTR CALLBACK managerDialog(HWND window,UINT message,WPARAM wp,LPARAM lp) {
    auto* data=reinterpret_cast<ManagerDialog*>(GetWindowLongPtrW(window,DWLP_USER));
    if(message==WM_INITDIALOG) {
        data=reinterpret_cast<ManagerDialog*>(lp);SetWindowLongPtrW(window,DWLP_USER,lp);managerWindow=window;
        InitializeUiLanguageSelector(window);RegisterUiLanguageWindow(window);
        SendDlgItemMessageW(window,nameId,EM_SETLIMITTEXT,maxNameLength,0);
        refreshManagerLanguage(window,*data);updateSelection(window,*data);SetTimer(window,1,1000,nullptr);
        SetTimer(window,UiGamepadTimer,UiGamepadInterval,nullptr);
        CenterUiDialog(window,gameWindow);
        if(data->stale)setStatus(window,data->status);
        else if(!InterlockedCompareExchange(&enabled,0,0))setStatus(window,UiText::FeatureDisabledNotice);
        else if(!nativeNames.assign)setStatus(window,UiText::NamesUnavailable);
        else if(!InterlockedCompareExchange(&preferenceEnabled,0,0))setStatus(window,UiText::PreferenceDisabled);
        SetFocus(GetDlgItem(window,listId));return FALSE;
    }
    if(message==WM_DESTROY){UnregisterUiLanguageWindow(window);KillTimer(window,1);KillTimer(window,UiGamepadTimer);managerWindow=nullptr;return TRUE;}
    if(message==WM_CLOSE){EndDialog(window,IDCANCEL);return TRUE;}
    if(!data)return FALSE;
    if(message==WM_ACTIVATE && LOWORD(wp)==WA_INACTIVE)data->gamepad.reset();
    if(message==dispatchMessage && wp==2){SetWindowTextW(window,managerTitle().c_str());return TRUE;}
    if(message==UiLanguageChangedMessage()){refreshManagerLanguage(window,*data);return TRUE;}
    if(message==WM_TIMER && wp==1) {
        if(verifyContext(window,*data)) {
            updateSelection(window,*data,false);
            if(!InterlockedCompareExchange(&enabled,0,0))setStatus(window,UiText::FeatureDisabledNotice);
            else if(data->status==UiText::FeatureDisabledNotice)setStatus(window,UiText::StatusDefault);
        }
        return TRUE;
    }
    if(message==WM_TIMER && wp==UiGamepadTimer){PollDialogGamepad(window,data->gamepad,listId,0);return TRUE;}
    if(message!=WM_COMMAND)return FALSE;
    const auto id=LOWORD(wp);
    if(IsUiLanguageCommand(wp)) {
        if(ApplyUiLanguageSelection(window))refreshManagerLanguage(window,*data);
        else setStatus(window,UiText::LanguageSaveFailed);
        return TRUE;
    }
    if(id==IDCANCEL){EndDialog(window,IDCANCEL);return TRUE;}
    if(id==featureSettingsId) {
        showWindowsFeatureSettings(window);
        updateSelection(window,*data,false);
        setStatus(window,InterlockedCompareExchange(&enabled,0,0)?UiText::StatusDefault:UiText::FeatureDisabledNotice);
        return TRUE;
    }
    if(id==listId && HIWORD(wp)==LBN_SELCHANGE){updateSelection(window,*data);return TRUE;}
    // Enter 只在“保存名字”按钮或名字框上保存；列表中的 Enter 不会意外改名。
    if(id!=preferenceId && id!=automaticId && id!=saveNameId && id!=resetNameId && id!=summonId && id!=recallId)return FALSE;
    if(id==saveNameId && HIWORD(wp)==0 &&
        (GetFocus()==GetDlgItem(window,listId) || GetFocus()==GetDlgItem(window,UiLanguageComboId)))return TRUE;
    wchar_t buffer[maxNameLength+1]{};
    if(id==saveNameId)GetDlgItemTextW(window,nameId,buffer,static_cast<int>(std::size(buffer)));
    if(const auto result=applyManagerAction(*data,id,buffer)){EndDialog(window,result);return TRUE;}
    if(data->stale)updateSelection(window,*data);
    else if(data->status==UiText::PreferredSaved || data->status==UiText::AutomaticSaved)fillList(window,*data);
    else if(data->status==UiText::NameSaved || data->status==UiText::NameReset){fillList(window,*data);updateSelection(window,*data);}
    else if(id==saveNameId && data->status==UiText::InvalidName) {
        SetFocus(GetDlgItem(window,nameId));SendDlgItemMessageW(window,nameId,EM_SETSEL,0,-1);
    }
    setStatus(window,data->status);return TRUE;
}
bool dispatchManagerPartnerAction(const ManagerDialog& data,bool spawn) {
    return !data.stale && InterlockedCompareExchange(&enabled,0,0) && data.selected>=0 &&
        static_cast<std::size_t>(data.selected)<data.partners.size() && (spawn?IsPartnerSummonReady():IsPartnerRecallReady()) && !IsPartnerSummonBusy() &&
        RequestPartnerSummon(data.context,data.partners[static_cast<std::size_t>(data.selected)],spawn);
}

enum class ShortcutDevice {None,Keyboard,Gamepad};
void focusCurrentItem() {
    // Explicit section changes take precedence over the focus result collected during this frame.
    ImGui::NavMoveRequestCancel();
    ImGui::GetCurrentContext()->NavInitResult.ID=0;
    ImGui::SetFocusID(ImGui::GetItemID(),ImGui::GetCurrentWindow());
    ImGui::SetNavCursorVisible(true);
}

struct ShortcutEditor {
    ShortcutDevice device=ShortcutDevice::None;
    ShortcutCapture capture;
    UiGamepad gamepad;
    bool recording=false,connected=true,saveFailed=false;
    ULONGLONG bindBackAt=0;

    void resetCapture() {
        capture.reset();
        bindBackAt=0;
    }

    void start(HWND window) {
        resetCapture();gamepad.reset();recording=true;connected=true;saveFailed=false;
        UiImGuiCaptureInput(window,true,device==ShortcutDevice::Keyboard?&capture:nullptr);
    }
    void stop(HWND window) {
        recording=false;
        UiImGuiCaptureInput(window,false);
    }

    bool sampleGamepad(ShortcutSample current,ULONGLONG now) {
        if(!capture.waiting()) {
            if(!capture.started() && current.binding==XINPUT_GAMEPAD_B)bindBackAt=now+600;
            if(current.held && current.binding!=XINPUT_GAMEPAD_B)bindBackAt=0;
            if(!current.held && bindBackAt && now<bindBackAt)return false;
        }
        capture.sample(current);
        return true;
    }
};

UiText shortcutTitle(ShortcutDevice device) {
    return device==ShortcutDevice::Keyboard?UiText::KeyboardShortcutTitle:UiText::ShortcutTitle;
}

void drawShortcutEditor(HWND window,ShortcutEditor& editor,float scale) {
    if(editor.device==ShortcutDevice::None)return;
    const bool keyboard=editor.device==ShortcutDevice::Keyboard;
    const auto title=UiCaption(shortcutTitle(editor.device))+"###shortcut-editor";
    if(!ImGui::BeginPopupModal(title.c_str(),nullptr,ImGuiWindowFlags_AlwaysAutoResize)) {
        if(editor.recording)editor.stop(window);
        editor.device=ShortcutDevice::None;
        return;
    }
    const bool wasRecording=editor.recording;
    bool close=false;
    if(editor.recording) {
        if(GetForegroundWindow()==window) {
            if(keyboard)editor.capture.sample(ReadPartnerHotkeySample());
            else {
                ShortcutSample current{};
                bool controllerChanged=false;
                editor.connected=editor.gamepad.shortcutSample(current,controllerChanged);
                if(controllerChanged)editor.resetCapture();
                if(editor.connected)close=!editor.sampleGamepad(current,GetTickCount64());
            }
        } else {
            editor.resetCapture();
            editor.gamepad.reset();
        }
        if(editor.capture.ready())editor.stop(window);
    }
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX()+352*scale);
    if(editor.recording) {
        const auto hint=!editor.connected?UiText::ShortcutDisconnected:editor.capture.waiting()?UiText::ShortcutWaitRelease:UiText::ShortcutHelp;
        ImGui::TextUnformatted(UiCaption(hint).c_str());
        if(!keyboard)ImGui::TextUnformatted(UiCaption(UiText::ShortcutPadCancel).c_str());
    } else if(editor.capture.binding()) {
        const auto label=keyboard?PartnerHotkeyLabel(DecodePartnerHotkey(editor.capture.binding())):GamepadShortcutText(editor.capture.binding());
        ImGui::TextUnformatted(UiUtf8(label).c_str());
        ImGui::TextUnformatted(UiCaption(UiText::ShortcutDetected).c_str());
    } else if(editor.capture.ready())ImGui::TextUnformatted(UiCaption(UiText::ShortcutInvalid).c_str());
    else {
        const auto shortcut=managerShortcut.load();
        const auto binding=keyboard?UiUtf8(PartnerHotkeyLabel()):
            shortcut?UiUtf8(GamepadShortcutText(shortcut)):UiCaption(UiText::ShortcutOff);
        ImGui::TextUnformatted(binding.c_str());
    }
    ImGui::PopTextWrapPos();

    if(!editor.recording) {
        if(editor.capture.ready()) {
            if(UiImGuiButton(UiText::Confirm,{106*scale,36*scale},editor.capture.binding()!=0,true)) {
                close=keyboard?SavePartnerHotkey(settingsPath.c_str(),DecodePartnerHotkey(editor.capture.binding())):
                    saveGamepadShortcut(editor.capture.binding());
                editor.saveFailed=!close;
            }
            if(wasRecording && editor.capture.binding())focusCurrentItem();
            ImGui::SameLine();
        }
        if(UiImGuiButton(editor.capture.ready()?UiText::ShortcutRetry:UiText::ShortcutRecord,{114*scale,36*scale}))
            editor.start(window);
        else if(wasRecording && !editor.capture.binding())focusCurrentItem();
        ImGui::SetItemDefaultFocus();
        ImGui::SameLine();
    }
    close|=UiImGuiButton(UiText::Cancel,{94*scale,36*scale});
    if(!keyboard && !editor.recording) {
        ImGui::SameLine();
        if(UiImGuiButton(UiText::ShortcutDisable,{94*scale,36*scale})) {
            close=saveGamepadShortcut(0);editor.saveFailed=!close;
        }
    }
    const bool escape=ImGui::IsKeyPressed(ImGuiKey_Escape,false);
    const bool back=ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight,false);
    close|=wasRecording?(keyboard?back:escape):(escape||back);
    if(editor.saveFailed)ImGui::TextWrapped("%s",UiCaption(UiText::ConfigSaveFailed).c_str());
    if(close) {
        if(editor.recording)editor.stop(window);
        ImGui::CloseCurrentPopup();
        editor.device=ShortcutDevice::None;
    }
    ImGui::EndPopup();
}

void drawFeatureSettings(std::array<bool,static_cast<unsigned>(PluginFeature::Count)>& values,
    unsigned& viewedFeature,bool& saveFailed,float scale) {
    const auto title=UiCaption(UiText::FeatureSettings)+"###feature-settings";
    ImGui::SetNextWindowSize({512*scale,0});
    if(!ImGui::BeginPopupModal(title.c_str(),nullptr,ImGuiWindowFlags_AlwaysAutoResize))return;
    ImGui::TextWrapped("%s",UiCaption(UiText::FeatureHelp).c_str());
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding,{10*scale,5*scale});
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing,{10*scale,5*scale});
    for(unsigned index=0;index<values.size();++index) {
        const bool friendly=index==static_cast<unsigned>(PluginFeature::Friendly);
        if(friendly)ImGui::SeparatorText(UiCaption(UiText::FeatureConditions).c_str());
        if(index==static_cast<unsigned>(PluginFeature::MarriageCommit))ImGui::SeparatorText(UiCaption(UiText::FeatureRelationships).c_str());
        auto& checked=values[index];
        const auto caption=UiCaption(featureText[index].label)+"###feature"+std::to_string(index);
        if(ImGui::Checkbox(caption.c_str(),&checked)) {
            viewedFeature=index;
            saveFailed=!saveFeature(static_cast<PluginFeature>(index),checked);
            if(saveFailed)checked=!checked;
        }
        // ImGui resolves hover to the focused item during keyboard/gamepad navigation.
        if(ImGui::IsItemHovered())viewedFeature=index;
        if(index==0)ImGui::SetItemDefaultFocus();
        if(friendly) {
            ImGui::SameLine();
            ImGui::PushStyleColor(ImGuiCol_Text,ImVec4{0.96f,0.74f,0.45f,1.0f});
            ImGui::TextWrapped("%s",UiCaption(UiText::FeatureFriendlyWarning).c_str());
            ImGui::PopStyleColor();
        }
    }
    ImGui::PopStyleVar(2);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,{12*scale,8*scale});
    if(ImGui::BeginChild("##feature-description",{0,99*scale},ImGuiChildFlags_Borders,
        ImGuiWindowFlags_NoNav|ImGuiWindowFlags_NoScrollbar|ImGuiWindowFlags_NoScrollWithMouse)) {
        ImGui::TextDisabled("%s",UiCaption(UiText::FeatureDescription).c_str());
        ImGui::TextWrapped("%s",UiCaption(featureText[viewedFeature].description).c_str());
    }
    ImGui::EndChild();
    ImGui::PopStyleVar();
    if(saveFailed)ImGui::TextWrapped("%s",UiCaption(UiText::ConfigSaveFailed).c_str());
    ImGui::Separator();
    if(UiImGuiButton(UiText::Close,{120*scale,36*scale}) || ImGui::IsKeyPressed(ImGuiKey_Escape,false) ||
       ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight,false))ImGui::CloseCurrentPopup();
    ImGui::SameLine();
    ImGui::TextDisabled("%s",UiCaption(UiText::PadToggleSetting).c_str());
    ImGui::EndPopup();
}

INT_PTR showManagerImGui(HWND owner,ManagerDialog& data,decltype(&ShowImGuiDialog) show=ShowImGuiDialog) {
    auto title=managerTitle();
    auto language=GetUiLanguage();
    std::vector<std::string> rows;
    std::string originalName;
    std::array<char,maxNameLength*3+1> nameDraft{};
    ShortcutEditor shortcutEditor;
    std::array<bool,static_cast<unsigned>(PluginFeature::Count)> featureValues{};
    unsigned viewedFeature=0;
    bool first=true,editing=false,popupOpen=false,featureSaveFailed=false;
    ImGuiWindow* rowsWindow=nullptr;
    bool closeFocused=false;
    ULONGLONG nextCheck=0;
    const auto refreshRows=[&] {
        rows.clear();
        for(unsigned index=0;index<data.partners.size();++index) {
            const auto& partner=data.partners[index];
            auto text=PartnerDisplayName(data.context.playable,partner,index)+L"  ["+std::to_wstring(partner.key)+L"]";
            if(partner.key==data.preferred)text+=UiString(UiText::PreferredMark);
            rows.push_back(UiUtf8(text));
        }
    };
    const auto refreshName=[&](bool updateDraft) {
        if(data.selected<0)return;
        const auto index=static_cast<unsigned>(data.selected);
        const auto& partner=data.partners[index];
        const auto native=ReadPartnerOriginalName(partner,index);
        originalName=UiUtf8(std::wstring(UiString(UiText::OriginalNamePrefix))+native);
        if(updateDraft) {
            const auto custom=customName(data.context.playable,partner);
            const auto value=UiUtf8(custom.empty()?native:custom);
            strncpy_s(nameDraft.data(),nameDraft.size(),value.c_str(),_TRUNCATE);
        }
    };
    refreshRows();refreshName(true);
    if(!data.stale && !nativeNames.assign)data.status=UiText::NamesUnavailable;
    else if(!data.stale && !InterlockedCompareExchange(&preferenceEnabled,0,0))data.status=UiText::PreferenceDisabled;

    const auto result=show(owner,title.c_str(),838,638,[&](HWND window,float scale) {
        managerWindow=window;
        if(const auto current=managerTitle();current!=title){title=current;SetWindowTextW(window,title.c_str());}
        if(language!=GetUiLanguage()){language=GetUiLanguage();refreshRows();refreshName(false);}
        const auto now=GetTickCount64();
        if(now>=nextCheck){verifyContext(data);nextCheck=now+1000;}
        const auto& nav=*ImGui::GetCurrentContext();
        const bool inList=rowsWindow && nav.NavWindow==rowsWindow;
        const bool gamepadBack=ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight,false);
        const bool inNameEditor=editing && nav.ActiveId!=0 && nav.ActiveId==nav.InputTextState.ID;
        // End gamepad editing without letting InputText restore the original text.
        if(inNameEditor && gamepadBack)ImGui::ClearActiveID();
        const bool back=UiImGuiBack(popupOpen,editing);
        const bool returnToList=back && gamepadBack && !inList && data.selected>=0;
        if(back && !returnToList)return static_cast<int>(IDCANCEL);

        UiImGuiHeader(UiText::ManagerTitle,UiText::ManagerHelp,scale);
        const float panelHeight=(std::max)(150*scale,ImGui::GetContentRegionAvail().y-54*scale);
        bool focusAction=false,focusSettings=false,focusList=first || returnToList;
        if(inList && !popupOpen && !rows.empty()) {
            constexpr ImGuiInputFlags repeat=ImGuiInputFlags_Repeat|ImGuiInputFlags_RepeatRateNavMove;
            const bool up=ImGui::IsKeyPressed(ImGuiKey_GamepadDpadUp,repeat);
            const bool down=ImGui::IsKeyPressed(ImGuiKey_GamepadDpadDown,repeat);
            focusAction=ImGui::IsKeyPressed(ImGuiKey_GamepadDpadRight,false);
            focusSettings=ImGui::IsKeyPressed(ImGuiKey_GamepadDpadLeft,false);
            if(up || down || focusAction || focusSettings) {
                ImGui::NavMoveRequestCancel();
                if(focusAction)ImGui::SetKeyOwner(ImGuiKey_GamepadDpadRight,ImGuiKeyOwner_Any,ImGuiInputFlags_LockUntilRelease);
                if(focusSettings)ImGui::SetKeyOwner(ImGuiKey_GamepadDpadLeft,ImGuiKeyOwner_Any,ImGuiInputFlags_LockUntilRelease);
                const int next=std::clamp(data.selected+static_cast<int>(down)-static_cast<int>(up),
                    0,static_cast<int>(rows.size())-1);
                if(next!=data.selected) {
                    data.selected=next;
                    refreshName(true);
                    focusList=true;
                } else if((up || down) && !nav.NavId)focusList=true;
            }
        }
        bool listFocused=false,leftSettingsFocused=false,actionFocused=false;
        ShortcutDevice openShortcut=ShortcutDevice::None;
        UiText confirmHint=UiText::PadApply;
        const auto panels=ImGuiChildFlags_Borders|ImGuiChildFlags_NavFlattened;
        if(ImGui::BeginChild("##partners",{257*scale,panelHeight},panels)) {
            ImGui::Text("%s  ·  %zu",UiCaption(UiText::PartnerList).c_str(),data.partners.size());
            ImGui::Separator();
            const float listHeight=(std::max)(60*scale,ImGui::GetContentRegionAvail().y-212*scale);
            if(ImGui::BeginChild("##rows",{0,listHeight},ImGuiChildFlags_NavFlattened)) {
                rowsWindow=ImGui::GetCurrentWindow();
                if(rows.empty())ImGui::TextWrapped("%s",UiCaption(UiText::EmptyPartners).c_str());
                ImGuiListClipper clipper;
                clipper.Begin(static_cast<int>(rows.size()));
                if(focusList && data.selected>=0)clipper.IncludeItemByIndex(data.selected);
                while(clipper.Step())for(int row=clipper.DisplayStart;row<clipper.DisplayEnd;++row) {
                    ImGui::PushID(row);
                    const bool clicked=UiImGuiPartnerRow(rows[static_cast<std::size_t>(row)],row==data.selected,scale);
                    if(focusList && row==data.selected) {
                        focusCurrentItem();
                        if(first || returnToList)ImGui::SetScrollHereY(0.5f);
                        else ImGui::ScrollToItem(ImGuiScrollFlags_KeepVisibleEdgeY);
                    }
                    const bool focused=ImGui::IsItemFocused();
                    listFocused|=focused;
                    if((clicked || (focused && !focusList)) && row!=data.selected) {
                        data.selected=row;
                        refreshName(true);
                    }
                    focusAction|=clicked && (ImGui::IsKeyDown(ImGuiKey_GamepadFaceDown) || ImGui::IsKeyPressed(ImGuiKey_Enter,false));
                    ImGui::PopID();
                }
            }
            ImGui::EndChild();
            ImGui::Separator();
            if(!UiImGuiLanguage(window,scale))data.status=UiText::LanguageSaveFailed;
            if(focusSettings)focusCurrentItem();
            leftSettingsFocused|=ImGui::IsItemFocused();
            if(leftSettingsFocused)confirmHint=UiText::LanguageLabel;
            const auto mapping=[&](ShortcutDevice device,const std::string& binding) {
                const auto label=UiCaption(shortcutTitle(device))+"\n"+binding+"###edit-shortcut";
                ImGui::PushID(static_cast<int>(device));
                if(ImGui::Button(label.c_str(),{ImGui::GetContentRegionAvail().x,50*scale}))openShortcut=device;
                if(ImGui::IsItemFocused()){leftSettingsFocused=true;confirmHint=shortcutTitle(device);}
                ImGui::PopID();
            };
            mapping(ShortcutDevice::Keyboard,UiUtf8(PartnerHotkeyLabel()));
            const auto shortcut=managerShortcut.load();
            mapping(ShortcutDevice::Gamepad,shortcut?UiUtf8(GamepadShortcutText(shortcut)):UiCaption(UiText::ShortcutOff));
        }
        ImGui::EndChild();
        const bool movingToActions=focusAction;
        ImGui::SameLine();
        WORD action=0;
        bool nowEditing=false,openFeatures=false;
        if(ImGui::BeginChild("##actions",{0,panelHeight},panels)) {
            const bool selected=data.selected>=0;
            const bool available=!data.stale && InterlockedCompareExchange(&enabled,0,0);
            const bool preference=available && InterlockedCompareExchange(&preferenceEnabled,0,0);
            const bool ready=available && selected && !IsPartnerSummonBusy();
            const bool canSummon=ready && IsPartnerSummonReady(),canRecall=ready && IsPartnerRecallReady();
            const bool canEdit=available && selected && nativeNames.assign;
            const bool hasActions=canSummon || canRecall || preference || canEdit;
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted(UiCaption(UiText::PartnerActions).c_str());
            ImGui::SameLine(ImGui::GetWindowWidth()-172*scale);
            openFeatures=UiImGuiButton(UiText::FeatureSettings,{148*scale,32*scale});
            if(focusAction && !hasActions){focusCurrentItem();focusAction=false;}
            if(ImGui::IsItemFocused()){actionFocused=true;confirmHint=UiText::FeatureSettings;}
            const auto preferred=data.preferred?std::wstring(UiString(UiText::PreferredIdPrefix))+std::to_wstring(data.preferred):
                std::wstring(UiString(UiText::PreferredAutomatic));
            ImGui::TextDisabled("%s",UiUtf8(preferred).c_str());
            ImGui::Separator();
            if(selected)ImGui::TextWrapped("%s",originalName.c_str());
            const float buttonWidth=(ImGui::GetContentRegionAvail().x-ImGui::GetStyle().ItemSpacing.x)/2;
            const auto button=[&](UiText label,WORD id,bool usable,bool primary=false) {
                if(UiImGuiButton(label,{buttonWidth,37*scale},usable,primary))action=id;
                if(focusAction && usable){focusCurrentItem();focusAction=false;}
                if(ImGui::IsItemFocused() && usable){actionFocused=true;confirmHint=label;}
            };
            button(UiText::SummonSelected,summonId,canSummon,true);
            ImGui::SameLine();button(UiText::RecallSelected,recallId,canRecall);
            button(UiText::SetPreferred,preferenceId,preference && selected);
            ImGui::SameLine();button(UiText::Automatic,automaticId,preference);
            ImGui::Dummy({0,4*scale});
            ImGui::Separator();
            ImGui::Text("%s  %s",UiCaption(UiText::NameLabel).c_str(),UiCaption(UiText::NameKeyboardHint).c_str());
            ImGui::BeginDisabled(!canEdit);
            ImGui::SetNextItemWidth(-FLT_MIN);
            const bool gamepadConfirm=ImGui::IsKeyPressed(ImGuiKey_GamepadFaceDown,false);
            if(ImGui::InputTextWithHint("##partner-name",UiCaption(UiText::NameKeyboardHint).c_str(),nameDraft.data(),nameDraft.size(),
                ImGuiInputTextFlags_EnterReturnsTrue) && canEdit && !gamepadConfirm)action=saveNameId;
            nowEditing=ImGui::IsItemActive();
            if(canEdit && !editing && !nowEditing && ImGui::IsItemFocused() && gamepadConfirm)
                ImGui::SetKeyboardFocusHere(-1);
            if(canEdit && (ImGui::IsItemFocused() || nowEditing)){actionFocused=true;confirmHint=UiText::PadEditName;}
            ImGui::EndDisabled();
            button(UiText::SaveName,saveNameId,canEdit);
            ImGui::SameLine();button(UiText::ResetName,resetNameId,canEdit);
            ImGui::Separator();
            if(!InterlockedCompareExchange(&enabled,0,0))ImGui::TextWrapped("%s",UiCaption(UiText::FeatureDisabledNotice).c_str());
            else if(data.status!=UiText::StatusDefault)ImGui::TextWrapped("%s",UiCaption(data.status).c_str());
            else if(selected && IsPartnerSummonBusy())ImGui::TextWrapped("%s",UiCaption(UiText::SummonBusy).c_str());
        }
        ImGui::EndChild();
        first=false;
        const bool listHasFocus=listFocused && !movingToActions && !focusSettings;
        const bool canReturn=!listHasFocus && data.selected>=0;
        if(listHasFocus)confirmHint=UiText::PadManage;
        else if(closeFocused && !actionFocused && !leftSettingsFocused)confirmHint=UiText::Close;
        UiImGuiFooter(scale,nowEditing?UiText::PadEndEdit:confirmHint,
            nowEditing?UiText::PadEndEdit:canReturn?UiText::PadBackToList:UiText::Close,
            listHasFocus?UiText::PadListMove:UiText::PadMove);
        ImGui::SameLine(ImGui::GetWindowWidth()-122*scale);
        if(UiImGuiButton(UiText::Close,{98*scale,31*scale}))return static_cast<int>(IDCANCEL);
        if(focusAction)focusCurrentItem();
        closeFocused=ImGui::IsItemFocused();
        if(openShortcut!=ShortcutDevice::None) {
            shortcutEditor=ShortcutEditor{};
            shortcutEditor.device=openShortcut;
            if(openShortcut==ShortcutDevice::Keyboard)shortcutEditor.start(window);
            ImGui::OpenPopup((UiCaption(shortcutTitle(openShortcut))+"###shortcut-editor").c_str());
        }
        if(openFeatures) {
            for(unsigned index=0;index<featureValues.size();++index)
                featureValues[index]=ReadPluginFeature(settingsPath.c_str(),static_cast<PluginFeature>(index));
            viewedFeature=0;
            featureSaveFailed=false;
            ImGui::OpenPopup((UiCaption(UiText::FeatureSettings)+"###feature-settings").c_str());
        }
        drawShortcutEditor(window,shortcutEditor,scale);
        drawFeatureSettings(featureValues,viewedFeature,featureSaveFailed,scale);
        popupOpen=ImGui::IsPopupOpen(nullptr,ImGuiPopupFlags_AnyPopup);
        editing=nowEditing;
        if(!action)return 0;
        const auto closed=applyManagerAction(data,action,action==saveNameId?UiWide(nameDraft.data()):std::wstring{});
        if(closed)return static_cast<int>(closed);
        const bool changedName=data.status==UiText::NameSaved || data.status==UiText::NameReset;
        if(changedName || data.status==UiText::PreferredSaved || data.status==UiText::AutomaticSaved)refreshRows();
        if(changedName)refreshName(true);
        return 0;
    });
    managerWindow=nullptr;
    return result;
}

void openManager() {
    if(managerWindow){SetForegroundWindow(managerWindow);return;}
    if(!uiReady)return;
    static thread_local bool opening=false;
    if(opening)return;
    struct OpenScope {bool& value;explicit OpenScope(bool& flag):value(flag){value=true;}~OpenScope(){value=false;}} scope(opening);
    ManagerDialog data;
    if(!ReadPartnerUiContext(data.context) || !ReadBeautyPartners(data.context.component,data.context.playable,data.partners)) {
        data.partners.clear();
        data.stale=true;
        data.status=UiText::NotLoaded;
        if(logger)logger("PARTNER MANAGER: relationship context unavailable; showing settings without partner actions.");
    }
    data.preferred=GetPrivateProfileIntW(L"Relationships",L"PreferredPartnerKey",0,settingsPath.c_str());
    if(!data.partners.empty())data.selected=0;
    for(unsigned i=0;i<data.partners.size();++i)if(data.partners[i].key==data.preferred)data.selected=static_cast<int>(i);
    if(logger){char line[128];sprintf_s(line,"PARTNER MANAGER OPEN: playable=%u partners=%zu",static_cast<unsigned>(data.context.playable),data.partners.size());logger(line);}
    auto result=showManagerImGui(gameWindow,data);
    if(result==-1) {
        if(logger)logger("PARTNER MANAGER: ImGui initialization failed; using the Windows dialog.");
        const auto layout=dialogLayout();
        result=DialogBoxIndirectParamW(GetModuleHandleW(nullptr),reinterpret_cast<const DLGTEMPLATE*>(layout.data()),
            gameWindow,managerDialog,reinterpret_cast<LPARAM>(&data));
    }
    if(logger)logger(result==-1?"PARTNER MANAGER FAILED: dialog creation failed.":"PARTNER MANAGER CLOSED.");
    if((result==summonId || result==recallId) && !dispatchManagerPartnerAction(data,result==summonId))
        MessageBoxW(gameWindow,UiString(result==summonId?UiText::SummonFailed:UiText::RecallFailed),managerTitle().c_str(),MB_OK|MB_ICONINFORMATION);
}
bool ownedWindow(HWND window) {
    DWORD pid=0;
    return window && IsWindow(window) && GetWindowThreadProcessId(window,&pid) && pid==GetCurrentProcessId();
}
void requestOpen(HWND window,const char* source,bool gamepad=false) {
    if(logger){char line[192];sprintf_s(line,"PARTNER MANAGER HOTKEY: source=%s key=%s hwnd=%p",source,hotkeyLogLabel(gamepad).c_str(),static_cast<void*>(window));logger(line);}
    if(!PostMessageW(window,dispatchMessage,1,0) && logger)logger("PARTNER MANAGER FAILED: could not post hotkey window message.");
}
LRESULT CALLBACK windowProc(HWND window,UINT message,WPARAM wp,LPARAM lp) {
    // 短按也由窗口消息捕获；工作线程轮询同时兼容游戏的原始输入路径。
    if((message==WM_KEYDOWN || message==WM_SYSKEYDOWN) && PartnerHotkeyMatches(GetPartnerHotkey(),static_cast<UINT>(wp)) && !(lp&(1ll<<30)) &&
        GetForegroundWindow()==window && gameWindow==window) {
        requestOpen(window,"window");return 0;
    }
    if(message==dispatchMessage) {
        if(gameWindow!=window)return 0;
        try {if(wp==1)openManager();else applyNames();}
        catch(...){if(logger)logger("PARTNER MANAGER FAILED: operation could not be completed.");}
        return 0;
    }
    // 每个窗口保留自己的前任入口，旧窗口的销毁通知不能使用新窗口的调用链。
    const auto previous=reinterpret_cast<WNDPROC>(GetPropW(window,previousProcProperty));
    if(message==WM_NCDESTROY) {
        if(previous && GetWindowLongPtrW(window,GWLP_WNDPROC)==reinterpret_cast<LONG_PTR>(&windowProc))
            SetWindowLongPtrW(window,GWLP_WNDPROC,reinterpret_cast<LONG_PTR>(previous));
        RemovePropW(window,previousProcProperty);
        HWND expected=window;gameWindow.compare_exchange_strong(expected,nullptr);
    }
    return previous?CallWindowProcW(previous,window,message,wp,lp):DefWindowProcW(window,message,wp,lp);
}
BOOL CALLBACK findWindow(HWND window,LPARAM result) {
    DWORD pid=0;GetWindowThreadProcessId(window,&pid);
    if(pid!=GetCurrentProcessId() || !IsWindowVisible(window) || GetWindow(window,GW_OWNER))return TRUE;
    wchar_t name[64]{};GetClassNameW(window,name,64);
    if(!wcscmp(name,L"#32770"))return TRUE;
    RECT area{};if(!GetClientRect(window,&area) || area.right<320 || area.bottom<200)return TRUE;
    *reinterpret_cast<HWND*>(result)=window;return FALSE;
}
}

void ConfigurePartnerManager(const wchar_t* iniPath,SavePreferredPartner save,PluginLog log,void(*settingsChanged)()) {
    settingsPath=iniPath;savePreference=save;logger=log;notifySettingsChanged=settingsChanged;ConfigureUiLanguage(iniPath);loadNames();
    ReloadPartnerHotkey(iniPath,&hotkeyConfigValid);
    reloadGamepadShortcut();
    dispatchMessage=RegisterWindowMessageW(L"CrimsonDesert.CohabitationGateExperiment.PartnerManager.v1");
}
void InstallPartnerManager(HMODULE module,const MarriageCommitTarget& target) {
    marriage=target;
    const char* error=nullptr;
    if(!FindPartnerNameTarget(module,target,nativeNames,&error)) {
        nativeNames={};
        if(logger && error){std::string line="PARTNER NAMES UNAVAILABLE: ";line+=error;logger(line.c_str());}
    }
    uiReady=true;
    if(logger) {
        const auto line=std::string("PARTNER MANAGER READY: ")+hotkeyLogLabel()+(nativeNames.assign?
            "; native client display names and persistent partner preference.":"; native names unavailable, preference selection remains available.");
        logger(line.c_str());
        if(!hotkeyConfigValid)logger("PARTNER MANAGER HOTKEY CONFIG: invalid [UI] ManagerHotkey; using F8.");
    }
}
void ReloadPartnerManagerHotkey() {
    reloadGamepadShortcut();
    bool valid=true;const bool changed=ReloadPartnerHotkey(settingsPath.c_str(),&valid);
    if(logger && (changed || valid!=hotkeyConfigValid)) {
        const auto line=valid?std::string("PARTNER MANAGER HOTKEY CONFIG: ManagerHotkey=")+hotkeyLogLabel():
            std::string("PARTNER MANAGER HOTKEY CONFIG: invalid [UI] ManagerHotkey; using F8.");
        logger(line.c_str());
    }
    hotkeyConfigValid=valid;
    if(changed)if(const auto window=managerWindow.load())PostMessageW(window,dispatchMessage,2,0);
}
void SetPartnerManagerEnabled(bool active,bool preferenceActive) {
    InterlockedExchange(&preferenceEnabled,preferenceActive?1:0);InterlockedExchange(&enabled,active?1:0);
}
void PollPartnerManager() {
    if(!uiReady || !dispatchMessage)return;
    const auto cached=gameWindow.load();
    if(cached && (!ownedWindow(cached) || !IsWindowVisible(cached))) {
        // 游戏启动和切换显示模式时可能替换主窗口，且旧入口不一定转发 WM_NCDESTROY。
        // 轮询必须独立核对句柄，不能只依赖旧窗口的销毁回调。
        if(ownedWindow(cached) && GetWindowLongPtrW(cached,GWLP_WNDPROC)==reinterpret_cast<LONG_PTR>(&windowProc)) {
            const auto previous=GetPropW(cached,previousProcProperty);
            if(previous && SetWindowLongPtrW(cached,GWLP_WNDPROC,reinterpret_cast<LONG_PTR>(previous)))
                RemovePropW(cached,previousProcProperty);
        }
        HWND expected=cached;
        if(gameWindow.compare_exchange_strong(expected,nullptr)) {
            keyWasDown=false;
            managerGamepad.reset();
            if(logger)logger("PARTNER MANAGER WINDOW LOST: cached game window is no longer active; rediscovering.");
        }
    }
    if(!gameWindow) {
        HWND found=nullptr;EnumWindows(findWindow,reinterpret_cast<LPARAM>(&found));
        if(!found)return;
        if(!GetPropW(found,previousProcProperty)) {
            const auto previous=GetWindowLongPtrW(found,GWLP_WNDPROC);
            if(!previous || previous==reinterpret_cast<LONG_PTR>(&windowProc) ||
                !SetPropW(found,previousProcProperty,reinterpret_cast<HANDLE>(previous)))return;
            const auto replaced=SetWindowLongPtrW(found,GWLP_WNDPROC,reinterpret_cast<LONG_PTR>(&windowProc));
            if(!replaced){RemovePropW(found,previousProcProperty);return;}
            if(replaced!=previous)SetPropW(found,previousProcProperty,reinterpret_cast<HANDLE>(replaced));
        }
        gameWindow=found;
        if(logger){char line[192];sprintf_s(line,"PARTNER MANAGER WINDOW ATTACHED: hwnd=%p thread=%lu; %s input bound.",static_cast<void*>(found),GetWindowThreadProcessId(found,nullptr),hotkeyLogLabel().c_str());logger(line);}
    }
    const auto hotkey=GetPartnerHotkey();const bool down=PartnerHotkeyDown(hotkey);
    if(hotkey!=polledHotkey){polledHotkey=hotkey;keyWasDown=down;}
    const bool canOpen=GetForegroundWindow()==gameWindow;
    const bool controllerPressed=managerGamepad.pollManagerShortcut(canOpen?managerShortcut.load():0);
    if(canOpen && ((down && !keyWasDown) || controllerPressed))
        requestOpen(gameWindow,controllerPressed?"gamepad":"poll",controllerPressed);
    keyWasDown=down;
    const auto now=GetTickCount64();
    if(now-lastUpdate>=1000){lastUpdate=now;PostMessageW(gameWindow,dispatchMessage,0,0);}
}
std::wstring PartnerDisplayName(std::uint16_t playable,const BeautyPartnerOption& partner,unsigned index) {
    const auto value=customName(playable,partner);
    return value.empty() || !InterlockedCompareExchange(&enabled,0,0)?ReadPartnerOriginalName(partner,index):value;
}
