#define WIN32_LEAN_AND_MEAN
#include "PartnerSummon.h"
#include "../vendor/minhook/include/MinHook.h"
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <intrin.h>

namespace {
constexpr ULONGLONG requestLifetime=10000,tokenQuarantine=60000;
PartnerSummonTarget native{};
MarriageCommitTarget layout{};
NativePartnerSummonDispatch originalDispatch=nullptr;
NativePartnerSummonDispatchWithRecallMode originalDispatchWithRecallMode=nullptr;
NativePartnerSummonSend originalSend=nullptr;
NativePartnerSummonSendWithRecallMode originalSendWithRecallMode=nullptr;
NativeHomePartnerAction originalHomeAction=nullptr;
PluginLog logger=nullptr;
std::atomic<bool> ready{false},enabled{false};
SRWLOCK requestLock=SRWLOCK_INIT;
struct Lock {Lock(){AcquireSRWLockExclusive(&requestLock);}~Lock(){ReleaseSRWLockExclusive(&requestLock);}};
struct Request {
    ULONGLONG id=0,created=0;
    DWORD ownerId=0,actorId=0,playableKey=0,key=0;
    std::uintptr_t clientActor=0,clientComponent=0;
    std::uint16_t playable=0xffff,character=0xffff;
    BYTE token=0;
    bool queued=false,processing=false,spawn=true;
};
Request pending;
ULONGLONG nextId=0,usedTokens[128]{};
unsigned nextToken=0;
struct Selection {Request request;void* owner=nullptr;bool consumed=false;};
thread_local Selection* selection=nullptr;
thread_local bool detachingParty=false;
struct HomeSendScope {bool sent=false;HomeSendScope* previous=nullptr;};
thread_local HomeSendScope* homeSendScope=nullptr;
std::atomic<ULONGLONG> lastHomeSend{0};
bool read(void* out,const void* at,std::size_t size) {
    SIZE_T got=0;return at && ReadProcessMemory(GetCurrentProcess(),at,out,size,&got) && got==size;
}
template<class T> bool field(const void* at,unsigned offset,T& value) {
    return at && offset<=4096 && read(&value,static_cast<const BYTE*>(at)+offset,sizeof(value));
}
const void* playableInfo(const PartnerSummonTarget& target,std::uint16_t playable) {
    if(target.playableInfoByPointer)return target.playableInfoByPointer(&playable);
    if(!target.playableInfo)return nullptr;
    void* owner=nullptr;
    if(target.playableInfoOwnerSlot && (!read(&owner,target.playableInfoOwnerSlot,sizeof(owner)) || !owner))return nullptr;
    return target.playableInfo(owner,playable);
}
void __fastcall observeSend(void* owner,unsigned flags,const BYTE* spawn,const DWORD* playableKey) {
    if(homeSendScope)homeSendScope->sent=true;
    originalSend(owner,flags,spawn,playableKey);
}
void __fastcall observeSendWithRecallMode(void* owner,unsigned flags,const BYTE* spawn,const DWORD* playableKey,const BYTE* recallMode) {
    if(homeSendScope)homeSendScope->sent=true;
    originalSendWithRecallMode(owner,flags,spawn,playableKey,recallMode);
}
bool tryHomeSupplement(void* owner,DWORD houseKey) {
    if(!owner || !ready || !enabled || !IsPartnerSpawnAllEnabled() ||
        (!originalSend && !originalSendWithRecallMode) || !native.homeRecordsOffset || !native.homeRecordStride)return false;
    PartnerUiContext context{};std::vector<BeautyPartnerOption> partners;void* actualOwner=nullptr;
    if(!ReadPartnerUiContext(context) || !field(context.component,8,actualOwner) || actualOwner!=owner ||
        !ReadBeautyPartners(context.component,context.playable,partners) || partners.size()<2 || partners.size()>4096)return false;
    // 字段布局由 FindHomePartnerTarget 中的原生住宅入口特征核对。
    void* components=nullptr;void* contents=nullptr;void* houses=nullptr;DWORD count=0;unsigned matches=0;
    if(!field(owner,layout.npcKeyOffsets[0],components) ||
        !field(components,layout.runtime.contentsComponentOffset,contents) || contents!=context.component ||
        !field(contents,native.homeRecordsOffset,houses) || !field(contents,native.homeRecordsOffset+8,count) ||
        !houses || !count || count>4096)return false;
    for(DWORD i=0;i<count;++i) {
        DWORD key=0;std::uint16_t role=0xffff;
        const auto record=static_cast<const BYTE*>(houses)+static_cast<std::size_t>(i)*native.homeRecordStride;
        if(!field(record,0,key) || !field(record,8,role))return false;
        if(key==houseKey && role==context.playable)++matches;
    }
    if(matches!=1)return false;
    bool present=false,missing=false;
    for(const auto& partner:partners){if(!partner.key || partner.character==0xffff)return false;if(partner.actorId)present=true;else missing=true;}
    if(!present || !missing)return false;
    const auto info=playableInfo(native,context.playable);
    DWORD playableKey=0;if(!field(info,native.playableKeyOffset,playableKey) || !playableKey || playableKey==MAXDWORD)return false;
    PartnerUiContext after{};if(!ReadPartnerUiContext(after) || after.actor!=context.actor || after.component!=context.component || after.playable!=context.playable)return false;
    auto previous=lastHomeSend.load();const auto now=GetTickCount64();
    if((previous && now-previous<2000) || !lastHomeSend.compare_exchange_strong(previous,now?now:1))return false;
    const BYTE spawn=1,recallMode=1;
    if(originalSendWithRecallMode)originalSendWithRecallMode(owner,0,&spawn,&playableKey,&recallMode);
    else originalSend(owner,0,&spawn,&playableKey);
    if(logger)logger("PARTNER HOME SUPPLEMENT: native home entry suppressed its request; sent one ordinary spawn request for missing partners.");
    return true;
}
void handleHomeAction(void* self,void* owner,DWORD houseKey,bool spawn,bool homeEntry) {
    if(!originalHomeAction)return;
    if(!spawn || !homeEntry || homeSendScope) {originalHomeAction(self,owner,houseKey,spawn);return;}
    HomeSendScope scope{};scope.previous=homeSendScope;homeSendScope=&scope;
    struct Reset {HomeSendScope* previous;~Reset(){homeSendScope=previous;}} reset{scope.previous};
    originalHomeAction(self,owner,houseKey,spawn);
    if(!scope.sent)try {tryHomeSupplement(owner,houseKey);} catch(...) {if(logger)logger("PARTNER HOME SUPPLEMENT BLOCKED: context could not be verified.");}
}
void __fastcall homeAction(void* self,void* owner,DWORD houseKey,bool spawn) {
    handleHomeAction(self,owner,houseKey,spawn,_ReturnAddress()==native.homeEnterReturn);
}
void expire(ULONGLONG now) {
    if((pending.queued || pending.processing) && now-pending.created>requestLifetime){pending.queued=false;pending.processing=false;}
}
void logRequest(const char* action,const Request& request) {
    if(!logger)return;
    char line[256];sprintf_s(line,"PARTNER MANAGER SUMMON %s: id=%llu owner=0x%08lx playable=%u key=%lu character=%u spawn=%d token=%u",
        action,request.id,request.ownerId,static_cast<unsigned>(request.playable),request.key,static_cast<unsigned>(request.character),request.spawn,static_cast<unsigned>(request.token));logger(line);
}
void handleDispatch(void* self,void* context,const BYTE* spawn,const DWORD* playableKey,const BYTE* recallMode) {
    const auto callOriginal=[&](const BYTE* action) {
        if(originalDispatchWithRecallMode)originalDispatchWithRecallMode(self,context,action,playableKey,recallMode);
        else originalDispatch(self,context,action,playableKey);
    };
    BYTE value=0;
    if(!read(&value,spawn,sizeof(value)) || value<0x80){callOriginal(spawn);return;}
    // 原版读写器按原字节复制动作。保留角色键和新版请求的收回模式。
    // 保留高位动作字节用于关联本插件的短期选择，进入原版业务函数前恢复为规范的 0/1。
    // 因此普通 0/1 请求不会误用窗口选择，迟到或未知令牌也不会回退为另一位伴侣。
    Request request;void* owner=nullptr;DWORD ownerId=0,characterKey=0;bool accepted=false;
    if(read(&owner,context,sizeof(owner)) && field(owner,layout.runtime.actorIdOffset,ownerId) && read(&characterKey,playableKey,sizeof(characterKey))) {
        Lock lock;expire(GetTickCount64());
        if(ready && enabled && pending.queued && pending.token==value && pending.ownerId==ownerId && pending.playableKey==characterKey) {
            pending.queued=false;pending.processing=true;request=pending;accepted=true;
        }
    }
    if(!accepted){if(logger)logger("PARTNER MANAGER SUMMON BLOCKED: expired, unknown or mismatched request token; no native action.");return;}
    PartnerUiContext current{};DWORD currentActorId=0;
    // 这里只读最新客户端上下文；保存的地址仅用于比较，不跨帧解引用旧对象。
    if(!ReadPartnerUiContext(current) || reinterpret_cast<std::uintptr_t>(current.actor)!=request.clientActor ||
        reinterpret_cast<std::uintptr_t>(current.component)!=request.clientComponent || current.playable!=request.playable ||
        !field(current.actor,layout.runtime.actorIdOffset,currentActorId) || currentActorId!=request.actorId) {
        logRequest("CANCELLED CONTEXT",request);Lock lock;if(pending.id==request.id)pending.processing=false;return;
    }
    Selection active{request,owner,false};
    struct Scope {Selection* previous;explicit Scope(Selection& value):previous(selection){selection=&value;}~Scope(){selection=previous;}} scope(active);
    const BYTE canonicalSpawn=request.spawn?1:0;
    try {callOriginal(&canonicalSpawn);}
    catch(...) {if(logger)logger("PARTNER MANAGER SUMMON BLOCKED: native dispatch interrupted; no retry.");}
    if(!active.consumed)logRequest("NOT EXECUTED",request);
    {Lock lock;if(pending.id==request.id){pending.processing=false;pending.queued=false;}}
}
void __fastcall dispatch(void* self,void* context,const BYTE* spawn,const DWORD* playableKey) {
    handleDispatch(self,context,spawn,playableKey,nullptr);
}
void __fastcall dispatchWithRecallMode(void* self,void* context,const BYTE* spawn,const DWORD* playableKey,const BYTE* recallMode) {
    handleDispatch(self,context,spawn,playableKey,recallMode);
}
}

bool InstallPartnerSummon(HMODULE module,const MarriageCommitTarget& marriage,PluginLog log) {
    logger=log;layout=marriage;const char* error=nullptr;
    if(!FindPartnerSummonTarget(module,marriage,native,error)) {
        if(logger){char line[240];sprintf_s(line,"PARTNER MANAGER SUMMON UNAVAILABLE: %s.",error?error:"native request path not verified");logger(line);}return false;
    }
    if(!FindPartnerRecallTarget(module,marriage,native,error)) {
        if(logger){char line[240];sprintf_s(line,"PARTNER MANAGER RECALL UNAVAILABLE: %s.",error?error:"native party leave not verified");logger(line);}
    } else if(logger) {
        char line[224];sprintf_s(line,"PARTNER MANAGER RECALL READY: leaveRVA=0x%08lx party=0x%x active=0x%x group=0x%x leader=0x%x; native follower detach before selected recall.",
            native.leavePartyRva,native.partyComponentOffset,native.partyActiveOffset,native.partyGroupOffset,native.partyLeaderOffset);logger(line);
    }
    const auto dispatchTarget = native.dispatchWithRecallMode ?
        reinterpret_cast<void*>(native.dispatchWithRecallMode) : reinterpret_cast<void*>(native.dispatch);
    auto status = native.dispatchWithRecallMode ?
        MH_CreateHook(dispatchTarget,reinterpret_cast<void*>(&dispatchWithRecallMode),reinterpret_cast<void**>(&originalDispatchWithRecallMode)) :
        MH_CreateHook(dispatchTarget,reinterpret_cast<void*>(&dispatch),reinterpret_cast<void**>(&originalDispatch));
    if(status==MH_OK){status=MH_EnableHook(dispatchTarget);if(status!=MH_OK)MH_RemoveHook(dispatchTarget);}
    ready=status==MH_OK;
    if(logger){char line[224];sprintf_s(line,"PARTNER MANAGER SUMMON HOOK: status=%s sendRVA=0x%08lx dispatchRVA=0x%08lx; native client request and server-thread selected-partner action.",MH_StatusToString(status),native.sendRva,native.dispatchRva);logger(line);}
    if(ready && FindHomePartnerTarget(module,marriage,native,error)) {
        const auto sendTarget=native.sendWithRecallMode ?
            reinterpret_cast<void*>(native.sendWithRecallMode) : reinterpret_cast<void*>(native.send);
        auto homeStatus=native.sendWithRecallMode ?
            MH_CreateHook(sendTarget,reinterpret_cast<void*>(&observeSendWithRecallMode),reinterpret_cast<void**>(&originalSendWithRecallMode)) :
            MH_CreateHook(sendTarget,reinterpret_cast<void*>(&observeSend),reinterpret_cast<void**>(&originalSend));
        if(homeStatus==MH_OK) {
            homeStatus=MH_CreateHook(reinterpret_cast<void*>(native.homeAction),reinterpret_cast<void*>(&homeAction),reinterpret_cast<void**>(&originalHomeAction));
            if(homeStatus==MH_OK) {
                homeStatus=MH_QueueEnableHook(sendTarget);
                if(homeStatus==MH_OK)homeStatus=MH_QueueEnableHook(reinterpret_cast<void*>(native.homeAction));
                if(homeStatus==MH_OK)homeStatus=MH_ApplyQueued();
                if(homeStatus!=MH_OK){MH_DisableHook(reinterpret_cast<void*>(native.homeAction));MH_RemoveHook(reinterpret_cast<void*>(native.homeAction));}
            }
            if(homeStatus!=MH_OK){MH_DisableHook(sendTarget);MH_RemoveHook(sendTarget);}
        }
        if(homeStatus!=MH_OK){originalSend=nullptr;originalSendWithRecallMode=nullptr;originalHomeAction=nullptr;}
        if(logger){char line[160];sprintf_s(line,"PARTNER HOME HOOK: status=%s; native residence entry and normal request only.",MH_StatusToString(homeStatus));logger(line);}
    } else if(ready && logger)logger("PARTNER HOME UNAVAILABLE: native residence entry not verified.");
    return ready;
}
void SetPartnerSummonEnabled(bool value) {
    enabled=value;
    if(!value){Lock lock;pending.queued=false;pending.processing=false;}
}
bool IsPartnerSummonReady(){return ready && enabled;}
bool IsPartnerRecallReady(){return IsPartnerSummonReady() && native.leaveParty && native.partyVtable;}
bool IsPartnerSummonBusy(){Lock lock;expire(GetTickCount64());return pending.queued || pending.processing;}
bool RequestPartnerSummon(const PartnerUiContext& context,const BeautyPartnerOption& partner,bool spawn) {
    if(!(spawn?IsPartnerSummonReady():IsPartnerRecallReady()) || !partner.key || partner.key==MAXDWORD || partner.character==0xffff)return false;
    PartnerUiContext current{};std::vector<BeautyPartnerOption> partners;
    if(!ReadPartnerUiContext(current) || current.actor!=context.actor || current.component!=context.component || current.playable!=context.playable ||
        !ReadBeautyPartners(current.component,current.playable,partners) || std::none_of(partners.begin(),partners.end(),[&](const auto& item){return item.key==partner.key && item.character==partner.character;}))return false;
    void* owner=nullptr;DWORD ownerId=0,actorId=0,playableKey=0;
    if(!field(current.component,8,owner) || !field(owner,layout.runtime.actorIdOffset,ownerId) || !ownerId ||
        !field(current.actor,layout.runtime.actorIdOffset,actorId) || !actorId)return false;
    const auto info=playableInfo(native,current.playable);
    if(!field(info,native.playableKeyOffset,playableKey) || !playableKey || playableKey==MAXDWORD)return false;
    PartnerUiContext after{};
    if(!ReadPartnerUiContext(after) || after.actor!=current.actor || after.component!=current.component || after.playable!=current.playable ||
        !VerifyBeautyPartner(after.component,after.playable,partner.key))return false;
    Request request;
    {
        Lock lock;const auto now=GetTickCount64();expire(now);
        if(pending.queued || pending.processing || !ready || !enabled)return false;
        int token=-1;
        for(unsigned i=0;i<128;++i) {
            const auto candidate=(nextToken+i)%128;
            if(!usedTokens[candidate] || now-usedTokens[candidate]>=tokenQuarantine){token=static_cast<int>(candidate);break;}
        }
        if(token<0)return false;
        usedTokens[token]=now?now:1;nextToken=(static_cast<unsigned>(token)+1)%128;
        request.id=++nextId;request.created=now;request.ownerId=ownerId;request.actorId=actorId;request.playableKey=playableKey;
        request.clientActor=reinterpret_cast<std::uintptr_t>(current.actor);request.clientComponent=reinterpret_cast<std::uintptr_t>(current.component);
        request.key=partner.key;request.playable=current.playable;request.character=partner.character;request.spawn=spawn;
        request.token=static_cast<BYTE>(0x80+token);request.queued=true;pending=request;
    }
    logRequest("REQUEST",request);
    // 这里只调用原生客户端发包函数；不在 Windows 窗口线程调用服务端召唤控制器。
    try {
        // 直接交互的原版调用给第五个参数传入值为 1 的字节地址。
        const BYTE recallMode=1;
        if(native.sendWithRecallMode)native.sendWithRecallMode(owner,0,&request.token,&request.playableKey,&recallMode);
        else native.send(owner,0,&request.token,&request.playableKey);
    }
    catch(...) {Lock lock;if(pending.id==request.id)pending.queued=false;return false;}
    return true;
}
bool HasSelectedPartnerSummon(){return selection!=nullptr;}
bool ReadSelectedPartnerSummon(void* component,std::uint16_t playable,DWORD& key,std::uint16_t& character,bool* spawn) {
    key=0;character=0xffff;if(spawn)*spawn=false;void* owner=nullptr;
    if(!selection || !enabled || selection->request.playable!=playable || !field(component,8,owner) || owner!=selection->owner)return false;
    key=selection->request.key;character=selection->request.character;if(spawn)*spawn=selection->request.spawn;return true;
}
void ReportSelectedPartnerSummon(const PartnerActionObservation& observation) {
    if(!selection)return;selection->consumed=true;
    if(logger){char line[288];sprintf_s(line,"PARTNER MANAGER SUMMON RESULT: id=%llu playable=%u key=%lu spawn=%d result=0x%08lx before=%u after=%u verified=%d pending=%d; original scene checks and native acknowledgements preserved.",
        selection->request.id,static_cast<unsigned>(selection->request.playable),selection->request.key,selection->request.spawn,observation.result,observation.before,observation.after,observation.verified,observation.pending);logger(line);}
}

DWORD PrepareSelectedPartnerRecall(void* component,std::uint16_t playable,DWORD key,bool& alreadyRecalled) {
    alreadyRecalled=false;const auto denied=layout.runtime.unavailableResult;
    DWORD selected=0;std::uint16_t character=0xffff;bool spawn=true;
    if(detachingParty || !IsPartnerRecallReady() || !ReadSelectedPartnerSummon(component,playable,selected,character,&spawn) || spawn || selected!=key)return denied;
    std::vector<BeautyPartnerOption> partners;
    if(!ReadBeautyPartners(component,playable,partners))return denied;
    const auto record=std::find_if(partners.begin(),partners.end(),[&](const auto& item){return item.key==key && item.character==character;});
    if(record==partners.end())return denied;
    if(!record->actorId){alreadyRecalled=true;return 0;}
    const auto actorId=record->actorId;
    std::vector<PartnerActor> actors;if(!CollectPartnerActors(layout,component,playable,actors))return denied;
    const auto actor=std::find_if(actors.begin(),actors.end(),[&](const auto& item){return item.key==key && item.actorId==actorId;});
    if(actor==actors.end())return denied;
    const auto address=reinterpret_cast<void*>(actor->address);
    void* components=nullptr;void* party=nullptr;void* partyOwner=nullptr;void** vtable=nullptr;BYTE active=0;
    if(!field(address,layout.npcKeyOffsets[0],components) || !field(components,native.partyComponentOffset,party) ||
        !field(party,8,partyOwner) || partyOwner!=address || !field(party,0,vtable) || vtable!=native.partyVtable ||
        !field(party,native.partyActiveOffset,active))return denied;
    if(!active)return 0;
    void* group=nullptr;DWORD leader=0,ownerId=0;
    if(!field(party,native.partyGroupOffset,group) || !field(group,native.partyLeaderOffset,leader) ||
        !field(selection->owner,layout.runtime.actorIdOffset,ownerId))return denied;
    if(!leader)return 0;
    // 只允许将当前玩家的已婚 NPC 作为成员移出；不对领队或其他玩家的队伍调用退队。
    if(leader!=ownerId || leader==actorId)return denied;
    DWORD result=denied;
    {
        struct Detaching {Detaching(){detachingParty=true;}~Detaching(){detachingParty=false;}} guard;
        // 与原版同行创建前退出旧队伍的调用保持相同参数，交由游戏维护双方列表和通知。
        native.leaveParty(party,&result,false,false);
    }
    if(result)return result;
    partners.clear();if(!ReadBeautyPartners(component,playable,partners))return denied;
    const auto current=std::find_if(partners.begin(),partners.end(),[&](const auto& item){return item.key==key && item.character==character;});
    if(current==partners.end())return denied;
    if(!current->actorId) {
        alreadyRecalled=true;
        if(logger){char line[176];sprintf_s(line,"PARTNER MANAGER RECALL DETACH: key=%lu actor=0x%08lx; native leave also cleared the instance binding.",key,actorId);logger(line);}
        return 0;
    }
    if(current->actorId!=actorId || !CollectPartnerActors(layout,component,playable,actors) ||
        std::none_of(actors.begin(),actors.end(),[&](const auto& item){return item.key==key && item.actorId==actorId && item.address==reinterpret_cast<std::uintptr_t>(address);}))return denied;
    void* currentParty=nullptr;
    if(!field(address,layout.npcKeyOffsets[0],components) || !field(components,native.partyComponentOffset,currentParty) || currentParty!=party ||
        !field(party,native.partyActiveOffset,active))return denied;
    bool blocked=false;
    if(active) {
        if(!field(party,native.partyGroupOffset,group) || !field(group,native.partyLeaderOffset,leader))return denied;
        blocked=leader!=0;
    }
    if(logger){char line[192];sprintf_s(line,"PARTNER MANAGER RECALL DETACH: key=%lu actor=0x%08lx result=0x%08lx blocked=%d; native member leave returned.",key,actorId,result,blocked);logger(line);}
    return blocked?denied:0;
}
