#include "PortIncludes.h"
#define WB_BRAIN_BASE 27000
#include "BotBrainInternal.h"
#include "BotHqProbe.h"
#include "CryCommon/CryAction/IItemSystem.h"
#include "CryCommon/CryAction/IActorSystem.h"
#include "CryGame/Items/Item.h"

namespace WarsBots
{
namespace
{
IItem* OwnedTac(CPlayer& actor)
{
    auto* inventory=actor.GetInventory();
    if (!inventory) return nullptr;
    auto* items=g_pGame->GetIGameFramework()->GetIItemSystem();
    for (int i=0; i<inventory->GetCount(); ++i)
    {
        IItem* item=items->GetItem(inventory->GetItem(i));
        if (item && item->GetOwnerId()==actor.GetEntityId() && item->GetIWeapon() &&
            !strcmp(item->GetEntity()->GetClass()->GetName(),"TACGun")) return item;
    }
    return nullptr;
}

IEntity* EnemyHeadquarters(CGameRules& rules,int team)
{
    IEntityClass* cls=gEnv->pEntitySystem->GetClassRegistry()->FindClass("HQ");
    if (!cls) return nullptr;
    IEntityItPtr it=gEnv->pEntitySystem->GetEntityIterator();
    while (IEntity* e=it->Next())
    {
        if (e->GetClass()!=cls) continue;
        const int other=rules.GetTeam(e->GetId());
        if (other>0 && other!=team) return e;
    }
    return nullptr;
}

float HqHealth(IEntity& hq)
{
    IScriptTable* table=hq.GetScriptTable();
    IScriptSystem* ss=gEnv->pScriptSystem;
    float health=-1;
    if (table && ss->BeginCall(table,"GetHealth"))
    {
        ss->PushFuncParam(table);
        ss->EndCall(health);
    }
    return health;
}

// A legal lane requires sight to the HQ, room for the actual projectile
// and no ally in the blast area. Never use this probe to sense opponents.
bool StrikeLane(CPlayer& actor, IEntity& hq, IItem& item, const Vec3& muzzle, const Vec3& target,
                float rise, CGameRules& rules, int team)
{
    if (!gEnv->pPhysicalWorld) return false;
    IActorIteratorPtr it=g_pGame->GetIGameFramework()->GetIActorSystem()->CreateActorIterator();
    while (IActor* other=it->Next())
        if (other->GetHealth()>0 && other->GetEntity() && rules.GetTeam(other->GetEntityId())==team &&
            (other->GetEntity()->GetWorldPos()-target).GetLength()<HqProbe::BlastRadius+5.f) return false;

    const auto clear=[&](const Vec3& a,const Vec3& b) {
        ray_hit hit;
        if (!gEnv->pPhysicalWorld->RayWorldIntersection(a,b-a,ent_all,rwi_stop_at_pierceable|rwi_colltype_any,
              &hit,1,actor.GetEntity()->GetPhysics(),item.GetEntity()->GetPhysics())) return true;
        return (hit.pCollider && hit.pCollider==hq.GetPhysics()) ||
            gEnv->pEntitySystem->GetEntityFromPhysics(hit.pCollider)==&hq;
    };
    if (!clear(muzzle,target)) return false;
    Vec3 last=muzzle;
    for (int i=1;i<=12;++i)
    {
        const float u=float(i)/12.f;
        const Vec3 next=muzzle+(target-muzzle)*u+Vec3(0,0,rise*u*(1.f-u));
        if (!clear(last,next)) return false;
        last=next;
    }
    return true;
}
}

// Diagnostic only. One live volunteer per team, ordinary PP, factory,
// inventory, movement and weapon. No spawn, damage or economy shortcuts.
bool BotBrain::UpdateHqProbe(CPlayer& actor,float dt)
{
    auto& task=m_hq;
    if (m_now<task.check) return false;
    if (!HqProbeEnabled() || actor.GetLinkedVehicle() || !actor.GetInventory() ||
        !gEnv->pScriptSystem || !actor.GetMovementController()) { task={}; return false; }
    CGameRules* rules=g_pGame->GetGameRules();
    if (!rules || !rules->GetEntity()) return false;
    const EntityId id=actor.GetEntityId();
    const int team=rules->GetTeam(id);
    IScriptTable* table=rules->GetEntity()->GetScriptTable();
    IScriptSystem* ss=gEnv->pScriptSystem;
    if (!table || !team || (task.team && team!=task.team)) { task={}; return false; }
    const Vec3 feet=actor.GetEntity()->GetWorldPos();
    auto cancel=[&](const char* reason) {
        WB_LOG(1,"[WarsBots] HQ PROBE stop actor=%u team=%d reason=%s factory=%u hq=%u",id,team,reason,task.factory,task.hq);
        task={}; task.check=m_now+12.f;
        return false;
    };
    auto walk=[&](const Vec3& goal,int target) {
        Change(State::SEARCHING_ENEMY);
        const Vec3 step=Steer(feet,goal,target);
        WBI_MOVETO(step,step+Vec3(0,0,1.3f));
        TravelGait((goal-feet).GetLength());
        ExecuteIntent(actor,dt);
        return true;
    };
    if (!task.team)
    {
        task.check=m_now+2.f;
        int pp=0, price=0;
        float power=0;
        if (ss->BeginCall(table,"GetPlayerPP"))
        { ss->PushFuncParam(table); ss->PushFuncParam(ScriptHandle(id)); ss->EndCall(pp); }
        if (ss->BeginCall(table,"GetTeamPower"))
        { ss->PushFuncParam(table); ss->PushFuncParam(team); ss->EndCall(power); }
        if (ss->BeginCall(table,"GetPrice"))
        { ss->PushFuncParam(table); ss->PushFuncParam("tacgun"); ss->EndCall(price); }
        if (m_now>=task.trace)
        {
            WB_LOG(1,"[WarsBots] HQ PROBE economy actor=%u team=%d pp=%d price=%d power=%.2f",id,team,pp,price,power);
            task.trace=m_now+15.f;
        }
        if (!HqProbe::Ready(pp,price,power,true,true) || m_blackboard.swimming || m_combat.Visible()) return false;
        bool taken=false;
        g_pGame->GetBotManager().ForEachBot([&](const BotInstance& b) {
            if (b.GetActor() && b.GetActor()->GetHealth()>0 && b.Brain().m_hq.team==team) taken=true;
        });
        if (taken || OwnedTac(actor) || !actor.CheckInventoryRestrictions("TACGun")) return false;
        std::vector<PsCapturePoint> points;
        const float from[3]={feet.x,feet.y,feet.z};
        PSCaptureSnapshot(points,*rules,from);
        for (const auto& p:points)
        {
            if (p.kind!=int(PsKind::Prototype) || !HqProbe::Ready(pp,price,power,p.ownerTeam==team,p.hasDestination)) continue;
            IEntity* hq=EnemyHeadquarters(*rules,team);
            if (!hq) return cancel("no_enemy_hq");
            task={}; task.team=team; task.factory=p.id; task.hq=hq->GetId();
            task.goal=Vec3(p.x,p.y,p.z); task.until=m_now+180.f;
            WB_LOG(1,"[WarsBots] HQ PROBE reserve actor=%u team=%d pp=%d factory=%u hq=%u",id,team,pp,task.factory,task.hq);
            m_combat.Reset();
            break;
        }
        if (!task.team) return false;
    }
    IEntity* hq=gEnv->pEntitySystem->GetEntity(task.hq);
    if (!hq || rules->GetTeam(task.hq)<=0 || rules->GetTeam(task.hq)==team) return cancel("target_lost");
    if (m_now>task.until) return cancel("deadline");
    if (!task.weapon)
    {
        if (rules->GetTeam(task.factory)!=team) return cancel("factory_lost");
        bool atStore=false;
        if (ss->BeginCall(table,"IsInBuyZone"))
        { ss->PushFuncParam(table); ss->PushFuncParam(ScriptHandle(id)); ss->PushFuncParam(ScriptHandle(task.factory)); ss->EndCall(atStore); }
        if (!atStore) return walk(task.goal,task.factory);
        bool bought=false;
        if (ss->BeginCall(table,"WarsBotsBuy"))
        {
            ss->PushFuncParam(table); ss->PushFuncParam(ScriptHandle(id));
            ss->PushFuncParam("tacgun"); ss->EndCall(bought);
        }
        if (!bought) return cancel("buy_rejected");
        IItem* gun=OwnedTac(actor);
        if (!gun) return cancel("no_inventory_item");
        task.weapon=gun->GetEntityId();
        task.until=m_now+240.f;
        WB_LOG(1,"[WarsBots] HQ PROBE bought actor=%u team=%d weapon=%u hq=%u hp=%.1f",id,team,task.weapon,task.hq,HqHealth(*hq));
    }
    IItem* item=OwnedTac(actor);
    if (!item || item->GetEntityId()!=task.weapon) return cancel("weapon_lost");
    IWeapon* weapon=item->GetIWeapon();
    IFireMode* fire=weapon->GetFireMode(weapon->GetCurrentFireMode());
    if (!fire) return cancel("mode_lost");
    if (task.retry>0)
    {
        if (m_now<task.retry) return true;
        WB_LOG(1,"[WarsBots] HQ PROBE check actor=%u hq=%u hp=%.1f clip=%d",id,task.hq,HqHealth(*hq),fire->GetAmmoCount());
        task.retry=0;
        if (task.attempts>=4) return cancel("shot_limit");
    }
    const Vec3 origin=hq->GetWorldPos();
    AABB box;
    hq->GetWorldBounds(box);
    const Vec3 center=box.min.x<box.max.x ? box.GetCenter() : origin+Vec3(0,0,3.f);
    SMovementState state;
    actor.GetMovementController()->GetMovementState(state);
    const Vec3 muzzle=state.weaponPosition;
    float flight=0, rise=0;
    const Vec3 delta=center-muzzle;
    const bool ready=muzzle.IsValid() && (muzzle-feet).GetLength()<4.f &&
        HqProbe::Aim(delta.GetLength2D(),delta.z,flight,rise) &&
        StrikeLane(actor,*hq,*item,muzzle,center,rise,*rules,team);
    if (!ready)
    {
        // Re-use the regular mesh and Steer. No fixed map coordinates or relocation.
        task.settle=0;
        auto* mesh=CurrentNavMesh();
        if (!mesh) return cancel("no_mesh");
        if (task.nextRoute<=m_now || (task.goal-feet).GetLength()<3.f)
        {
            const float from[3]={feet.x,feet.y,feet.z};
            const float bearing=atan2f(feet.y-origin.y,feet.x-origin.x);
            bool found=false;
            for (int i=0;i<12 && !found;++i)
            {
                const int n=(task.route++)%12;
                const float a=bearing+float(n%2 ? (n+1)/2 : -n/2)*.52f;
                const float test[3]={origin.x+86.f*cosf(a),origin.y+86.f*sinf(a),origin.z};
                float q[3];
                if (mesh->Project(test,q,6.f,12.f,16.f) && mesh->Reachable(from,q,2.6f))
                {
                    task.goal=Vec3(q[0],q[1],q[2]);
                    task.nextRoute=m_now+45.f;
                    found=true;
                }
            }
            if (!found) return cancel("no_firing_route");
            WB_LOG(1,"[WarsBots] HQ PROBE route actor=%u hq=%u goal=(%.1f,%.1f,%.1f) distance=%.1f",
                id,task.hq,task.goal.x,task.goal.y,task.goal.z,(center-feet).GetLength());
        }
        return walk(task.goal,task.hq);
    }
    Change(State::ATTACKING);
    const Vec3 look=center+Vec3(0,0,rise);
    WBI(move,false);
    WBI(aim,look);
    WBI(suitMode,NANOMODE_DEFENSE);
    m_intent.combat=BotCombatIntent::Aim;
    ExecuteIntent(actor,dt);
    if (actor.GetCurrentItem()!=item)
    {
        if (item->CanSelect()) g_pGame->GetIGameFramework()->GetIItemSystem()->SetActorItem(&actor,task.weapon,false);
        task.settle=m_now+.6f;
        return true;
    }
    if (fire->GetAmmoCount()<=0)
    {
        if (!BotWeapons::ReloadIfNeeded(actor,*weapon)) return cancel("no_ammo");
        return true;
    }
    const float aligned=(look-muzzle).GetNormalizedSafe(FORWARD_DIRECTION).Dot(state.fireDirection.GetNormalizedSafe(FORWARD_DIRECTION));
    if (m_now>=task.trace)
    {
        WB_LOG(1,"[WarsBots] HQ PROBE aim actor=%u hq=%u dot=%.5f clip=%d can=%d",id,task.hq,aligned,fire->GetAmmoCount(),int(weapon->CanFire()));
        task.trace=m_now+2.f;
    }
    if (m_now<task.settle || aligned<.9994f || !weapon->CanFire() || m_blackboard.mode==NANOMODE_CLOAK)
        return true;
    const float before=HqHealth(*hq);
    if (before<=0) return cancel("hq_inactive");
    const int clip=fire->GetAmmoCount();
    weapon->StartFire();
    weapon->StopFire();
    ++task.attempts;
    task.retry=m_now+flight+1.f;
    WB_LOG(1,"[WarsBots] HQ PROBE trigger actor=%u team=%d hq=%u before=%.1f clip=%d remaining=%d",
        id,team,task.hq,before,clip,fire->GetAmmoCount());
    return true;
}
static_assert(__LINE__ < 3000, "Brain telemetry range exhausted");
}
