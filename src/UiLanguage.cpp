#define WIN32_LEAN_AND_MEAN
#include "UiLanguage.h"
#include <algorithm>
#include <atomic>
#include <string>
#include <vector>

namespace {
struct Translation { const wchar_t* chinese;const wchar_t* english; };
constexpr Translation translations[]={
    {L"语言 / &Language",L"语言 / &Language"},
    {L"简体中文",L"简体中文"},{L"English",L"English"},
    {L"伴侣管理",L"Partner Manager"},{L"伴侣美容",L"Partner Appearance"},
    {L"已婚对象（选择后管理、召唤或收回）",L"Select a married partner to manage, summon or recall."},
    {L"选择要美容的伴侣：",L"Choose a partner to customize:"},
    {L"设为优先伴侣(&P)",L"Set &preferred"},{L"恢复自动选择(&A)",L"&Automatic"},
    {L"名字(&N)：",L"&Name:"},{L"保存名字(&S)",L"&Save name"},{L"重置名字(&R)",L"&Reset name"},
    {L"关闭(&C)",L"&Close"},{L"确定(&O)",L"&OK"},{L"取消(&C)",L"&Cancel"},
    {L"当前优先伴侣：自动选择",L"Preferred partner: Automatic"},
    {L"当前优先伴侣编号：",L"Preferred partner ID: "},{L"  · 优先",L"  · Preferred"},
    {L"原名：",L"Original name: "},{L"暂无已婚对象，请读档后重新打开。",L"No married partners. Load a save and reopen this window."},
    {L"修改会立即保存；召唤和收回会关闭此窗口。",L"Changes are saved immediately. Summoning or recalling closes this window."},
    {L"名字接口不兼容，改名功能暂不可用。",L"Name editing is unavailable for this game version."},
    {L"优先选择需要开启婚姻提交覆盖；改名仍可用。",L"Enable marriage override to set a preference. Names can still be edited."},
    {L"角色或婚姻关系已变化，请关闭后重新打开。",L"Character or relationships changed. Close and reopen this window."},
    {L"请先开启 IgnoreExistingMarriageOnCommit。",L"Enable IgnoreExistingMarriageOnCommit first."},
    {L"保存失败，请检查插件配置文件是否可写。",L"Could not save. Check that the plugin INI is writable."},
    {L"已保存并设为优先伴侣。",L"Preferred partner saved and applied."},
    {L"已恢复自动选择（PreferredPartnerKey=0）。",L"Automatic selection restored (PreferredPartnerKey=0)."},
    {L"请输入 1～30 个字符，不能包含换行或控制字符。",L"Enter 1–30 UTF-16 units, without line breaks or control characters."},
    {L"已重置名字；重新打开游戏中的交互可刷新显示。",L"Name reset. Reopen the in-game interaction to refresh."},
    {L"名字已保存；重新打开游戏中的交互可刷新显示。",L"Name saved. Reopen the in-game interaction to refresh."},
    {L"尚未读取到当前角色，请进入存档后再使用管理热键。",L"Load a save and use the manager hotkey again."},
    {L"语言保存失败，请检查插件 INI 是否可写。",L"Could not save the language. Check that the plugin INI is writable."},
    {L"语言设置",L"Language settings"},{L"伴侣 ",L"Partner "},
    {L"召唤所选伴侣(&U)",L"S&ummon selected"},
    {L"当前游戏版本的伴侣出场入口暂不可用。",L"Partner actions are unavailable for this game version."},
    {L"上一条伴侣出场请求仍在处理中，请稍后重试。",L"A partner action is still pending. Please wait."},
    {L"未能提交召唤请求。请确认角色与婚姻关系后重试。",L"Could not submit the summon request. Reopen the manager and try again."},
    {L"收回所选伴侣(&D)",L"Recall selecte&d"},
    {L"未能提交收回请求。请确认角色与婚姻关系后重试。",L"Could not submit the recall request. Reopen the manager and try again."},
    {L"移动",L"Navigate"},{L"选择 / 执行",L"Select / activate"},{L"进入美容",L"Open editor"},{L"返回",L"Back"},
    {L"已婚伴侣",L"Married partners"},{L"伴侣操作",L"Partner actions"},{L"用键盘输入名字",L"Type a name with the keyboard"},
    {L"手柄快捷键",L"Controller shortcut"},
    {L"键盘快捷键",L"Keyboard shortcut"},
    {L"按住要绑定的键，再全部松开。",L"Hold the keys or buttons you want to bind, then release them all."},
    {L"这组按键无法设置为快捷键，请重新录制。",L"That combination cannot be used as a shortcut. Record another one."},
    {L"已关闭",L"Off"},
    {L"先松开当前按住的键。",L"Release the keys or buttons you are holding."},
    {L"等待连接手柄。",L"Waiting for a controller."},
    {L"重新录制",L"Record again"},{L"停用",L"Turn off"},
    {L"已识别，确认后保存。",L"Shortcut detected. Confirm to save it."},
    {L"功能设置",L"Feature settings"},
    {L"移动焦点或悬停查看功能介绍，切换开关会立即保存。",L"Focus or hover over a setting for details. Changes save immediately."},
    {L"启用插件功能",L"Enable plugin features"},{L"恋爱条件",L"Relationship conditions"},
    {L"伴侣功能",L"Partner features"},
    {L"好感度不足也可通过条件",L"Bypass friendship requirements"},
    {L"取消结婚资格限制",L"Bypass marriage eligibility"},
    {L"已有同居对象时仍可继续恋爱",L"Allow romance while cohabiting"},
    {L"亲密度不足也可通过条件",L"Bypass affinity requirements"},
    {L"取消种族条件限制",L"Bypass race requirements"},
    {L"已有伴侣时仍可结婚",L"Allow additional marriages"},
    {L"美容前选择伴侣",L"Choose a partner before opening the editor"},
    {L"全员召唤 / 收回及读档恢复同行",L"Summon or recall all partners and restore followers"},
    {L"插件功能已关闭，可在「功能设置」重新启用。",L"Plugin features are off. Re-enable them in Feature settings."},
    {L"回到列表",L"Back to list"},{L"打开操作",L"Open actions"},{L"输入名字",L"Edit name"},{L"退出输入",L"Leave text entry"},
    {L"功能介绍",L"About this setting"},
    {L"关闭后会暂停关系覆盖和伴侣操作，已保存的设置和名字会保留。可用管理快捷键回来重新开启。",
        L"Turning this off pauses relationship overrides and partner actions. Your settings and names are kept. Use the manager shortcut to turn it back on."},
    {L"检查互动的好感度条件时按高等级判定，角色的实际好感度保持原值。",
        L"Uses a high virtual friendship level for interaction checks. The character's saved friendship level stays the same."},
    {L"跳过游戏的结婚资格判定。好感度、亲密度和剧情等其他条件仍由各自的规则决定。",
        L"Bypasses the game's marriage eligibility check. Friendship, affinity, and story requirements are evaluated separately."},
    {L"对要求当前没有同居对象的恋爱互动放宽限制，让已有同居对象的角色仍可示爱或求婚。",
        L"Relaxes romance checks that require the character to have no live-in partner, allowing confessions and proposals while cohabiting."},
    {L"检查互动的亲密度条件时按高等级判定，角色的实际亲密度保持原值。",
        L"Uses a high virtual affinity level for interaction checks. The character's saved affinity level stays the same."},
    {L"跳过恋爱和婚姻互动中的种族匹配条件。互动的其他条件仍按各自规则判断。",
        L"Bypasses race matching in romance and marriage interactions. Other requirements are evaluated separately."},
    {L"已有伴侣时仍可提交新的婚姻，并可在管理窗口指定优先伴侣。婚姻仍由游戏的原版流程保存。",
        L"Allows a new marriage to be registered while already married and enables preferred partner selection. The game saves marriages through its usual flow."},
    {L"点击游戏里的伴侣美容时，先选择一位已婚伴侣，确认后进入该伴侣的原版美容编辑器。",
        L"Prompts you to pick a married partner before opening that partner's original appearance editor."},
    {L"使用原版伴侣召唤或收回时，同步处理当前角色的已婚伴侣。读档时只恢复此前设为同行的伴侣。",
        L"Applies the game's summon or recall action to married partners. Loading a save restores only partners previously set to follow."},
    {L"A 切换开关 · B 返回",L"A Toggle · B Back"},
    {L"开始录制",L"Start recording"},
    {L"点按 B 取消。要单独绑定 B，请按住至少 0.6 秒后松开。",
        L"Tap B to cancel. To bind B on its own, hold it for at least 0.6 seconds and release."},
    {L"↑↓ 选人 · ← 设置 · → 操作",L"↑↓ Select · ← Settings · → Actions"},
    {L"开启后，商人好感度相关物品会出错。",
        L"Enabling this causes issues with merchant items that require friendship."}
};
static_assert(sizeof(translations)/sizeof(translations[0])==static_cast<unsigned>(UiText::Count));
std::atomic<UiLanguage> current{UiLanguage::Chinese};
SRWLOCK languageLock=SRWLOCK_INIT;
std::wstring settingsPath;
std::vector<HWND> windows;
struct Lock {
    Lock(){AcquireSRWLockExclusive(&languageLock);}
    ~Lock(){ReleaseSRWLockExclusive(&languageLock);}
};
UiLanguage readLanguage() {
    wchar_t value[32]{};
    if(!settingsPath.empty())GetPrivateProfileStringW(L"UI",L"Language",L"zh-CN",value,32,settingsPath.c_str());
    return _wcsicmp(value,L"en-US")==0?UiLanguage::English:UiLanguage::Chinese;
}
void publish(UiLanguage language,HWND source=nullptr) {
    if(current.exchange(language)==language)return;
    for(const auto window:windows)if(window!=source)PostMessageW(window,UiLanguageChangedMessage(),0,0);
}
}

void ConfigureUiLanguage(const wchar_t* iniPath) {
    Lock lock;settingsPath=iniPath?iniPath:L"";publish(readLanguage());
}
void ReloadUiLanguage(){Lock lock;publish(readLanguage());}
UiLanguage GetUiLanguage(){return current.load();}
const wchar_t* UiString(UiText text,UiLanguage language) {
    const auto index=static_cast<unsigned>(text);
    if(index>=static_cast<unsigned>(UiText::Count))return L"";
    return language==UiLanguage::English?translations[index].english:translations[index].chinese;
}
bool SaveUiLanguage(UiLanguage language,HWND source) {
    if(language!=UiLanguage::Chinese && language!=UiLanguage::English)return false;
    Lock lock;
    if(settingsPath.empty() || !WritePrivateProfileStringW(L"UI",L"Language",
        language==UiLanguage::English?L"en-US":L"zh-CN",settingsPath.c_str()))return false;
    publish(language,source);return true;
}
UINT UiLanguageChangedMessage() {
    static const UINT message=RegisterWindowMessageW(L"CrimsonDesert.CohabitationGateExperiment.UiLanguage.v1");return message;
}
void RegisterUiLanguageWindow(HWND window) {
    Lock lock;if(std::find(windows.begin(),windows.end(),window)==windows.end())windows.push_back(window);
}
void UnregisterUiLanguageWindow(HWND window) {
    Lock lock;windows.erase(std::remove(windows.begin(),windows.end(),window),windows.end());
}
void RefreshUiLanguageSelector(HWND window) {
    SendDlgItemMessageW(window,UiLanguageComboId,CB_SETCURSEL,GetUiLanguage()==UiLanguage::English?1:0,0);
}
void InitializeUiLanguageSelector(HWND window) {
    SendDlgItemMessageW(window,UiLanguageComboId,CB_RESETCONTENT,0,0);
    for(const auto text:{UiText::ChineseOption,UiText::EnglishOption})
        SendDlgItemMessageW(window,UiLanguageComboId,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(UiString(text)));
    RefreshUiLanguageSelector(window);
}
bool IsUiLanguageCommand(WPARAM command){return LOWORD(command)==UiLanguageComboId && HIWORD(command)==CBN_SELCHANGE;}
bool ApplyUiLanguageSelection(HWND window) {
    const auto selected=SendDlgItemMessageW(window,UiLanguageComboId,CB_GETCURSEL,0,0);
    const bool saved=(selected==0 || selected==1) && SaveUiLanguage(selected==1?UiLanguage::English:UiLanguage::Chinese,window);
    if(!saved)RefreshUiLanguageSelector(window);
    return saved;
}
void CenterUiDialog(HWND window,HWND owner) {
    RECT bounds{},anchor{};MONITORINFO monitor{sizeof(monitor)};
    if(!GetWindowRect(window,&bounds) || !GetMonitorInfoW(MonitorFromWindow(owner?owner:window,MONITOR_DEFAULTTONEAREST),&monitor))return;
    const auto& work=monitor.rcWork;anchor=work;
    if(owner)GetWindowRect(owner,&anchor);
    const auto width=bounds.right-bounds.left,height=bounds.bottom-bounds.top;
    const auto x=(std::max)(work.left,(std::min)(anchor.left+(anchor.right-anchor.left-width)/2,work.right-width));
    const auto y=(std::max)(work.top,(std::min)(anchor.top+(anchor.bottom-anchor.top-height)/2,work.bottom-height));
    SetWindowPos(window,nullptr,x,y,0,0,SWP_NOSIZE|SWP_NOZORDER);
}
