#pragma once
#include <windows.h>

enum class PluginFeature : unsigned {
    Enabled,Friendly,Marriageable,LivingTogether,Affinity,Tribe,MarriageCommit,BeautyPicker,SpawnAll,Count
};

struct PluginFeatureEntry {const wchar_t* section;const wchar_t* key;int fallback;};
inline constexpr PluginFeatureEntry PluginFeatureEntries[]={
    {L"Experiment",L"Enabled",0},
    {L"Conditions",L"IgnoreFriendlyLevel",0},
    {L"Conditions",L"IgnoreMarriageable",0},
    {L"Conditions",L"IgnoreLivingTogether",1},
    {L"Conditions",L"IgnoreAffinityLevel",0},
    {L"Conditions",L"IgnoreTribe",0},
    {L"Relationships",L"IgnoreExistingMarriageOnCommit",0},
    {L"Relationships",L"BeautyPartnerPicker",0},
    {L"Relationships",L"SpawnAllPartners",0}
};
static_assert(sizeof(PluginFeatureEntries)/sizeof(PluginFeatureEntries[0])==static_cast<unsigned>(PluginFeature::Count));

inline bool ReadPluginFeature(const wchar_t* ini,PluginFeature feature) {
    const auto& entry=PluginFeatureEntries[static_cast<unsigned>(feature)];
    return GetPrivateProfileIntW(entry.section,entry.key,entry.fallback,ini)!=0;
}

inline bool WritePluginFeature(const wchar_t* ini,PluginFeature feature,bool enabled) {
    const auto& entry=PluginFeatureEntries[static_cast<unsigned>(feature)];
    return WritePrivateProfileStringW(entry.section,entry.key,enabled?L"1":L"0",ini)!=FALSE;
}
