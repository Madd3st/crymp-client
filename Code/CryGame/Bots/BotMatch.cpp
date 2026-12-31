#include "PortIncludes.h"
#include "CryGame/Bots/BotAdmin.h"
#include "CryGame/Bots/BotLog.h"
#include "BotMatch.h"
#include "CryGame/Bots/BotModePlan.h"
#include "CryGame/Game.h"
#include "CryGame/GameRules.h"
#include "CryGame/Actors/Player/Player.h"
#include "CryGame/Bots/BotManager.h"
#include "CryCommon/CryScriptSystem/IScriptSystem.h"
#include <algorithm>
#include <cstring>
namespace WarsBots {
bool BotMatch::IsBotMode(const CGameRules& rules)
{
    const char* name=rules.GetEntity() && rules.GetEntity()->GetClass() ? rules.GetEntity()->GetClass()->GetName() : "";
    return IsBotRulesClass(name);
}
const IBotGameMode& BotMatch::Mode(const CGameRules& rules)
{
    const char* name=rules.GetEntity() && rules.GetEntity()->GetClass() ? rules.GetEntity()->GetClass()->GetName() : "";
    return BotGameModeFor(name);
}
bool BotMatch::IsPowerStruggle(const CGameRules& rules)
{
    return Mode(rules).Kind()==BotGameModeKind::PowerStruggle;
}
bool BotMatch::IsBot(const CGameRules& rules, EntityId id)
{
    if (!id || !IsBotMode(rules)) return false;
    IActor* actor=g_pGame->GetIGameFramework()->GetIActorSystem()->GetActor(id);
    if (!actor || strcmp(actor->GetEntity()->GetClass()->GetName(),"Player") ||
        !static_cast<CPlayer*>(actor)->IsWarsBotActor()) return false;
    return !gEnv->bServer || g_pGame->GetBotManager().Owns(id);
}
void BotMatch::Collect(const CGameRules& rules, std::vector<EntityId>& bots)
{
    bots.clear();
    if (!IsBotMode(rules)) return;
    IActorIteratorPtr it=g_pGame->GetIGameFramework()->GetIActorSystem()->CreateActorIterator();
    while (IActor* actor=it->Next()) if (IsBot(rules,actor->GetEntityId())) bots.push_back(actor->GetEntityId());
}
bool BotMatch::Register(CGameRules& rules, IActor& actor)
{
    if (!gEnv->bServer || !IsBot(rules,actor.GetEntityId())) return false;
    IScriptTable* rulesTable=rules.GetEntity()->GetScriptTable();
    IScriptTable* actorTable=actor.GetEntity()->GetScriptTable();
    if (!rulesTable || !actorTable) return false;
    bool groups=false;
    rulesTable->GetValue("USE_SPAWN_GROUPS",groups);
    const BotGameModePolicy mode=Mode(rules).Policy();
    const bool ps=mode.attachParticipant;
    if (groups && !ps) { WB_LOG(0, "[WarsBots] IA registration refused: spawn-group channel callbacks unsupported."); return false; }
    SmartScriptTable hooks;
    if (ps)
    {
        bool attached=false;
        rulesTable->GetValue("warsBotsPSAttached",attached);
        if (!attached)
        {
            if (!gEnv->pScriptSystem->ExecuteFile("Scripts/WarsBots/PowerStruggle.lua")) return false;
            if (!gEnv->pScriptSystem->GetGlobalValue("WarsBotsPS",hooks) || !hooks.GetPtr() ||
                !Script::CallMethod(hooks.GetPtr(),"Attach",rulesTable)) return false;
            rulesTable->GetValue("warsBotsPSAttached",attached);
            if (!attached) return false;
        }
        // C-117: hooks were fetched only for the first bot; the second Register used an empty table and crashed.
        if (!hooks.GetPtr() && (!gEnv->pScriptSystem->GetGlobalValue("WarsBotsPS",hooks) || !hooks.GetPtr())) return false;
        // CallMethod discards Lua's result. Require both a successful call and explicit acceptance.
        auto* script=gEnv->pScriptSystem;
        if (!script->BeginCall(hooks.GetPtr(),"Register")) return false;
        script->PushFuncParam(hooks.GetPtr());
        script->PushFuncParam(ScriptHandle(actor.GetEntityId()));
        script->PushFuncParam(rules.GetTeam(actor.GetEntityId()));
        bool accepted=false;
        if (!script->EndCall(accepted) || !accepted) return false;
    }
    else
    {
        bool attached=false;
        rulesTable->GetValue("warsBotsIAAttached",attached);
        if (!attached)
        {
            if (!gEnv->pScriptSystem->ExecuteFile("Scripts/WarsBots/InstantAction.lua")) return false;
            if (!gEnv->pScriptSystem->GetGlobalValue("WarsBotsIA",hooks) || !hooks.GetPtr() ||
                !Script::CallMethod(hooks.GetPtr(),"Attach",rulesTable)) return false;
            rulesTable->GetValue("warsBotsIAAttached",attached);
            if (!attached) return false;
        }
        // PS resets the score in Lua before publishing its participant flags.
        if (!Script::CallMethod(rulesTable,"ResetScore",ScriptHandle(actor.GetEntityId()))) return false;
    }
    actorTable->SetValue("warsBotParticipant",true);
    if (ps)
        WB_LOG(1, "[WarsBots] PS participant registered EntityId=%u team=%d channelId=0 nativeIsPlayer=0 matchCount=%d.",
            actor.GetEntityId(),rules.GetTeam(actor.GetEntityId()),rules.GetMatchParticipantCount(true));
    else
        WB_LOG(1, "[WarsBots] IA participant registered EntityId=%u channelId=0 nativeIsPlayer=0 matchCount=%d.",
            actor.GetEntityId(),rules.GetMatchParticipantCount(true));
    // Ping is a display field, not evidence of a connection.
    int pingKey=0;
    if (rulesTable->GetValue("SCORE_PING_KEY",pingKey)) rules.SetSynchedEntityValue(actor.GetEntityId(),TSynchedKey(pingKey),0);
    return true;
}
void BotMatch::EquipLikePlayer(CGameRules& rules, IActor& actor)
{
    IScriptTable* rulesTable=rules.GetEntity()->GetScriptTable();
    IScriptTable* actorTable=actor.GetEntity()->GetScriptTable();
    if (!rulesTable || !actorTable) return;
    const bool equipped=Script::CallMethod(rulesTable,"EquipPlayer",actorTable);
    // The script binding refuses non-IsPlayer actors, so apply the same suit calls it makes.
    float invulnerable=0;
    if (rulesTable->GetValue("INVULNERABILITY_TIME",invulnerable) && invulnerable>0 &&
        !strcmp(actor.GetEntity()->GetClass()->GetName(),"Player"))
        if (CNanoSuit* suit=static_cast<CPlayer&>(actor).GetNanoSuit())
        { suit->SetInvulnerability(true); suit->SetInvulnerabilityTimeout(invulnerable); }
    WB_LOG(2,"[WarsBots] Equip like player EntityId=%u equipped=%d invulnerable=%.1fs.",actor.GetEntityId(),equipped?1:0,invulnerable);
}
void BotMatch::Unregister(EntityId id)
{
    if (!gEnv || !gEnv->bServer || !g_pGame || !id) return;
    CGameRules* rules=g_pGame->GetGameRules();
    if (!rules || !IsBotMode(*rules)) return;
    IScriptTable* table=rules->GetEntity()->GetScriptTable();
    if (!table) return;
    // ENTITY_EVENT_DONE can also arrive after the entity has disappeared.
    if (gEnv->pEntitySystem->GetEntity(id) && !g_pGame->GetBotManager().Owns(id)) return;
    bool attached=false;
    if (table->GetValue("warsBotsPSAttached",attached) && attached &&
        !Script::CallMethod(table,"WarsBotsUnregister",ScriptHandle(id)))
        WB_LOG(0,"[WarsBots] PS unregister failed EntityId=%u.",id);
    for (const char* name : {"SCORE_KILLS_KEY","SCORE_DEATHS_KEY","SCORE_HEADSHOTS_KEY","SCORE_PING_KEY",
                             "SCORE_TEAMKILLS_KEY","SCORE_SELFKILLS_KEY"})
    {
        int key=0;
        if (table->GetValue(name,key)) rules->ClearSynchedEntityValue(id,TSynchedKey(key));
    }
    rules->ClearSynchedEntityValue(id,TSynchedKey(Admin::kKeyBot));
    if (IEntity* entity=gEnv->pEntitySystem->GetEntity(id))
        if (IScriptTable* actorTable=entity->GetScriptTable()) actorTable->SetToNull("warsBotParticipant");
    WB_LOG(0, "[WarsBots] Match participant removed EntityId=%u (scores cleared, no channel removed).",id);
}
// Explosions and scripted deaths need not pass through the per-hit logger.
// Read the scoreboard before PostGame clears participants, including survivors.
void BotMatch::LogFinalScores(CGameRules& rules)
{
    if (!IsPowerStruggle(rules)) return;
    std::vector<EntityId> bots;
    Collect(rules,bots);
    for (EntityId id : bots)
    {
        int kills=-1, deaths=-1, headshots=-1, teamkills=-1, selfkills=-1;
        rules.GetSynchedEntityValue(id,TSynchedKey(100),kills);
        rules.GetSynchedEntityValue(id,TSynchedKey(101),deaths);
        rules.GetSynchedEntityValue(id,TSynchedKey(102),headshots);
        rules.GetSynchedEntityValue(id,TSynchedKey(105),teamkills);
        rules.GetSynchedEntityValue(id,TSynchedKey(106),selfkills);
        WB_LOG(1, "[WarsBots] PS FINAL SCORE EntityId=%u kills=%d deaths=%d headshots=%d teamkills=%d selfkills=%d",
            id,kills,deaths,headshots,teamkills,selfkills);
    }
}

void BotMatch::LogScores(EntityId target, EntityId shooter)
{
    IActor* victim=g_pGame->GetIGameFramework()->GetIActorSystem()->GetActor(target);
    if (!victim || victim->GetHealth()>0) return;
    CGameRules* rules=g_pGame->GetGameRules();
    if (!rules || (!IsBot(*rules,target) && !IsBot(*rules,shooter))) return;
    for (EntityId id : {target,shooter})
    {
        if (!id) continue;
        int kills=0,deaths=0;
        rules->GetSynchedEntityValue(id,TSynchedKey(100),kills);
        rules->GetSynchedEntityValue(id,TSynchedKey(101),deaths);
        WB_LOG(1, "[WarsBots] IA SCORE EntityId=%u kills=%d deaths=%d.",id,kills,deaths);
    }
}
}

