#include "PortIncludes.h"
#define WB_BRAIN_BASE 27000
#include "BotBrainInternal.h"
#include "CryCommon/Cry3DEngine/I3DEngine.h"
#include "CryCommon/CryAction/IActionMapManager.h"
#include "CryCommon/CryAction/IActorSystem.h"
#include "CryCommon/CryAction/IItemSystem.h"
#include "CryGame/Items/Item.h"
#include "CryGame/Items/Weapons/WeaponSystem.h"
#include "CryGame/Items/Weapons/AmmoParams.h"
#include "CryGame/Items/Weapons/Projectile.h"
#include "CryGame/Items/Weapons/FireModes/Single.h"

namespace WarsBots
{
namespace
{
Vec3 World(const RidePoint& p) { return Vec3(p[0],p[1],p[2]); }

EntityId EnemyHq(CGameRules& rules,int team)
{
    IEntityItPtr it=gEnv->pEntitySystem->GetEntityIterator();
    while (IEntity* e=it->Next())
        if (!strcmp(e->GetClass()->GetName(),"HQ") && rules.GetTeam(e->GetId())>0 && rules.GetTeam(e->GetId())!=team)
            return e->GetId();
    return 0;
}

bool ClearTankRay(const Vec3& a,const Vec3& b,IVehicle& v,IEntity* target=nullptr,IEntity* skip=nullptr)
{
    ray_hit hit;
    if (!gEnv->pPhysicalWorld->RayWorldIntersection(a,b-a,ent_all,rwi_stop_at_pierceable|rwi_colltype_any,
        &hit,1,v.GetEntity()->GetPhysics(),skip ? skip->GetPhysics() : nullptr)) return true;
    return target && hit.pCollider && (hit.pCollider==target->GetPhysics() ||
        gEnv->pEntitySystem->GetEntityFromPhysics(hit.pCollider)==target);
}

// The mesh already accounts for level geometry. Stop only for people and vehicles,
// and slow down for anything else that is not the ground ahead.
enum { PathClear, PathSlow, PathStop };
int TankPath(IVehicle& v,IEntity& driver,const Vec3& from,const Vec3& to,int& type)
{
    ray_hit hit;
    if (!gEnv->pPhysicalWorld->RayWorldIntersection(from,to-from,ent_all,rwi_stop_at_pierceable|rwi_colltype_any,
        &hit,1,v.GetEntity()->GetPhysics(),driver.GetPhysics()) || hit.bTerrain || hit.n.z>0.6f || !hit.pCollider) return PathClear;
    type=hit.pCollider->GetType();
    return type==PE_LIVING || type==PE_ARTICULATED || type==PE_WHEELEDVEHICLE ? PathStop : PathSlow;
}

// A tank rolls over a ledge that ends the pedestrian mesh. Prove the hull corridor
// and the ground under both tracks before leaving the mesh in a straight line.
bool TankCanRoll(IVehicle& v,IEntity& driver,const Vec3& from,const Vec3& to)
{
    const Vec3 up(0,0,1);
    const float range=(to-from).GetLength2D();
    const Vec3 dir=Vec3(to.x-from.x,to.y-from.y,0).GetNormalizedSafe(FORWARD_DIRECTION);
    const Vec3 side=dir.Cross(up);
    for (float offset : {-2.f,0.f,2.f})
        if (!ClearTankRay(from+side*offset+up*1.2f,to+side*offset+up*1.2f,v,nullptr,&driver)) return false;
    for (float offset : {-1.5f,1.5f})
    {
        float z=from.z;
        for (float d=0;d<=range;d+=0.75f)
        {
            ray_hit hit;
            const Vec3 p=from+dir*d+side*offset;
            if (!gEnv->pPhysicalWorld->RayWorldIntersection(Vec3(p.x,p.y,z+1.f),up*-2.f,ent_all,
                rwi_stop_at_pierceable|rwi_colltype_any,&hit,1,v.GetEntity()->GetPhysics(),driver.GetPhysics())) return false;
            if (std::fabs(hit.pt.z-z)>(d>0?0.6f:1.f)) return false;
            z=hit.pt.z;
        }
        if (std::fabs(z-to.z)>0.6f) return false;
    }
    return true;
}

// Use the last leg for hull yaw and rotate the measured bore about the
// turret axis. Solve once for elevation, then re-solve from the muzzle.
Vec3 FutureMuzzle(const Vec3& hull,const Vec3& heading,const Vec3& pivot,float length,
                  const Vec3& target,const HqTank::Ballistics& shell)
{
    const Vec3 up(0,0,1);
    const Vec3 forward=Vec3(heading.x,heading.y,0).GetNormalizedSafe(FORWARD_DIRECTION);
    const Vec3 base=hull+forward.Cross(up)*pivot.x+forward*pivot.y+up*pivot.z;
    Vec3 d=target-base;
    float rise=0;
    if (shell.Aim(d.GetLength2D(),d.z,rise)) d.z+=rise;
    return base+d.GetNormalizedSafe(forward)*length;
}

// Clear the chord and the curved flight, including the shell radius at release.
bool TankLane(IVehicle& v,IEntity& hq,const Vec3& from,const Vec3& to,float rise,float radius)
{
    const Vec3 delta=to-from;
    if (!ClearTankRay(from,to,v,&hq)) return false;
    const Vec3 side=Vec3(-delta.y,delta.x,0).GetNormalizedSafe(FORWARD_DIRECTION)*radius;
    const Vec3 up(0,0,radius);
    Vec3 a=from;
    for (int i=1;i<=16;++i)
    {
        const float u=i/16.f;
        const Vec3 b=from+delta*u+Vec3(0,0,rise*u*(1-u));
        if (!ClearTankRay(a,b,v,&hq)) return false;
        if (radius>0)
            for (const Vec3& d : {side,-side,up,-up})
                if (!ClearTankRay(a+d,b+d,v,&hq)) return false;
        a=b;
    }
    return true;
}

// The entity bounds reach far above the roof. Only a line that ends on the building counts.
bool HitsHq(IVehicle& v,IEntity& hq,const Vec3& from,const Vec3& target)
{
    ray_hit hit;
    return gEnv->pPhysicalWorld->RayWorldIntersection(from,(target-from)*1.1f,ent_all,rwi_stop_at_pierceable|rwi_colltype_any,
        &hit,1,v.GetEntity()->GetPhysics()) && hit.pCollider && (hit.pCollider==hq.GetPhysics() ||
        gEnv->pEntitySystem->GetEntityFromPhysics(hit.pCollider)==&hq);
}

bool FriendlyBlast(CGameRules& rules,int team,const Vec3& target,float radius)
{
    IActorIteratorPtr it=g_pGame->GetIGameFramework()->GetIActorSystem()->CreateActorIterator();
    while (IActor* other=it->Next())
        if (other->GetHealth()>0 && other->GetEntity() && rules.GetTeam(other->GetEntityId())==team &&
            (other->GetEntity()->GetWorldPos()-target).GetLength()<radius+6.f) return true;
    return false;
}

int TurretRisk(IVehicle& v,const Vec3& muzzle,const std::vector<EntityId>& turrets)
{
    int risk=0;
    for (EntityId id:turrets)
    {
        IEntity* e=gEnv->pEntitySystem->GetEntity(id);
        if (!e || e->IsHidden()) continue;
        SmartScriptTable props,gun;
        float mg=20,rocket=20;
        if (e->GetScriptTable() && e->GetScriptTable()->GetValue("Properties",props) && props->GetValue("GunTurret",gun))
        {
            gun->GetValue("MGRange",mg);
            gun->GetValue("RocketRange",rocket);
        }
        const Vec3 start=e->GetWorldPos()+Vec3(0,0,1.6f);
        if ((muzzle-start).GetLength()>std::max(mg,rocket)+5.f) continue;
        if (ClearTankRay(start,muzzle,v,nullptr,e)) return 2;
        risk=1;
    }
    return risk;
}

void AimTank(IVehicle& v,CPlayer& driver,const Vec3& aim,const Vec3& dir,const Vec3& barrel)
{
    const EntityId actor=driver.GetEntityId();
    CMovementRequest request;
    request.SetLookTarget(aim);
    request.SetAimTarget(aim);
    request.SetFireTarget(aim);
    request.SetDesiredSpeed(0.f);
    if (auto* controller=v.GetPassengerMovementController(actor)) controller->RequestMovement(request);
    // The shell leaves toward the driver's own fire target. His controller does not
    // share it with the seat, so the turret alone would not direct the shot.
    CMovementRequest shot;
    shot.SetAimTarget(aim);
    shot.SetFireTarget(aim);
    if (auto* controller=driver.GetMovementController()) controller->RequestMovement(shot);
    const Vec3 up=v.GetEntity()->GetWorldRotation().GetColumn2();
    const float yaw=atan2f(barrel.Cross(dir).Dot(up),barrel.Dot(dir)-barrel.Dot(up)*dir.Dot(up));
    const float pitch=dir.Dot(up)-barrel.Dot(up);
    v.OnAction(eVAI_RotateYaw,eAAM_OnPress,clamp_tpl(-yaw*4.f,-1.f,1.f),actor);
    v.OnAction(eVAI_RotatePitch,eAAM_OnPress,clamp_tpl(-pitch*4.f,-1.f,1.f),actor);
}
}

// Once per team per second, before any bot can spend its revive budget.
void BotBrain::PlanHqTanks(HqTank::Plan& plan,int team,float now)
{
    const auto old=plan;
    plan={};
    auto* rules=g_pGame->GetGameRules();
    if (!rules || !BotMatch::IsPowerStruggle(*rules) || !gEnv->bServer) return;
    auto* entity=rules->GetEntity();
    auto* script=entity ? static_cast<IEntityScriptProxy*>(entity->GetProxy(ENTITY_PROXY_SCRIPT)) : nullptr;
    auto* table=entity ? entity->GetScriptTable() : nullptr;
    auto* ss=gEnv->pScriptSystem;
    if (!script || !script->IsInState("InGame") || !table || !ss) return;
    auto query=[&](const char* method,auto& out,auto... args) {
        if (!ss->BeginCall(table,method)) return false;
        ss->PushFuncParam(table);
        (ss->PushFuncParam(args),...);
        return ss->EndCall(out);
    };

    const TankTask* job=nullptr;
    EntityId member=0;
    auto& manager=g_pGame->GetBotManager();
    manager.ForEachBot([&](const BotInstance& bot) {
        const auto& t=bot.Brain().m_tank;
        if (t.actor && t.team==team) job=&t;
        if (!member && bot.AIEnabled() && bot.GetActor() && rules->GetTeam(bot.GetEntityId())==team)
            member=bot.GetEntityId();
    });
    const bool escort=BotConfig::Get().tankEscort==1;
    if (!member || (job && (job->grant || (job->vehicle && !escort)))) return;
    float energy=0;
    query("GetTeamPower",energy,team);
    plan.nextWait=old.nextWait>0 ? old.nextWait : now+30.f;
    const auto wait=[&](const char* reason) {
        if (now<plan.nextWait) return;
        WB_LOG(1,"[WarsBots] HQ TANK wait team=%d actor=%u energy=%.1f reason=%s",team,plan.buyer ? plan.buyer : plan.saver,energy,reason);
        plan.nextWait=now+30.f;
    };

    // Ask PS which factory can produce this vehicle, independent of its map
    // label or capturability. After payment its power level may have dropped.
    if (job) { plan.factory=job->factory; plan.tank=job->vehicle; }
    else
    {
        ScriptHandle factory;
        if (!query("GetProductionFactoryId",factory,ScriptHandle(member),"ustactank",false) || !factory.n) return wait("rules");
        plan.factory=EntityId(factory.n);
        if (!query("WarsBotsTankPrice",plan.price,team) || plan.price==-1) return wait("energy");
        plan.hq=EnemyHq(*rules,team);
        if (!plan.hq) return;
    }
    auto* mesh=CurrentNavMesh();
    auto* factory=gEnv->pEntitySystem->GetEntity(plan.factory);
    // A finished tank needs its escort even after the factory changed hands.
    auto* tank=plan.tank ? gEnv->pEntitySystem->GetEntity(plan.tank) : nullptr;
    if (!factory || (!tank && rules->GetTeam(plan.factory)!=team) || !mesh || !mesh->Ready()) return;
    std::vector<PsCapturePoint> points;
    PSCaptureSnapshot(points,*rules,nullptr);
    auto point=std::find_if(points.begin(),points.end(),[&](const auto& p){return p.id==int(plan.factory) && p.hasDestination;});
    if (point!=points.end()) plan.goal={point->x,point->y,point->z};
    else
    {
        const Vec3 p=factory->GetWorldPos();
        const float origin[]={p.x,p.y,p.z};
        if (!mesh->Project(origin,plan.goal.data(),8.f,3.f,6.f)) return;
        plan.fallback=true;
    }
    std::vector<HqTank::Candidate> bots;
    if (plan.price>=0) manager.ForEachBot([&](const BotInstance& bot) {
        auto* a=bot.GetActor();
        const auto id=bot.GetEntityId();
        if (!a || !bot.AIEnabled() || a->GetChannelId()!=0 || rules->GetTeam(id)!=team) return;
        const auto& brain=bot.Brain();
        const Vec3 feet=a->GetEntity()->GetWorldPos();
        const float from[]={feet.x,feet.y,feet.z};
        int pp=0;
        if (!job && !query("GetPlayerPP",pp,ScriptHandle(id))) return;
        const bool available=a->GetHealth()>0 && !rules->IsFrozen(id) && !a->GetLinkedVehicle() &&
            !brain.m_ride.vehicle && !brain.m_blackboard.swimming && !brain.LadderQueued() &&
            !brain.m_subSwim && !brain.m_link.Active() && !brain.m_ladder.Active() && !brain.m_tank.actor &&
            mesh->Reachable(from,plan.goal.data(),2.6f);
        bots.push_back({id,pp,((tank ? tank->GetWorldPos() : World(plan.goal))-feet).GetLength(),available});
    });
    plan.Select(bots,old.factory==plan.factory ? old.buyer : 0,job ? job->actor : 0,escort ? &old : nullptr);
    if (job) return;
    if (plan.buyer && (old.buyer!=plan.buyer || old.factory!=plan.factory))
        for (const auto& b:bots) if (b.id==plan.buyer)
            WB_LOG(1,"[WarsBots] HQ TANK order actor=%u team=%d factory=%u pp=%d energy=%.1f distance=%.1f",
                   b.id,team,plan.factory,b.pp,energy,b.distance);
    wait(plan.price<0 ? "limit" : plan.buyer ? "buy_zone" :
            !bots.empty() && std::all_of(bots.begin(),bots.end(),[&](const auto& b){return b.pp<plan.price;}) ? "saving" : "unavailable");
}

void BotBrain::EndHqTank(CPlayer* actor,const char* why)
{
    TankTask t=std::move(m_tank);
    m_tank={};
    m_tank.check=m_now+2.f;
    m_nextRepath=m_nextPsCapture=0;
    WB_LOG(1,"[WarsBots] HQ TANK end actor=%u team=%d vehicle=%u shots=%d reason=%s",t.actor,t.team,t.vehicle,t.shots,why);
    auto* rules=g_pGame ? g_pGame->GetGameRules() : nullptr;
    if (rules && rules->GetEntity() && rules->GetEntity()->GetScriptTable())
        Script::CallMethod(rules->GetEntity()->GetScriptTable(),"WarsBotsTankEnd",ScriptHandle(t.actor),t.team);
    if (!actor || actor->GetEntityId()!=t.actor || actor->GetChannelId()!=0 || actor->GetHealth()<=0 ||
        !g_pGame || !g_pGame->GetBotManager().Owns(t.actor)) return;
    auto* v=actor->GetLinkedVehicle();
    if (!v || v->GetEntityId()!=t.vehicle || v->IsDestroyed()) return;
    auto* seat=v->GetSeatForPassenger(t.actor);
    if (!seat || !seat->IsDriver() || seat->GetPassenger()!=t.actor) return;
    DriveTo(*v,{},0.f);
    v->OnAction(eVAI_RotateYaw,eAAM_OnRelease,0.f,t.actor);
    v->OnAction(eVAI_RotatePitch,eAAM_OnRelease,0.f,t.actor);
    seat->Exit(false,false);
}

bool BotBrain::UpdateHqTank(CPlayer& actor,float dt)
{
    auto& t=m_tank;
    if (!t.actor && m_now<t.check) return false;
    const EntityId id=actor.GetEntityId();
    auto* rules=g_pGame->GetGameRules();
    auto* entity=rules ? rules->GetEntity() : nullptr;
    auto* table=entity ? entity->GetScriptTable() : nullptr;
    auto* script=entity ? static_cast<IEntityScriptProxy*>(entity->GetProxy(ENTITY_PROXY_SCRIPT)) : nullptr;
    auto* ss=gEnv->pScriptSystem;
    const int team=rules ? rules->GetTeam(id) : 0;
    auto* fw=g_pGame->GetIGameFramework();
    auto* vehicles=fw ? fw->GetIVehicleSystem() : nullptr;
    auto* v=t.vehicle && vehicles ? vehicles->GetVehicle(t.vehicle) : nullptr;
    auto* seat=v ? v->GetSeatById(1) : nullptr;
    const auto end=[&](const char* reason) { EndHqTank(&actor,reason); return true; };
    const bool playing=script && script->IsInState("InGame");
    const bool owned=actor.GetChannelId()==0 && g_pGame->GetBotManager().Owns(id) && (!t.actor || t.actor==id);
    const auto& cfg=BotConfig::Get();
    const bool grant=cfg.qaHqTank==1;
    const bool enabled=grant ? LocalShoreRange() : cfg.EarnTacTank() && rules && BotMatch::IsPowerStruggle(*rules);
    const bool alive=actor.GetHealth()>0;
    const char* stop=HqTank::Abort(enabled && (!t.actor || t.grant==grant),owned,playing,
        alive || (t.actor && !t.boarded),team && (!t.team || team==t.team) &&
        (!v || ((!v->GetOwnerId() || v->GetOwnerId()==id) && (!t.boarded || rules->GetTeam(t.vehicle)==team))),
        !t.vehicle || (v && !v->IsDestroyed() && seat && seat->IsDriver()),
        !t.boarded || (seat && seat->GetPassenger()==id && actor.GetLinkedVehicle()==v));
    if (stop || !vehicles || !table || !ss || !gEnv->pPhysicalWorld || !gEnv->p3DEngine)
        return t.actor ? end(stop ? stop : "world_lost") : false;
    if (alive && t.actor && (rules->IsFrozen(id) || (!t.boarded && actor.GetLinkedVehicle()))) return end("driver_unavailable");
    const Vec3 feet=actor.GetEntity()->GetWorldPos();
    if (!t.actor)
    {
        auto& manager=g_pGame->GetBotManager();
        const auto* plan=manager.TankPlan(team);
        if (!grant && (!plan || plan->buyer!=id)) { t.check=m_now+0.5f; return false; }
        if (actor.GetLinkedVehicle() || m_ride.vehicle || m_blackboard.swimming || m_subSwim ||
            LadderQueued() || m_link.Active() || rules->IsFrozen(id)) return false;
        EntityId factory=0,target=0;
        if (grant)
        {
            t.check=m_now+1.f;
            std::vector<PsCapturePoint> points;
            PSCaptureSnapshot(points,*rules,nullptr);
            for (const auto& p:points)
                if (p.kind==int(PsKind::Prototype) && (feet-Vec3(p.x,p.y,p.z)).GetLength()<=60.f)
                { factory=p.id; break; }
            if (!factory) return false;
            target=EnemyHq(*rules,team);
        }
        else
        {
            factory=plan->factory; target=plan->hq;
            if (rules->GetTeam(factory)!=team || rules->GetTeam(target)==team || !rules->GetTeam(target)) return false;
        }
        if (!target || !ss->BeginCall(table,"WarsBotsTankBuy")) return false;
        ss->PushFuncParam(table); ss->PushFuncParam(ScriptHandle(id));
        ss->PushFuncParam(ScriptHandle(factory)); ss->PushFuncParam(ScriptHandle(target));
        ss->PushFuncParam(int(grant));
        int result=0;
        if (ss->EndCall(result) && !result)
        {
            if (grant) return false;
            const Vec3 goal=World(plan->goal);
            if (auto* bot=manager.Find(id)) UpdatePSDoors(*bot,actor,dt);
            if (m_psHoldTarget) ResetPSHold(team);
            m_combat.StopFire();
            Change(State::SEARCHING_ENEMY);
            WBI_MOVETO(Steer(feet,goal,factory),goal+Vec3(0,0,1.2f));
            TravelGait((goal-feet).GetLength());
            ExecuteIntent(actor,dt);
            return true;
        }
        t.actor=id; t.team=team; t.factory=factory; t.hq=target; t.until=m_now+150.f; t.grant=grant;
        if (result!=1) return end("buy_refused");
        WB_LOG(1,"[WarsBots] HQ TANK buy actor=%u team=%d factory=%u hq=%u grant=%d",id,team,t.factory,target,int(grant));
    }
    IEntity* hq=gEnv->pEntitySystem->GetEntity(t.hq);
    if (!hq || rules->GetTeam(t.hq)<=0 || rules->GetTeam(t.hq)==team || strcmp(hq->GetClass()->GetName(),"HQ")) return end("hq_lost");
    if (m_now>t.until) return end(!t.vehicle?"build_timeout":!t.boarded?"board_timeout":!t.aiming?"drive_timeout":"aim_timeout");
    if (!t.vehicle)
    {
        if (!ss->BeginCall(table,"WarsBotsTankBuilt")) return end("rules_lost");
        ss->PushFuncParam(table); ss->PushFuncParam(ScriptHandle(id)); ss->PushFuncParam(team);
        ScriptHandle handle;
        if (!ss->EndCall(handle)) return end("cancelled");
        if (!handle.n) return rules->GetTeam(t.factory)==team ? false : end("factory_lost");
        t.vehicle=EntityId(handle.n); t.until=m_now+90.f;
        m_combat.StopFire();
        WB_LOG(1,"[WarsBots] HQ TANK built actor=%u vehicle=%u",id,t.vehicle);
        return true;
    }
    IEntity* tank=v->GetEntity();
    if (!tank || strcmp(tank->GetClass()->GetName(),"US_tank")) return end("wrong_vehicle");
    const Vec3 pos=tank->GetWorldPos();
    if (!t.boarded)
    {
        if (v->GetOwnerId()!=id || seat->GetPassenger() || actor.GetLinkedVehicle()) return end("lock_lost");
        if (!alive) return false;
        if ((pos-feet).GetLength()>4.5f)
        {
            // The respawn can be behind a closed door or below the deck.
            TickSubSwim(actor,feet);
            if (SubSwimRescue(actor,dt,feet)) return true;
            if (auto* bot=g_pGame->GetBotManager().Find(id)) UpdatePSDoors(*bot,actor,dt);
            auto* entry=v->GetHelper("driverEnterPos");
            const Vec3 goal=entry ? entry->GetWorldTM().GetTranslation() : pos;
            const RidePoint from={feet.x,feet.y,feet.z}, door={goal.x,goal.y,goal.z}, park={pos.x,pos.y,pos.z};
            auto* mesh=CurrentNavMesh();
            if (!t.routed && m_now>=t.route)
            {
                // The factory pad can be an island for a walker too. Go round to a point
                // that has a proven straight line to the tank. A search right after the
                // build can fail, so repeat it until there is a way.
                const bool first=t.route<=0;
                t.route=m_now+1.f;
                int spots=0,roll=0;
                NavQueryBounds water;
                const auto* bounds=WaterStartBounds(m_blackboard,feet.z,water) ? &water : nullptr;
                const bool ready=mesh && mesh->Ready();
                t.routed=ready && mesh->Reachable(from.data(),door.data(),2.6f,bounds);
                if (ready && !t.routed)
                    for (int k=0;k<HqTank::kAround && !t.leading;++k)
                    {
                        const RidePoint s=HqTank::Around(park,k);
                        if (!mesh->Project(s.data(),t.via.data(),0.35f,2.f,3.f)) continue;
                        ++spots;
                        if (!TankCanRoll(*v,*actor.GetEntity(),pos,World(t.via))) continue;
                        ++roll;
                        t.leading=mesh->Reachable(from.data(),t.via.data(),2.6f,bounds);
                    }
                const bool open=t.routed;
                t.routed=open || t.leading;
                if (first || t.routed)
                    WB_LOG(1,"[WarsBots] HQ TANK approach actor=%u vehicle=%u from=(%.1f,%.1f,%.1f) open=%d detour=%d via=(%.1f,%.1f,%.1f) spots=%d roll=%d",
                           id,t.vehicle,feet.x,feet.y,feet.z,int(open),int(t.leading),t.via[0],t.via[1],t.via[2],spots,roll);
            }
            if (t.leading && RideDistance(from,t.via)<1.5f) { t.leading=false; t.direct=true; }
            // The proven line ends at the tank, not at its door. Turning to the door early leads off the pad.
            const Vec3 leg=t.leading ? World(t.via) : t.direct && RideDistance(from,park)>HqTank::kNear ? pos : goal;
            Change(State::SEARCHING_ENEMY);
            WBI_MOVETO(t.direct ? leg : Steer(feet,leg,t.vehicle),leg);
            TravelGait((leg-feet).GetLength());
            ExecuteIntent(actor,dt);
            return true;
        }
        if (!DriverAllowed(*rules,*tank,id) || seat->IsLocked() || !seat->Enter(id,false)) return end("enter_refused");
        t.boarded=true; t.until=m_now+190.f;
        return true;
    }
    const EntityId gun=v->GetCurrentWeaponId(id,false);
    IItem* item=fw->GetIItemSystem()->GetItem(gun);
    IWeapon* weapon=item ? item->GetIWeapon() : nullptr;
    if (!weapon || !item->GetEntity() || (t.gun && gun!=t.gun) || item->GetOwnerId()!=id || weapon->GetHostId()!=t.vehicle ||
        strcmp(item->GetEntity()->GetClass()->GetName(),"TACCannon")) return end("gun_lost");
    auto* fire=weapon->GetFireMode(weapon->GetCurrentFireMode());
    auto* ammo=fire ? fire->GetAmmoType() : nullptr;
    auto* params=ammo ? g_pGame->GetWeaponSystem()->GetAmmoParams(ammo) : nullptr;
    auto* cannon=v->GetHelper("cannonOut");
    auto* turret=v->GetPart("turret");
    if (!cannon || !turret || !params || !params->pParticleParams || !params->pExplosion ||
        _stricmp(ammo->GetName(),"tacprojectile")) return end("ammo_params");
    if (!t.gun)
    {
        t.gun=gun;
        Script::CallMethod(table,"WarsBotsTankShot",ScriptHandle(id),team,ScriptHandle());
        WB_LOG(1,"[WarsBots] HQ TANK board actor=%u vehicle=%u gun=%u ammo=%d",id,t.vehicle,gun,v->GetAmmoCount(ammo));
        IEntityItPtr it=gEnv->pEntitySystem->GetEntityIterator();
        while (IEntity* e=it->Next())
            if (!strncmp(e->GetClass()->GetName(),"AutoTurret",10) && rules->GetTeam(e->GetId())>0 && rules->GetTeam(e->GetId())!=team)
                t.turrets.push_back(e->GetId());
    }
    const HqTank::Ballistics shell{params->speed,-params->pParticleParams->gravity.z,params->lifetime};
    const float blast=params->pExplosion->maxRadius, bore=params->pParticleParams->size*0.5f;
    const Vec3 center=hq->GetWorldPos();
    const float speed=v->GetStatus().vel.GetLength();
    auto* mesh=CurrentNavMesh();
    if (!mesh || !mesh->Ready()) return end("mesh_lost");
    const float sea=gEnv->p3DEngine->GetWaterLevel();
    const RidePoint here={pos.x,pos.y,pos.z};
    const Vec3 up(0,0,1);
    const Vec3 out=cannon->GetVehicleTM().GetTranslation();
    const Vec3 axis=cannon->GetVehicleTM().GetColumn1().GetNormalizedSafe(FORWARD_DIRECTION);
    const float length=(out-turret->GetLocalTM(false).GetTranslation()).Dot(axis);
    const Vec3 pivot=out-axis*length;
    auto solution=[&](Vec3 origin,Vec3& target,float& rise,float radius,const Vec3* heading=nullptr,Vec3* predicted=nullptr) {
        const Vec3 hull=origin;
        for (float height : {3.f,4.5f,2.f,6.f})
        {
            target=center+up*height;
            if (heading) origin=FutureMuzzle(hull,*heading,pivot,length,target,shell);
            const Vec3 d=target-origin;
            const float range=d.GetLength2D();
            if (range<=blast+12.f || !shell.Aim(range,d.z,rise)) continue;
            const float pitch=(d.z+rise)/range;
            if (pitch>=-0.087f && pitch<=0.7f && HitsHq(*v,*hq,origin,target) &&
                TankLane(*v,*hq,origin,target,rise,radius))
            {
                if (predicted) *predicted=origin;
                return true;
            }
        }
        return false;
    };
    auto& search=t.search;
    auto& route=search.route;
    if (!t.driving)
    {
        DriveTo(*v,here,0.f);
        if (!search.Step(*mesh,here,sea,[&](const RidePoint& p) {
            Vec3 target;
            float rise=0;
            const Vec3 before=World(search.cells[search.cells[search.head].parent].p);
            const Vec3 heading=World(p)-before;
            Vec3 from;
            for (const RidePoint& bad:t.rejected) if (RideDistance(bad,p)<12.f) return 3;
            // The tank can stop a few metres short, so the cell before must have a shot too.
            if (!solution(before,target,rise,bore+0.2f,&heading) ||
                !solution(World(p),target,rise,bore+0.2f,&heading,&from)) return 3;
            // Avoid a slit that vanishes with normal braking error.
            const Vec3 side=(target-from).Cross(up).GetNormalizedSafe(FORWARD_DIRECTION)*1.5f;
            if (!ClearTankRay(from+side,target,*v,hq) || !ClearTankRay(from-side,target,*v,hq)) return 3;
            return TurretRisk(*v,from,t.turrets);
        },[&](const RidePoint& p) { return TankCanRoll(*v,*actor.GetEntity(),pos,World(p)); })) return true;
        if (route.empty())
        {
            const Vec3 facing=tank->GetWorldRotation().GetColumn1();
            WB_LOG(1,"[WarsBots] HQ TANK search actor=%u vehicle=%u pos=(%.1f,%.1f,%.1f) facing=(%.2f,%.2f) starts=%d cells=%d",
                   id,t.vehicle,pos.x,pos.y,pos.z,facing.x,facing.y,search.start,int(search.cells.size()));
            return end("no_position");
        }
        t.driving=true; t.progress=m_now; t.gap=1e6f;
        WB_LOG(1,"[WarsBots] HQ TANK drive actor=%u vehicle=%u from=(%.1f,%.1f,%.1f) starts=%d slope=%.2f waypoints=%d risk=%d goal=(%.1f,%.1f,%.1f)",
               id,t.vehicle,pos.x,pos.y,pos.z,search.start,search.slope,int(route.size()),search.risk,route.front()[0],route.front()[1],route.front()[2]);
    }
    if (!t.aiming)
    {
        // Skip a bend only after proving the whole shortcut is tank-wide.
        while (route.size()>1 && RideDistance(here,route.back())<3.f)
        { route.pop_back(); t.gap=1e6f; }
        while (route.size()>1 && RideDistance(here,route[route.size()-2])<14.f &&
               HqTank::Strip(*mesh,here,route[route.size()-2],sea,search.half,search.slope))
        { route.pop_back(); t.gap=1e6f; }
        const float gap=RideDistance(here,route.back());
        if (gap<t.gap-0.6f) { t.gap=gap; t.progress=m_now; }
        // Blocked just short of the position: aim from here. The aiming stage proves the shell's
        // lane itself and searches for another position when this one has none.
        const bool close=route.size()==1 && gap<6.f && m_now-t.progress>6.f;
        if (route.size()>1 || (gap>2.f && !close))
        {
            if (m_now-t.progress>6.f)
            {
                WB_LOG(1,"[WarsBots] HQ TANK stall actor=%u vehicle=%u pos=(%.1f,%.1f,%.1f) next=(%.1f,%.1f,%.1f) left=%d retry=%d path=%d type=%d",
                       id,t.vehicle,pos.x,pos.y,pos.z,route.back()[0],route.back()[1],route.back()[2],int(route.size()),t.retries+1,t.path,t.blocker);
                if (++t.retries>3) return end("stalled");
                t.progress=m_now; t.reverse=m_now+1.6f; t.gap=1e6f;
            }
            const Vec3 forward=tank->GetWorldRotation().GetColumn1();
            const bool backing=m_now<t.reverse;
            const Vec3 heading=backing ? -forward : (World(route.back())-pos).GetNormalizedSafe(forward);
            const Vec3 side=heading.Cross(up);
            const float desired=backing ? -2.f : gap<7.f || forward.Dot(heading)<0.75f ? 3.f : 7.f;
            t.path=PathClear;
            for (float offset : {-2.f,0.f,2.f})
            {
                const Vec3 start=pos+up+side*offset;
                t.path=std::max(t.path,TankPath(*v,*actor.GetEntity(),start,start+heading*(5.f+speed),t.blocker));
            }
            const Vec3 back=pos-forward*5.f;
            const RidePoint goal=backing ? RidePoint{back.x,back.y,back.z} : route.back();
            DriveTo(*v,goal,t.path==PathStop ? 0.f : t.path==PathSlow ? std::min(desired,3.f) : desired);
            return true;
        }
        DriveTo(*v,here,0.f);
        if (speed>=0.25f) return true;
        WB_LOG(1,"[WarsBots] HQ TANK position actor=%u vehicle=%u pos=(%.1f,%.1f,%.1f) speed=%.2f gap=%.1f",id,t.vehicle,pos.x,pos.y,pos.z,speed,gap);
        t.aiming=true; t.until=m_now+60.f; t.check=m_now; t.hold=m_now+15.f;
    }
    DriveTo(*v,here,0.f);
    // Stay registered until the last shell lands, so its hit is still attributed.
    if (t.shots>=3 || (t.shots && v->GetAmmoCount(ammo)<=0))
    {
        if (m_now-t.lastShot>std::min(params->lifetime,15.f)) return end("shells_spent");
        return true;
    }
    // The flying shell itself would block the lane. The gun needs 20 s to reload anyway.
    if (t.shots && m_now-t.lastShot<8.f) return true;
    const Vec3 muzzle=cannon->GetWorldTM().GetTranslation();
    if (!muzzle.IsValid() || (muzzle-pos).GetLength()>12.f) return end("bad_muzzle");
    Vec3 target;
    float rise=0;
    // The barrel can still face a wall on arrival. Turn from the pivot first,
    // but allow release only on the real muzzle path below.
    // Prefer an aim point that the whole shell can reach. A place that offers none
    // for 25 s is dropped and the search continues from here.
    const bool open=solution(muzzle,target,rise,bore+0.2f) || solution(muzzle,target,rise,bore);
    if (open || !fire->CanFire(true)) t.open=m_now;
    const Vec3 facing=tank->GetWorldRotation().GetColumn1();
    if ((!open && !solution(muzzle,target,rise,0.f) && !solution(pos,target,rise,0.f,&facing)) ||
        m_now-std::max(t.open,t.hold-15.f)>25.f)
    {
        WB_LOG(1,"[WarsBots] HQ TANK reject actor=%u vehicle=%u pos=(%.1f,%.1f,%.1f) open=%d shots=%d",id,t.vehicle,pos.x,pos.y,pos.z,int(open),t.shots);
        t.rejected.push_back(here);
        if (t.rejected.size()>3) return end("lane_blocked");
        search={}; route.clear(); t.aiming=t.driving=false; t.open=0; t.until=m_now+190.f;
        return true;
    }
    const Vec3 aim=target+up*rise;
    const Vec3 dir=(aim-muzzle).GetNormalizedSafe(FORWARD_DIRECTION);
    const Vec3 barrel=cannon->GetWorldTM().GetColumn1().GetNormalizedSafe(FORWARD_DIRECTION);
    WBI(aim,aim);
    m_locomotion.Look(actor,aim);
    AimTank(*v,actor,aim,dir,barrel);
    // Ask the fire mode where this trigger pull would really send the shell.
    auto* single=dynamic_cast<CSingle*>(fire);
    if (!single) return end("fire_mode");
    // Sample after both controllers and the rotation actions. Use the same
    // probable hit for position and direction as CSingle::Shoot does.
    const Vec3 hit=single->GetProbableHit(WEAPON_HIT_RANGE);
    const Vec3 origin=fire->GetFiringPos(hit);
    if (!origin.IsValid() || (origin-pos).GetLength()>12.f) return end("bad_muzzle");
    const Vec3 shot=fire->GetFiringDir(hit,origin);
    const auto& actual=cannon->GetWorldTM();
    const Vec3 tip=actual.GetTranslation();
    const Vec3 forward=actual.GetColumn1().GetNormalizedSafe(FORWARD_DIRECTION);
    const Vec3 wanted=(aim-origin).GetNormalizedSafe(FORWARD_DIRECTION);
    const float distance=(aim-origin).GetLength();
    const float error=(shot-wanted).GetLength()*distance;
    const float barrelError=(forward-(aim-tip).GetNormalizedSafe(FORWARD_DIRECTION)).GetLength()*(aim-tip).GetLength();
    // Give team mates near the HQ time to leave. Winning the match is worth more after that.
    const bool friends=FriendlyBlast(*rules,team,target,blast);
    if (t.check<=m_now)
    {
        WB_LOG(1,"[WarsBots] HQ TANK aim actor=%u hq=%u range=%.1f rise=%.2f barrelError=%.2f shotError=%.2f speed=%.2f ready=%d open=%d friends=%d target=(%.1f,%.1f,%.1f)",
               id,t.hq,distance,rise,barrelError,error,speed,int(fire->CanFire(true)),int(open),int(friends),target.x,target.y,target.z);
        t.check=m_now+10.f;
    }
    if (v->GetAmmoCount(ammo)<=0) return end("empty");
    if (!shot.IsValid() || !weapon->CanFire()) return true;
    const Vec3 impact=origin+shot*distance-up*rise;
    if (!HqTank::Ready(speed,barrelError,error,fire->CanFire(true),
        (!friends || m_now>t.hold) && HitsHq(*v,*hq,origin,impact) &&
        TankLane(*v,*hq,origin,impact,rise,bore))) return true;
    const float spread=single->GetSpread();
    const float inherited=single->GetFiringVelocity(shot).GetLength();
    const EntityId before=fire->GetProjectileId();
    const int rounds=v->GetAmmoCount(ammo);
    weapon->StartFire();
    weapon->StopFire();
    const EntityId projectile=fire->GetProjectileId();
    auto* round=g_pGame->GetWeaponSystem()->GetProjectile(projectile);
    if (!projectile || before==projectile || !round || round->GetOwnerId()!=id || round->GetHostId()!=t.vehicle)
        return end("fire_refused");
    Script::CallMethod(table,"WarsBotsTankShot",ScriptHandle(id),team,ScriptHandle(projectile));
    ++t.shots; t.lastShot=m_now; t.until=m_now+params->lifetime+10.f; t.check=m_now;
    pe_status_dynamics flight;
    if (round->GetEntity()->GetPhysics()) round->GetEntity()->GetPhysics()->GetStatus(&flight);
    const Vec3 course=flight.v.GetNormalizedSafe(FORWARD_DIRECTION);
    WB_LOG(1,"[WarsBots] HQ TANK fire actor=%u vehicle=%u hq=%u shot=%d projectile=%u ammo_before=%d ammo_after=%d from=(%.1f,%.1f,%.1f) target=(%.1f,%.1f,%.1f) speed=%.0f miss=%.1f barrelError=%.2f shotError=%.2f spread=%.3f inherited=%.3f",
           id,t.vehicle,t.hq,t.shots,projectile,rounds,v->GetAmmoCount(ammo),origin.x,origin.y,origin.z,
           target.x,target.y,target.z,flight.v.GetLength(),(course-wanted).GetLength()*distance,barrelError,error,spread,inherited);
    return true;
}
}
