#include "PortIncludes.h"
#define WB_BRAIN_BASE 6000
#include "BotBrainInternal.h"
#include "CryMPEngineAdapter.h"
#include "CryCommon/CryAction/ILevelSystem.h"
#include "CryCommon/Cry3DEngine/I3DEngine.h"

namespace WarsBots
{
bool BotBrain::PSTryBuy(BotInstance& bot,CPlayer& actor)
{
	CGameRules* rules=g_pGame?g_pGame->GetGameRules():nullptr;
	IEntity* rulesEntity=rules?rules->GetEntity():nullptr;
	IScriptTable* table=rulesEntity?rulesEntity->GetScriptTable():nullptr;
	if(!table || !gEnv || !gEnv->pScriptSystem)return false;
	IScriptSystem* ss=gEnv->pScriptSystem;
	const EntityId id=actor.GetEntityId();
	int pp=0;
	if(ss->BeginCall(table,"GetPlayerPP")) { ss->PushFuncParam(table); ss->PushFuncParam(ScriptHandle(id)); ss->EndCall(pp); }
	PsBuyInput in;
	const auto* tank=g_pGame->GetBotManager().TankPlan(rules->GetTeam(id));
	in.pp=tank ? tank->Spendable(id,pp) : pp;
	in.style=int(m_profile.style); in.skill=int(m_profile.skill);
	in.preferredRange=PickupRange(); in.hasPrimary=BotWeapons::HasPrimary(actor); in.alive=actor.GetHealth()>0;
	in.launcher=BotConfig::Get().launcher==1;
	const PsBuyPlan plan=ChoosePsBuy(in);
	if(!plan.buyPrimary)
	{
		WB_LOG(1,"[WarsBots] #%d PS BUY skip pp=%d style=%s range=%.0f primary=%d.",m_number,pp,
			BotProfile::StyleName(m_profile.style),in.preferredRange,in.hasPrimary?1:0);
		return false;
	}
	auto buy=[&](const char* item)->bool {
		if(!item)return false;
		if(!ss->BeginCall(table,"WarsBotsBuy"))return false;
		ss->PushFuncParam(table); ss->PushFuncParam(ScriptHandle(id)); ss->PushFuncParam(item);
		// X-192: WarsBotsBuy returns a Lua boolean; EndCall(int) leaves 0 on success (PP 100->25/50 in the demo
		// while ok=0), so the laser branch never ran. Read it as bool, like CanEnterVehicle does.
		bool ok=false; ss->EndCall(ok); return ok;
	};
	const bool primary=buy(plan.primary);
	if (primary) SetUpgradeTarget(0); // Re-score against the new inventory, without banning the old item.
	const bool laser=primary&&plan.buyLaser?buy(plan.laser):false;
	const bool ammo=primary&&plan.buyAmmo?buy(plan.ammo):false;
	const bool launcher=primary&&plan.buyLauncher?buy("rpg"):false;
	m_psBuys+=int(primary)+int(laser)+int(ammo)+int(launcher);
	if (plan.buyLauncher) WB_LOG(1,"[WarsBots] #%d LAUNCHER buy pp=%d ok=%d actor=%u.",m_number,pp,launcher?1:0,id);
	WB_LOG(1,"[WarsBots] #%d PS BUY pp=%d primary=%s price=%d ok=%d laser=%s ok=%d ammo=%s ok=%d actor=%u.",
		m_number,pp,plan.primary,plan.primaryPrice,primary?1:0,plan.buyLaser?plan.laser:"-",laser?1:0,
		plan.buyAmmo?plan.ammo:"-",ammo?1:0,id);
	(void)bot;
	return primary;
}


// DS-067d: doors are their own step so they can run before the capture goal without giving vehicles the same
// priority. Capture still runs before vehicles (unchanged); a door request never preempts capture movement.
bool BotBrain::UpdatePSDoors(BotInstance& bot,CPlayer& actor,float decisionTime)
{
	CGameRules* rules=g_pGame?g_pGame->GetGameRules():nullptr;
	if(!rules || BotMatch::Mode(*rules).Kind()!=BotGameModeKind::PowerStruggle)return false;
	if (BotConfig::Get().psDoors!=1) return false;
	if (m_now<m_nextDoorUse) return false;
	const EntityId id=actor.GetEntityId();
	const Vec3 feet=actor.GetEntity()->GetWorldPos();
	m_nextDoorUse=m_now+0.25f; // bound the 10 Hz proximity scan even when no door opens (C145 note)
	SEntityProximityQuery query; query.box=AABB(feet-Vec3(5,5,3),feet+Vec3(5,5,3)); gEnv->pEntitySystem->QueryProximity(query);
	for (int i=0;i<query.nCount;++i)
	{
		IEntity* e=query.pEntities[i]; if(!e || e->IsHidden())continue;
		const char* cls=e->GetClass()?e->GetClass()->GetName():""; if(std::strcmp(cls,"Door"))continue;
		IScriptTable* dt=e->GetScriptTable(); if(!dt)continue;
		int action=-1; dt->GetValue("action",action); if(action==1)continue; // DOOR_OPEN
		auto used=m_doorUsed.find(e->GetId()); if(used!=m_doorUsed.end() && m_now<used->second)continue;
		const Vec3 to=e->GetWorldPos()-feet; if(to.GetLengthSquared2D()>25.0f)continue;
		bool ahead=false;
		if (m_meshPathActive && m_pathIndex<m_path.size())
		{
			const Vec3 seg=m_path[m_pathIndex]-feet; const float len2=seg.GetLengthSquared2D();
			if (len2>0.01f) { const float t=clamp_tpl(to.Dot(seg)/len2,0.f,1.f); const Vec3 on=feet+seg*t; ahead=t>0.1f && (e->GetWorldPos()-on).GetLength2D()<=3.0f; }
			AABB box; e->GetLocalBounds(box);
			if (ahead && box.min.x<box.max.x && box.min.y<box.max.y)
			{
				const Matrix34 toDoor=e->GetWorldTM().GetInverted();
				Vec3 from=toDoor*feet;
				bool through=false;
				for (size_t k=m_pathIndex;k<m_path.size() && k<m_pathIndex+3 && !through;++k)
				{
					const Vec3 next=toDoor*m_path[k];
					through=WarsBots::SegmentCrossesDoor(from.x,from.y,next.x,next.y,box.min.x,box.min.y,box.max.x,box.max.y);
					from=next;
				}
				ahead=through;
			}
		}
		else { const Vec3 fwd=actor.GetEntity()->GetWorldRotation().GetColumn1(); ahead=fwd.Dot(to.GetNormalizedSafe(fwd))>=0.2f; }
		if(!ahead) { WB_LOG(2,"[WarsBots] #%d PS DOOR skip entity=%u actor=%u reason=ahead dist=%.2f.",m_number,e->GetId(),id,to.GetLength()); continue; }
		// DS-054: Door:OnUsed is the client use path (self.server:SvRequestOpen RMI at Door.lua:356); from the server
		// it hits the client RMI dispatcher ("not a client"). Call the stock server handler Door:Open(user, DOOR_OPEN)
		// directly: Door.lua:523-524 "this is only safe to be called from server", :565/:572 allClients broadcast.
		Script::CallMethod(dt,"Open",actor.GetEntity()->GetScriptTable(),1);
		int post=-1; dt->GetValue("action",post);
		const Vec3 doorPos=e->GetWorldPos();
		m_doorUsed[e->GetId()]=m_now+2.0f;
		WB_LOG(1,"[WarsBots] #%d PS DOOR open entity=%u actor=%u pre=%d post=%d dist=%.2f actorPos=(%.2f,%.2f,%.2f) doorPos=(%.2f,%.2f,%.2f).",
			m_number,e->GetId(),id,action,post,(doorPos-feet).GetLength(),feet.x,feet.y,feet.z,doorPos.x,doorPos.y,doorPos.z);
		break;
	}
	return false; // never preempts capture in the same tick
}

bool DriverAllowed(CGameRules& rules, IEntity& e, EntityId id)
{
    bool ok=false;
    auto* ss=gEnv->pScriptSystem;
    auto* rt=rules.GetEntity()->GetScriptTable();
    auto* vt=e.GetScriptTable();
    if (rt && vt && ss && ss->BeginCall(rt,"CanEnterVehicle"))
    {
        ss->PushFuncParam(rt); ss->PushFuncParam(vt); ss->PushFuncParam(ScriptHandle(id));
        ss->EndCall(ok);
    }
    return ok;
}

bool DriveTo(IVehicle& v,const RidePoint& goal,float speed)
{
    CMovementRequest request;
    request.SetMoveTarget(Vec3(goal[0],goal[1],goal[2]));
    request.SetDesiredSpeed(speed);
    return v.GetMovement() && v.GetMovement()->RequestMovement(request);
}
bool LocalShoreRange()
{
    const auto& cfg=BotConfig::Get();
    if (!gEnv->pSystem->IsDedicated() || !gEnv->bServer) return false;
    auto* fw=g_pGame->GetIGameFramework();
    if (!fw || !CryMPEngineAdapter::LocalExportGate(fw,true,cfg.gateOpen,false)) return false;
    auto* level=fw->GetILevelSystem()->GetCurrentLevel();
    const char* name=level && level->GetLevelInfo() ? level->GetLevelInfo()->GetName() : nullptr;
    auto* mode=gEnv->pConsole->GetCVar("sv_gamerules");
    return name && (!_stricmp(name,"multiplayer/ps/shore") || !_stricmp(name,"shore")) &&
        mode && !_stricmp(mode->GetString(),"PowerStruggle");
}
namespace {
bool RangeEnabled()
{
    const auto& cfg=BotConfig::Get();
    return cfg.qaDrive96>=1 && cfg.qaDrive96<=5 && cfg.psVehicles==1 && LocalShoreRange();
}
}

// Dedicated four-bot fixture. Use two US slots so the base defences stay
// live without targeting the swimmers. Place once before recording. All
// subsequent motion, including a failed recovery, uses the regular executor.
bool BotBrain::MotionRange(CPlayer& actor,float dt)
{
    const int mode=BotConfig::Get().qaMotion;
    if (mode<1 || mode>6 || !LocalShoreRange() || actor.GetLinkedVehicle()) return false;
    if (m_number!=2 && m_number!=4) return true;
    const float clock=gEnv->pTimer->GetCurrTime();
    if (clock<52.f) return true;
    const bool hull=m_number==2 && mode==6;
    const bool ladder=m_number==2 && !hull;
    const bool queue=ladder && (mode==4 || mode==5);
    const char* fixture=hull ? "hull" : !ladder ? "shore" : mode==5 ? "wait14" : mode==4 ? "queue14" :
        mode==2 ? "ladder14" : mode==3 ? "ladder12" : "ladder";
    if (!m_motionPhase)
    {
        if (clock>=53.f) return true;
        IActorIteratorPtr actors=g_pGame->GetIGameFramework()->GetIActorSystem()->CreateActorIterator();
        while (IActor* other=actors->Next())
        {
            auto* player=CPlayer::FromIActor(other);
            if (player && !player->IsWarsBotActor()) return false;
        }
        const Vec3 start=hull ? Vec3(2087.774f,1895.64f,98.09f) : !ladder ? Vec3(2085.63f,1769.67f,97.56f) :
            mode==5 ? Vec3(2115.418f,1881.034f,90.125f) :
            mode==4 ? Vec3(2119.76f,1881.04f,90.125f) :
            mode==2 ? Vec3(2116.25f,1882.14f,89.57f) :
            mode==3 ? Vec3(2115.93f,1879.69f,90.12f) : Vec3(2116.212f,1879.691f,90.125f);
        actor.GetEntity()->SetWorldTM(Matrix34::Create(Vec3(1,1,1),actor.GetEntity()->GetWorldRotation(),start));
        m_motionPhase=1;
        return true;
    }
    if (clock<53.f || m_motionPhase==3) return true;
    const Vec3 feet=actor.GetEntity()->GetWorldPos();
    if (m_motionPhase==1)
    {
        WB_LOG(1,"[WarsBots] MOTION start actor=%u case=%s pos=(%.3f,%.3f,%.3f)",actor.GetEntityId(),fixture,feet.x,feet.y,feet.z);
        if (ladder)
        {
            const float p[3]={feet.x,feet.y,feet.z};
            float local[3]={}, broad[3]={};
            auto* mesh=CurrentNavMesh();
            const bool nearMesh=mesh && mesh->Project(p,local,0.5f,1.f,2.f);
            const bool found=mesh && mesh->Project(p,broad);
            WB_LOG(1,"[WarsBots] MOTION projection actor=%u case=%s local=%d broad=%d point=(%.3f,%.3f,%.3f)",
                actor.GetEntityId(),fixture,int(nearMesh),int(found),broad[0],broad[1],broad[2]);
        }
        m_motionPhase=2;
        if (ladder && !queue) m_trapResort.Begin(feet.x,feet.y,m_now);
    }
    else if (ladder && !queue && !m_trapResort.Active())
    {
        m_locomotion.Stop(actor);
        m_motionPhase=3;
        return true;
    }
    Change(State::SEARCHING_ENEMY);
    if (queue)
    {
        // ridesrepeatc9 L5487 (walk and release), or boardC0 L752
        // (keep the rejected slot to isolate alignment and waiting).
        const float walk[3]={2121.59f,1881.27f,90.16f};
        const float rejected[3]={2113.84f,1881.63f,90.16f};
        const float* wanted=mode==5 ? rejected : walk;
        const float from[3]={feet.x,feet.y,feet.z};
        float slot[3];
        auto* mesh=CurrentNavMesh();
        const auto move=mesh ? LadderQueueLanding(*mesh,from,wanted,slot) : LadderQueueMove::Wait;
        if (move==LadderQueueMove::Wait || (mode==5 && move!=LadderQueueMove::Align))
        {
            m_locomotion.Stop(actor);
            return true;
        }
        const Vec3 post(slot[0],slot[1],slot[2]), release(2117.6f,1880.62f,90.16f);
        if (m_motionPhase==2 && move==LadderQueueMove::Slot && (post-feet).GetLengthSquared2D()<=.36f)
        {
            WB_LOG(1,"[WarsBots] MOTION release actor=%u slot=(%.2f,%.2f,%.2f)",actor.GetEntityId(),post.x,post.y,post.z);
            m_motionPhase=4;
        }
        const Vec3 dest=m_motionPhase==2 || move==LadderQueueMove::Align ? post : release;
        m_intent.meshPath=true;
        m_intent.arrive=move==LadderQueueMove::Align ? .10f : .5f;
        WBI_MOVETO(dest,Vec3(2116.12f,1880.62f,91.36f));
        m_intent.queueAlign=move==LadderQueueMove::Align;
        WBI(gait,BotGait::Walk);
        ExecuteIntent(actor,dt);
        return true;
    }
    // deckBrake run-03 #2. Exercise the normal probe timer and path search.
    const Vec3 goal=hull ? Vec3(1968.99f,1535.72f,100.57f) :
        ladder ? Vec3(2115.5f,1879.9f,90.16f) : Vec3(2135.32f,1482.51f,111.06f);
    const Vec3 step=ladder ? goal : Steer(feet,goal,hull ? 689 : 344);
    m_intent.meshPath=ladder || m_meshPathActive;
    WBI_MOVETO(step,step+Vec3(0,0,1.2f));
    if (!ladder) TravelGait((goal-feet).GetLength());
    ExecuteIntent(actor,dt);
    return true;
}

bool BotBrain::DriveRange(CPlayer& actor,float dt)
{
    if (!RangeEnabled()) return false;
    // Controlled fixtures on the isolated dedicated server, after the round restart.
    const int mode=BotConfig::Get().qaDrive96;
    if (m_number==1 && mode==3 && !m_rangeDone && gEnv->pTimer->GetCurrTime()>=52.f && !actor.GetLinkedVehicle())
    {
        if (!m_rangeStarted)
        {
            m_rangeStarted=true;
            actor.GetEntity()->SetWorldTM(Matrix34::Create(Vec3(1,1,1),actor.GetEntity()->GetWorldRotation(),Vec3(1971,1445,100.8f)));
            WB_LOG(1,"[WarsBots] RANGE pedestrian actor=%u hp=%d",actor.GetEntityId(),actor.GetHealth());
        }
        g_pGame->GetBotManager().ForEachBot([&](const BotInstance& b){
            auto* car=b.GetActor() ? b.GetActor()->GetLinkedVehicle() : nullptr;
            if (!car || !b.Brain().m_ride.yieldSince) return;
            const float distance=(car->GetEntity()->GetWorldPos()-actor.GetEntity()->GetWorldPos()).GetLength2D();
            if (car->GetStatus().vel.GetLength()>0.35f || distance>18.f) { m_rangeStopped=0; return; }
            if (!m_rangeStopped) m_rangeStopped=m_now;
            if (m_now-m_rangeStopped<1.f) return;
            WB_LOG(1,"[WarsBots] RANGE clear actor=%u vehicle=%u hp=%d gap=%.2f",actor.GetEntityId(),car->GetEntityId(),actor.GetHealth(),distance);
            actor.GetEntity()->SetWorldTM(Matrix34::Create(Vec3(1,1,1),actor.GetEntity()->GetWorldRotation(),Vec3(1981,1445,100.8f)));
            m_rangeDone=true;
        });
    }
    if (m_number!=2 || m_rangeDone || gEnv->pTimer->GetCurrTime()<52.f) return true;
    auto* rules=g_pGame->GetGameRules();
    if (!rules || actor.GetLinkedVehicle()) return true;
    if (!m_rangeStarted)
    {
        m_rangeStarted=true;
        if (mode==4 || mode==5)
        {
            // Do not relocate anything while a human player is connected.
            IActorIteratorPtr actors=g_pGame->GetIGameFramework()->GetIActorSystem()->CreateActorIterator();
            while (IActor* other=actors->Next())
            {
                auto* player=CPlayer::FromIActor(other);
                if (player && !player->IsWarsBotActor()) { m_rangeDone=true; return true; }
            }
        }
        if (mode==4)
        {
            auto* system=g_pGame->GetIGameFramework()->GetIVehicleSystem();
            auto* parked=system ? system->GetVehicle(1245) : nullptr;
            bool empty=parked && !parked->IsDestroyed() && parked->GetStatus().vel.GetLength()<0.5f;
            for (unsigned i=1;empty && i<=parked->GetSeatCount();++i)
            {
                auto* seat=parked->GetSeatById(i);
                empty=seat && !seat->GetPassenger();
            }
            if (!empty) { m_rangeDone=true; WB_LOG(1,"[WarsBots] RANGE failed reason=no_fixture"); return true; }
            parked->GetEntity()->SetWorldTM(Matrix34::Create(Vec3(1,1,1),Quat(IDENTITY),Vec3(1971,1445,100.35f)));
            WB_LOG(1,"[WarsBots] RANGE parked obstacle=%u",parked->GetEntityId());
        }
        const Vec3 start=mode==5 ? Vec3(2080.7f,1868.5f,98.8f) : Vec3(1978.66f,1534.48f,101.5f);
        actor.GetEntity()->SetWorldTM(Matrix34::Create(Vec3(1,1,1),actor.GetEntity()->GetWorldRotation(),start));
        WB_LOG(1,"[WarsBots] RANGE start actor=%u mode=%d",actor.GetEntityId(),BotConfig::Get().qaDrive96);
        return true;
    }
    PsCapturePoint bunker;
    if (mode==5) { bunker.id=243; bunker.x=2291.75f; bunker.y=1535.50f; bunker.z=101.06f; }
    else { bunker.id=96; bunker.x=1963.5f; bunker.y=1310.12f; bunker.z=117.77f; }
    if (!TryRide(actor,*rules,bunker,dt,true))
    {
        WB_LOG(1,"[WarsBots] RANGE failed actor=%u reason=boarding",actor.GetEntityId());
        m_rangeDone=true;
    }
    return true;
}

bool BotBrain::DriveRide(CPlayer& actor)
{
    IVehicle* v=actor.GetLinkedVehicle();
    if (!v || v->GetEntityId()!=m_ride.vehicle)
    {
        if (m_ride.boarded)
        {
            WB_LOG(1,"[WarsBots] RIDE detached actor=%u vehicle=%u target=%d arrived=%d requested=%d",actor.GetEntityId(),m_ride.vehicle,m_ride.target,int(m_ride.arrived),int(m_ride.exitRequested));
            if (m_rangeStarted) m_rangeDone=true;
            m_ride={}; m_nextVehicle=m_now+20.f; m_nextRepath=0; m_nextPsCapture=0;
        }
        return false;
    }
    auto* seat=v->GetSeatForPassenger(actor.GetEntityId());
    if (!seat || seat->IsDriver()==bool(m_ride.driver)) { m_ride={}; return false; }
    const Vec3 pos=v->GetEntity()->GetWorldPos();
    float left=m_ride.Remaining({pos.x,pos.y,pos.z});
    float alignment=1.f;
    if (m_ride.plan.boat && !m_ride.driver)
    {
        Vec3 front=v->GetEntity()->GetWorldRotation().GetColumn1();
        front.z=0.f;
        const RidePoint& goal=m_ride.plan.end;
        const Vec3 course(goal[0]-pos.x,goal[1]-pos.y,0.f);
        const float scale=front.GetLength()*course.GetLength();
        if (scale>0.01f) alignment=front.Dot(course)/scale;
    }
    if (!m_ride.boarded)
    {
        m_ride.Board(m_now,left,alignment);
        WB_LOG(1,"[WarsBots] RIDE %s actor=%u vehicle=%u boat=%d remaining=%.1f driver=%u bent=%d extended=%d",m_ride.driver?"passenger":"driving",actor.GetEntityId(),m_ride.vehicle,int(m_ride.plan.boat),left,m_ride.driver,int(m_ride.plan.bent),int(m_ride.plan.extended));
    }
    CGameRules* rules=g_pGame->GetGameRules();
    const bool range=m_rangeStarted && RangeEnabled();
    const auto* order=rules && !range ? PSTeamOrder(actor.GetEntityId(),rules->GetTeam(actor.GetEntityId()),*rules) : nullptr;
    const bool valid=BotConfig::Get().psVehicles==1 && (range || (order && !order->hold && order->target==m_ride.target)) && !v->IsDestroyed();
    const float speed=v->GetStatus().vel.GetLength();
    if (m_ride.driver)
    {
        // Only the driver issues movement requests. Passengers follow the actual
        // driver's state, even if a different player takes over this vehicle.
        bool continuing=false;
        g_pGame->GetBotManager().ForEachBot([&](const BotInstance& b){
            const auto& ride=b.Brain().m_ride;
            if (b.GetActor() && b.GetActor()->GetEntityId()==m_ride.driver && b.GetActor()->GetHealth()>0 &&
                ride.vehicle==m_ride.vehicle && !ride.driver && b.GetActor()->GetLinkedVehicle()==v)
            {
                // A boat driver can refine the landing at boarding time.
                if (ride.plan.boat && m_ride.plan.boat && ride.target==m_ride.target)
                {
                    m_ride.plan=ride.plan;
                    left=m_ride.Remaining({pos.x,pos.y,pos.z});
                }
                continuing=!ride.stopping;
            }
        });
        if (!valid || !continuing) m_ride.stopping=true;
        if (m_ride.CanExit(m_now,speed))
        {
            m_ride.arrived=valid && left<=8.f;
            m_ride.nextExit=m_now+1.f;
            m_ride.exitRequested |= seat->Exit(false,false);
        }
        return true;
    }
    if (valid && m_now-m_ride.since<2.5f)
    {
        bool waiting=false;
        g_pGame->GetBotManager().ForEachBot([&](const BotInstance& b){
            const auto& ride=b.Brain().m_ride;
            if (ride.driver==actor.GetEntityId() && ride.vehicle==m_ride.vehicle && !ride.boarded &&
                b.GetActor() && b.GetActor()->GetHealth()>0) waiting=true;
        });
        if (waiting) { DriveTo(*v,m_ride.plan.end,0.f); return true; }
    }
    const bool wasStopping=m_ride.stopping;
    if (valid && !wasStopping && !m_ride.plan.boat && m_now-m_ride.since<50.f)
    {
        Vec3 front=v->GetEntity()->GetWorldRotation().GetColumn1();
        front.z=0.f;
        front.NormalizeSafe(FORWARD_DIRECTION);
        if (m_now<m_ride.reverseUntil || v->GetStatus().vel.Dot(front)<-0.5f) front=-front;
        const Vec3 side(-front.y,front.x,0.f);
        EntityId danger=0;
        IActorIteratorPtr actors=g_pGame->GetIGameFramework()->GetIActorSystem()->CreateActorIterator();
        while (IActor* other=actors->Next())
        {
            CPlayer* player=CPlayer::FromIActor(other);
            if (!player || player==&actor || player->GetHealth()<=0 || player->GetLinkedVehicle() ||
                player->GetEntity()->IsHidden() || player->GetSpectatorMode()!=CActor::eASM_None) continue;
            const Vec3 delta=player->GetEntity()->GetWorldPos()-pos;
            if (delta.GetLengthSquared()>35.f*35.f) continue;
            pe_status_dynamics motion;
            auto* physics=player->GetEntity()->GetPhysics();
            const Vec3 velocity=physics && physics->GetStatus(&motion) ? motion.v : Vec3(0.f,0.f,0.f);
            if (PedestrianConflict(delta.Dot(front),delta.Dot(side),delta.z,std::max(speed,m_ride.brakeSpeed),velocity.Dot(front),velocity.Dot(side)))
            { danger=player->GetEntityId(); break; }
        }
        const bool yielding=m_ride.yieldSince!=0;
        if (m_ride.BrakeForPedestrian(m_now,danger!=0))
        {
            if (!yielding) m_ride.brakeSpeed=speed;
            if (!yielding) WB_LOG(1,"[WarsBots] RIDE brake vehicle=%u pedestrian=%u speed=%.2f",m_ride.vehicle,danger,speed);
            DriveTo(*v,m_ride.Aim(),0.f);
            return true;
        }
        if (m_ride.stopping) WB_LOG(1,"[WarsBots] RIDE stop vehicle=%u target=%d reason=pedestrian left=%.1f",m_ride.vehicle,m_ride.target,left);
    }
    const bool turning=m_ride.launchTurn;
    m_ride.Observe(m_now,left,valid,alignment,v->GetStatus().vel.GetLength2D());
    if (!turning && m_ride.launchTurn)
        WB_LOG(1,"[WarsBots] RIDE launch_turn vehicle=%u target=%d initial=%.2f alignment=%.2f left=%.1f speed=%.2f",m_ride.vehicle,m_ride.target,m_ride.launchAlignment,alignment,left,speed);
    if (!wasStopping && m_ride.stopping && !m_ride.yieldSince)
        WB_LOG(1,"[WarsBots] RIDE stop vehicle=%u target=%d reason=%s left=%.1f pos=(%.1f,%.1f,%.1f)",
            m_ride.vehicle,m_ride.target,!valid ? "invalid" : m_ride.arrived ? "arrived" :
            m_now-m_ride.since>50.f ? "timeout" : "stalled",left,pos.x,pos.y,pos.z);
    if (!m_ride.stopping)
    {
        RidePoint aim=m_ride.Aim();
        const bool tracking=!m_ride.plan.boat && (!range || BotConfig::Get().qaDrive96!=2);
        if (range && m_now>=m_rangeTrace)
        {
            WB_LOG(1,"[WarsBots] RANGE sample vehicle=%u pos=(%.2f,%.2f,%.2f) speed=%.2f left=%.2f side=%d",
                m_ride.vehicle,pos.x,pos.y,pos.z,speed,left,m_ride.side);
            if (BotConfig::Get().qaDrive96==4)
            {
                auto* parked=gEnv->pEntitySystem->GetEntity(1245);
                if (parked)
                {
                    const Vec3 p=parked->GetWorldPos();
                    WB_LOG(1,"[WarsBots] RANGE obstacle vehicle=%u pos=(%.2f,%.2f,%.2f) gap=%.2f",m_ride.vehicle,p.x,p.y,p.z,(p-pos).GetLength2D());
                }
            }
            m_rangeTrace=m_now+0.4f;
        }
        const float desired=RideDistance({pos.x,pos.y,pos.z},aim)<16.f ? 4.f : (m_ride.plan.boat ? 11.f : 10.f);
        if (tracking) aim=m_ride.LookAhead({pos.x,pos.y,pos.z},speed);
        Vec3 heading(aim[0]-pos.x,aim[1]-pos.y,0.f);
        heading.NormalizeSafe(FORWARD_DIRECTION);
        Vec3 side(-heading.y,heading.x,0.f);
        auto clear=[&](const Vec3& delta)
        {
            for (float height : {0.9f,0.45f})
            for (float offset : {0.f,-1.15f,1.15f})
            {
                ray_hit hit;
                if (gEnv->pPhysicalWorld->RayWorldIntersection(pos+Vec3(0,0,height)+side*offset,delta,
                    ent_static|ent_rigid|ent_sleeping_rigid|ent_living,rwi_stop_at_pierceable|rwi_colltype_any,
                    &hit,1,v->GetEntity()->GetPhysics(),actor.GetEntity()->GetPhysics())) return false;
            }
            return true;
        };
        bool blocked=false;
        if (!m_ride.plan.boat && gEnv->pPhysicalWorld && left>10.f)
        {
            auto* mesh=CurrentNavMesh();
            const float from[]={pos.x,pos.y,pos.z};
            auto usable=[&](const Vec3& delta,RidePoint& via)
            {
                const float q[]={pos.x+delta.x,pos.y+delta.y,pos.z};
                return mesh && mesh->Project(q,via.data(),0.8f,2.f,2.f) &&
                    mesh->RayClear(from,via.data()) && clear(delta) &&
                    gEnv->p3DEngine && via[2]>=gEnv->p3DEngine->GetWaterLevel()+0.25f;
            };
            if (m_now-m_ride.progressAt>2.5f && (!m_ride.reversed || m_now<m_ride.reverseUntil))
            {
                Vec3 front=v->GetEntity()->GetWorldRotation().GetColumn1();
                front.z=0.f;
                front.NormalizeSafe(heading);
                side=Vec3(-front.y,front.x,0.f);
                RidePoint rear;
                const bool starting=!m_ride.reversed;
                if (m_ride.Reverse(m_now,speed,usable(front*(-6.f),rear)))
                {
                    if (starting) WB_LOG(1,"[WarsBots] RIDE reverse vehicle=%u target=%d left=%.1f",m_ride.vehicle,m_ride.target,left);
                    // Native wheeled steering flips both vectors for negative speed.
                    if (DriveTo(*v,{pos.x+front.x*5.f,pos.y+front.y*5.f,pos.z},-3.f)) return true;
                }
                side=Vec3(-heading.y,heading.x,0.f);
            }
            if (m_now<m_ride.bypassUntil)
            {
                const Vec3 offset(m_ride.bypass[0]-pos.x,m_ride.bypass[1]-pos.y,0.f);
                RidePoint via;
                if (offset.GetLength()>3.f && offset.Dot(heading)>0.f && usable(offset,via) &&
                    DriveTo(*v,via,4.f)) return true;
                m_ride.bypassUntil=0;
            }
        }
        if (!m_ride.plan.boat && left>10.f && gEnv->pPhysicalWorld && (!clear(heading*(speed>5.f ? 15.f : 11.f)) || (m_ride.reversed && m_now<m_ride.keepSideUntil)))
        {
            blocked=true;
            auto* mesh=CurrentNavMesh();
            const float from[]={pos.x,pos.y,pos.z};
            const float preferred=m_now<m_ride.keepSideUntil && m_ride.side<0 ? -5.f : 5.f;
            for (float shift : {preferred,-preferred,preferred*1.6f,-preferred*1.6f})
            {
                const Vec3 delta=heading*(speed>5.f ? 12.f : 8.f)+side*shift;
                const float q[]={pos.x+delta.x,pos.y+delta.y,pos.z};
                RidePoint via;
                if (!mesh || !mesh->Project(q,via.data(),0.8f,2.f,2.f) ||
                    !mesh->RayClear(from,via.data()) || !clear(delta)) continue;
                if (gEnv->p3DEngine && via[2]<gEnv->p3DEngine->GetWaterLevel()+0.25f) continue;
                m_ride.side=shift>0.f ? 1 : -1;
                m_ride.keepSideUntil=m_now+2.f;
                m_ride.bypass=via;
                m_ride.bypassUntil=m_now+3.f;
                aim=via; blocked=false; break;
            }
        }
        if (DriveTo(*v,aim,blocked ? 0.f : (m_now<m_ride.keepSideUntil ? 4.f : desired)) || m_now-m_ride.since<3.f) return true;
        WB_LOG(1,"[WarsBots] RIDE stop vehicle=%u target=%d reason=request_failed left=%.1f",m_ride.vehicle,m_ride.target,left);
        m_ride.stopping=true;
    }
    DriveTo(*v,m_ride.plan.end,0.f);
    if (m_ride.CanExit(m_now,speed))
    {
        m_ride.nextExit=m_now+1.f;
        const bool ok=seat->Exit(false,false);
        m_ride.exitRequested |= ok;
        WB_LOG(1,"[WarsBots] RIDE exit_request actor=%u vehicle=%u remaining=%.1f speed=%.1f ok=%d",actor.GetEntityId(),m_ride.vehicle,left,speed,int(ok));
    }
    return true;
}

namespace
{
constexpr float rideRadius=36.f;
bool RideBoat(const char* cls)
{
    return !std::strcmp(cls,"US_smallboat") || !std::strcmp(cls,"Civ_speedboat");
}

// Keep the real choice and the read-only sample on the same physical checks.
RidePlan CheckRide(const NavMeshCore& mesh,CPlayer& actor,IEntity& e,const Vec3& pos,
                   const RidePoint& goal,bool boat,float sea,RideAudit* audit,BoatOpening* watch=nullptr)
{
    const Vec3 p=e.GetWorldPos();
    const RidePoint feet={pos.x,pos.y,pos.z};
    auto deep=[&](const RidePoint& q){
        ray_hit hit;
        return !gEnv->pPhysicalWorld->RayWorldIntersection(Vec3(q[0],q[1],sea+0.25f),Vec3(0,0,-1.55f),
            ent_terrain|ent_static|ent_rigid|ent_sleeping_rigid,rwi_stop_at_pierceable|rwi_colltype_any,&hit,1,e.GetPhysics(),actor.GetEntity()->GetPhysics());
    };
    const Vec3 forward=e.GetWorldRotation().GetColumn1();
    auto plan=PlanRide(mesh,feet,{p.x,p.y,p.z},goal,boat,sea,deep,forward.x,forward.y,audit);
    if (boat && (plan.saving>0.f || (audit && audit->drop)) && (p-pos).GetLength()>4.5f)
    {
        const auto bounds=WaterQueryBounds(sea-pos.z);
        const auto& board=plan.saving>0.f ? plan.board : audit->board;
        if (!mesh.RayClear(feet.data(),board.data(),&bounds))
        {
            if (watch && plan.saving>0.f) watch->Blocked(plan.board);
            if (audit) { audit->reason="board_ray"; audit->drop=false; }
            return {};
        }
    }
    return plan;
}

void LogBoat(EntityId actor,int team,EntityId vehicle,float gap,bool sub,const char* gate,
             int target,float distance,const RideAudit& a)
{
    WB_LOG(1,"[WarsBots] RIDE nearby actor=%u team=%d vehicle=%u gap=%.1f sub=%d cooldown=%d gate=%s target=%d distance=%.1f route=%s drop=%d saving=%.2f shallow=%d overhead=%d narrow=%d blocked=%d",
        actor,team,vehicle,gap,int(sub),int(!std::strcmp(gate,"cooldown")),gate,target,distance,a.reason,
        int(a.drop),a.saving,int(a.shallow),int(a.overhead),int(a.narrow),int(a.blocked));
}
}

bool BotBrain::AvailableDriver(CGameRules& rules,IVehicle& vehicle,EntityId id)
{
    auto* seat=vehicle.GetSeatById(1);
    if (!seat || !seat->IsDriver() || seat->IsLocked() || seat->GetPassenger() || vehicle.GetStatus().vel.GetLength()>1.f) return false;
    bool reserved=false;
    g_pGame->GetBotManager().ForEachBot([&](const BotInstance& b){
        if (b.GetActor() && b.GetActor()->GetHealth()>0 && b.Brain().m_ride.vehicle==vehicle.GetEntityId()) reserved=true;
    });
    return !reserved && DriverAllowed(rules,*vehicle.GetEntity(),id);
}

// Sample outside TryRide: sub exit, combat or cooldown can skip selection entirely.
// A free driver's seat does not imply a navigable crossing or a useful route.
void BotBrain::TraceNearbyBoat(CPlayer& actor)
{
    auto* rules=g_pGame->GetGameRules();
    auto* vehicles=g_pGame->GetIGameFramework()->GetIVehicleSystem();
    if (!rules || !vehicles || !BotMatch::IsPowerStruggle(*rules)) return;
    const EntityId id=actor.GetEntityId();
    const Vec3 pos=actor.GetEntity()->GetWorldPos();
    m_nextBoatTrace=m_now+1.f;
    const auto* mesh=CurrentNavMesh();
    // Never call PSTeamOrder here. It can tick the commander. Use the bot's
    // last resolved order and mark absent data explicitly.
    const PsCapturePoint* point=nullptr;
    for (const auto& p:m_psPoints)
        if (p.id==m_psTarget && p.hasDestination) { point=&p; break; }
    auto it=vehicles->CreateVehicleIterator();
    while (IVehicle* v=it->Next())
    {
        IEntity* e=v->GetEntity();
        if (!e || e->IsHidden() || !e->GetClass() || v->IsDestroyed() || !RideBoat(e->GetClass()->GetName())) continue;
        const float gap=(e->GetWorldPos()-pos).GetLength();
        if (gap>rideRadius || !AvailableDriver(*rules,*v,id)) continue;
        RideAudit audit;
        audit.reason=point ? "no_mesh" : "no_target";
        float distance=-1.f;
        if (point && mesh && mesh->Ready() && gEnv->p3DEngine && gEnv->pPhysicalWorld)
        {
            const RidePoint goal={point->x,point->y,point->z};
            distance=RideDistance({pos.x,pos.y,pos.z},goal);
            CheckRide(*mesh,actor,*e,pos,goal,true,gEnv->p3DEngine->GetWaterLevel(),&audit);
        }
        LogBoat(id,rules->GetTeam(id),e->GetId(),gap,m_subSwim,m_boatGate,m_psTarget,distance,audit);
    }
}

bool BotBrain::TryRide(CPlayer& actor,CGameRules& rules,const PsCapturePoint& point,float dt,bool range)
{
    if (m_boatGate) m_boatGate="no_system";
    auto* mesh=CurrentNavMesh();
    if (!mesh || !mesh->Ready() || !gEnv->p3DEngine || !gEnv->pPhysicalWorld || actor.GetLinkedVehicle()) return false;
    const Vec3 pos=actor.GetEntity()->GetWorldPos();
    const RidePoint feet={pos.x,pos.y,pos.z}, goal={point.x,point.y,point.z};
    const EntityId id=actor.GetEntityId();
    auto* vehicles=g_pGame->GetIGameFramework()->GetIVehicleSystem();
    if (!vehicles) return false;
    using Opening=BoatOpening::Event;
    Opening opening=Opening::None;
    if (!range && !m_ride.vehicle && m_now<m_nextVehicle && RideDistance(feet,goal)>=90.f)
    {
        opening=m_boatOpening.Poll(m_blackboard.swimming,[&](const RidePoint& board) {
            const auto bounds=WaterQueryBounds(gEnv->p3DEngine->GetWaterLevel()-pos.z);
            return mesh->RayClear(feet.data(),board.data(),&bounds);
        });
    }
    const bool boatOnly=opening!=Opening::None;
    // A nearby teammate on the same assignment can share an existing ride.
    if (!m_ride.vehicle && (m_now>=m_nextVehicle || boatOnly))
    {
        g_pGame->GetBotManager().ForEachBot([&](const BotInstance& other){
            const auto& brain=other.Brain();
            const auto& ride=brain.m_ride;
            if (m_ride.vehicle || (boatOnly && !ride.plan.boat) || !ride.CanShare(point.id,brain.m_now)) return;
            CActor* driver=other.GetActor();
            if (!driver || driver->GetHealth()<=0 || driver->GetEntityId()==id ||
                rules.GetTeam(driver->GetEntityId())!=rules.GetTeam(id)) return;
            IVehicle* car=vehicles->GetVehicle(ride.vehicle);
            if (!car || car->IsDestroyed() || car->GetStatus().vel.GetLength()>1.f ||
                !ride.CanMeet((driver->GetEntity()->GetWorldPos()-car->GetEntity()->GetWorldPos()).GetLength(),
                    (car->GetEntity()->GetWorldPos()-pos).GetLength(),brain.m_now) ||
                (ride.plan.boat && !m_blackboard.swimming)) return;
            for (unsigned i=2;i<=car->GetSeatCount();++i)
            {
                auto* s=car->GetSeatById(i);
                if (!s || s->IsDriver() || s->IsLocked() || s->GetPassenger()) continue;
                m_ride.Begin(ride.vehicle,point.id,ride.plan,m_now);
                m_ride.driver=driver->GetEntityId();
                m_boatOpening={};
                if (m_boatGate) m_boatGate="passenger";
                WB_LOG(1,"[WarsBots] RIDE rendezvous actor=%u driver=%u vehicle=%u target=%d",id,m_ride.driver,m_ride.vehicle,point.id);
                break;
            }
        });
    }
    if (!m_ride.vehicle)
    {
        // Observe the timer BEFORE starting the next interval. A scan is
        // never a cooldown refusal, even if its first candidate fails.
        if (!boatOnly && (m_now<m_nextVehicle || RideDistance(feet,goal)<90.f))
        {
            if (m_boatGate) m_boatGate=m_now<m_nextVehicle ? "cooldown" : "goal_lt90";
            return false;
        }
        const bool trace=m_boatGate!=nullptr;
        m_boatGate=nullptr;
        if (!boatOnly)
        {
            m_nextVehicle=m_now+4.f+float(m_number%5)*0.3f;
            m_boatOpening.Begin(m_blackboard.swimming || range);
        }
        const char* scan=opening==Opening::Swim ? "swim_entry" : opening==Opening::Clear ? "board_open" : "scan";
        const float sea=gEnv->p3DEngine->GetWaterLevel();
        auto it=vehicles->CreateVehicleIterator();
        while (IVehicle* v=it->Next())
        {
            IEntity* e=v->GetEntity();
            if (!e || e->IsHidden() || !e->GetClass() || v->IsDestroyed()) continue;
            const Vec3 p=e->GetWorldPos();
            if ((p-pos).GetLengthSquared()>rideRadius*rideRadius) continue;
            if (range)
            {
                const Vec3 fixture=point.id==243 ? Vec3(2081.f,1872.f,100.f) : Vec3(1974.f,1523.f,102.f);
                if ((p-fixture).GetLength()>5.f) continue;
            }
            const char* cls=e->GetClass()->GetName();
            const bool boat=RideBoat(cls);
            if (boatOnly && !boat) continue;
            // From a deck the straight-line estimate ignores the long swim around the hull.
            if (boat && !m_blackboard.swimming && (p-pos).GetLength()>4.5f) continue;
            if (!boat && std::strcmp(cls,"Asian_ltv") && std::strcmp(cls,"Civ_car1")) continue;
            if (!AvailableDriver(rules,*v,id)) continue;
            const bool control=boat && !range && BotConfig::Get().qaNoBoats==1;
            if (control && !trace) continue;
            RideAudit audit;
            // An opening cannot arm itself again before the next normal scan.
            auto* watch=boat && !range && opening!=Opening::Clear ? &m_boatOpening : nullptr;
            auto plan=CheckRide(*mesh,actor,*e,pos,goal,boat,sea,trace && boat ? &audit : nullptr,watch);
            if (trace && boat)
                LogBoat(id,rules.GetTeam(id),e->GetId(),(p-pos).GetLength(),m_subSwim,
                    control ? "control" : scan,point.id,RideDistance(feet,goal),audit);
            if (control) continue;
            if (plan.saving>m_ride.plan.saving) m_ride.Begin(e->GetId(),point.id,plan,m_now);
        }
        if (!m_ride.vehicle) return false;
        m_boatOpening={};
        WB_LOG(1,"[WarsBots] RIDE approach actor=%u vehicle=%u target=%d boat=%d saving=%.1f",id,m_ride.vehicle,point.id,int(m_ride.plan.boat),m_ride.plan.saving);
    }
    IVehicle* v=vehicles->GetVehicle(m_ride.vehicle);
    auto* seat=v ? v->GetSeatById(1) : nullptr;
    if (m_ride.driver && v)
    {
        const bool driving=seat && seat->GetPassenger()==m_ride.driver;
        seat=nullptr;
        if (v->GetStatus().vel.GetLength()<1.f)
            for (unsigned i=2;i<=v->GetSeatCount();++i)
            {
                auto* s=v->GetSeatById(i);
                if (s && !s->IsDriver() && !s->IsLocked() && !s->GetPassenger()) { seat=s; break; }
            }
        bool approaching=false;
        if (!driving && seat)
            g_pGame->GetBotManager().ForEachBot([&](const BotInstance& b){
                if (b.GetActor() && b.GetActor()->GetEntityId()==m_ride.driver && b.GetActor()->GetHealth()>0 &&
                    b.Brain().m_ride.vehicle==m_ride.vehicle && !b.Brain().m_ride.boarded &&
                    b.Brain().m_ride.target==point.id) approaching=true;
            });
        if (!driving && (!approaching || m_now-m_ride.since>=20.f)) seat=nullptr;
        if (seat && !driving && (v->GetEntity()->GetWorldPos()-pos).GetLength()<4.5f &&
            m_ride.target==point.id)
        {
            WBI(move,false); ExecuteIntent(actor,dt); return true;
        }

    }
    const float gap=RideDistance(feet,m_ride.plan.board);
    const char* refusal=nullptr;
    if (!v) refusal="vehicle_missing";
    else if (!seat) refusal="seat_unavailable";
    else if (seat->IsLocked()) refusal="locked";
    else if (seat->GetPassenger()) refusal="occupied";
    else if (v->IsDestroyed()) refusal="destroyed";
    else if (m_ride.target!=point.id) refusal="order_changed";
    else refusal=m_ride.ApproachRefusal(m_now,gap);
    if (!refusal)
    {
        const Vec3 p=v->GetEntity()->GetWorldPos();
        const auto& b=m_ride.plan.board;
        if ((p-pos).GetLength()<4.5f)
        {
            if (!DriverAllowed(rules,*v->GetEntity(),id)) refusal="denied";
            else if (!range && !m_ride.driver && m_ride.plan.boat)
            {
                // Before the approach, most of the gain went into swimming
                // to the boat. At the hull, re-evaluate the remaining trip
                // from the actual position, still requiring a useful crossing.
                const float sea=gEnv->p3DEngine->GetWaterLevel();
                const auto launch=CheckRide(*mesh,actor,*v->GetEntity(),pos,goal,true,sea,nullptr);
                if (!launch.boat) refusal="launch_route";
                else
                {
                    if (BotConfig::Get().moveTrace)
                        WB_LOG(1,"[WarsBots] RIDE landing actor=%u vehicle=%u target=%d old=%.1f swim=%.1f end=(%.1f,%.1f,%.1f)",
                            id,m_ride.vehicle,point.id,BoatSwimOut(*mesh,m_ride.plan.end,goal,sea),
                            BoatSwimOut(*mesh,launch.end,goal,sea),launch.end[0],launch.end[1],launch.end[2]);
                    m_ride.plan=launch;
                }
            }
            if (!refusal && seat->Enter(id,false))
            {
                m_combat.StopFire();
                WB_LOG(1,"[WarsBots] RIDE enter actor=%u vehicle=%u",id,m_ride.vehicle);
                return true;
            }
            else if (!refusal) refusal="enter_failed";
        }
        else if (RideDistance({p.x,p.y,p.z},b)<3.f)
        {
            const Vec3 board(b[0],b[1],b[2]);
            const bool directSwim=m_ride.plan.boat && m_blackboard.swimming;
            const Vec3 step=directSwim ? board : Steer(pos,board);
            m_intent.psAction="boarding";
            WBI_MOVETO(step,p,directSwim);
            TravelGait((p-pos).GetLength());
            ExecuteIntent(actor,dt);
            return true;
        }
        else refusal="vehicle_moved";
    }
    WB_LOG(1,"[WarsBots] RIDE cancel actor=%u vehicle=%u reason=%s gap=%.2f",id,m_ride.vehicle,refusal,gap);
    m_ride={}; m_nextVehicle=m_now+12.f;
    return false;
}

bool BotBrain::UpdatePSCapture(BotInstance& bot,CPlayer& actor,float decisionTime)
{
	CGameRules* rules=g_pGame?g_pGame->GetGameRules():nullptr;
	if(!rules)return false;
	const int team=rules->GetTeam(actor.GetEntityId());
	if(!team)return false;
	const Vec3 feet=actor.GetEntity()->GetWorldPos();
	if(m_now>=m_nextPsCapture)
	{
		m_nextPsCapture=m_now+2.0f;
		const float from[3]={feet.x,feet.y,feet.z};
		// DS-087/089: keep the PS capture goal alive from the same bounded, plane-sized water start.
		NavQueryBounds water;
		const bool waterStart = WaterStartBounds(m_blackboard, feet.z, water);
		PSCaptureSnapshot(m_psPoints,*rules,from, waterStart?&water:nullptr);
	}
	if (BotConfig::Get().psSquads==1) return UpdatePSSquad(actor,decisionTime,*rules,team,feet);
	if (const auto* tank=g_pGame->GetBotManager().TankPlan(team); tank && tank->Guard(actor.GetEntityId()))
		return UpdatePSSquad(actor,decisionTime,*rules,team,feet);
	if (m_psHoldTarget) ResetPSHold(team);
	// DS-072: hold on native area membership of the current target, not a 6 m sphere around the entity pivot.
	bool inside=false;
	if (m_psTarget)
	{
		for (const PsCapturePoint& p : m_psPoints)
			if (p.id==m_psTarget && p.areaId)
			{
				inside=PSInsideCapture(p,feet);
				break;
			}
	}
	const PsCapturePlan plan=m_psCapture.Update(m_psPoints.empty()?nullptr:m_psPoints.data(),int(m_psPoints.size()),team,
		feet.x,feet.y,feet.z,inside);
	if(!plan.valid)return false;
	if(m_psTarget!=plan.id)
	{
		m_psTarget=plan.id;
		WB_LOG(1,"[WarsBots] #%d PS CAPTURE target=%d pos=(%.1f,%.1f,%.1f) team=%d hold=%d actor=%u.",
			m_number,plan.id,plan.x,plan.y,plan.z,team,plan.hold?1:0,actor.GetEntityId());
	}
	Change(State::SEARCHING_ENEMY);
	if(plan.hold)
	{
		WBI(move,false);
		WBI(aim,Vec3(plan.x,plan.y,plan.z+1.5f));
	}
	else
	{
		const Vec3 goal(plan.x,plan.y,plan.z);
		const Vec3 step=Steer(feet,goal);
		WBI_MOVETO(step,step+Vec3(0,0,1.2f));
		TravelGait((goal-feet).GetLength());
	}
	ExecuteIntent(actor,decisionTime);
	return true;
}
// SPEC-005 stage 1: the task comes from the team commander (BotTeamOrders.h via PSTeamOrder). Capture and hold both
// stand inside the native capture area (stage 1; cover and positions are SPEC-005b). Nothing reachable: hold the spawn.
bool BotBrain::UpdatePSSquad(CPlayer& actor,float decisionTime,CGameRules& rules,int team,const Vec3& feet)
{
	const TeamOrder* found=PSTeamOrder(unsigned(actor.GetEntityId()),team,rules);
	if(!found){m_travel.CancelApproach();m_travel.CancelShore();if(m_psHoldTarget)ResetPSHold(team);return false;}
	const TeamOrder order=*found;   // the commander may replace its vector on the next tick
	// SPEC-005 p. 6: log the end of a fight once, for the row-5 exclusions ("combat over" + 10 s).
	if(m_combat.LastSeen()>m_psSeenMark){m_psSeenMark=m_combat.LastSeen();m_psFight=true;}
	if(m_psFight&&CombatOver(m_now,m_combat.LastSeen(),m_blackboard.damagedUntil-3.0f))
	{
		m_psFight=false; m_psHoldBack=true;   // SPEC-005b p. 5: back on the position (PS HOLD reason=back)
		WB_LOG(1,"[WarsBots] #%d PS FIGHT over target=%d actor=%u.",m_number,order.target,actor.GetEntityId());
	}
	Change(State::SEARCHING_ENEMY);
	const PsCapturePoint* point=nullptr;
	for(const PsCapturePoint& p:m_psPoints) if(p.id==order.target){point=&p;break;}
	PsCapturePoint fixed;
	if (const auto* tank=g_pGame->GetBotManager().TankPlan(team);
		tank && tank->fallback && tank->Guard(order.bot)==order.target && order.target)
	{
		fixed.id=order.target; fixed.ownerTeam=team; fixed.kind=int(order.kind); fixed.hasDestination=true;
		fixed.x=tank->goal[0]; fixed.y=tank->goal[1]; fixed.z=tank->goal[2];
		point=&fixed;
	}
	const bool reachable=order.kind!=PsKind::Spawn&&point&&point->hasDestination;
	m_travel.ObserveOrder(order.target,reachable && !order.hold);
	if(m_psTarget!=order.target||m_psOrderKind!=int(order.kind))
	{
		m_psTarget=order.target; m_psOrderKind=int(order.kind);
		if(order.kind!=PsKind::Spawn&&!reachable)   // the cache says reachable, this bot's own start does not
			WB_LOG(1,"[WarsBots] #%d PS ORDER bot=%u target=%d reason=bot_unreachable fallback=roam.",m_number,actor.GetEntityId(),order.target);
	}
	if (point)
	{
		m_intent.psOwner=point->ownerTeam;
		m_intent.psGoal=Vec3(point->x,point->y,point->z);
	}
	const bool holdPath=BotConfig::Get().psHold==1&&reachable&&order.hold&&point->ownerTeam==team;
	if(!holdPath&&m_psHoldTarget)ResetPSHold(team);
    if (BotConfig::Get().psVehicles==1)
    {
        const char* skip=m_tank.actor ? "tank" : !reachable ? "no_destination" : order.hold ? "hold" :
            m_link.Active() ? "link" : m_subSwim ? "sub_swim" : m_trapResort.Active() ? "trap" : nullptr;
        if (skip) { if (m_boatGate) m_boatGate=skip; }
        else if (TryRide(actor,rules,*point,decisionTime)) return true;
    }
    if (!m_ride.boarded) m_ride={};
    // Local shoreline exit. Keep native SafeStep checks across the gap.
	NavMeshCore* shoreMesh = CurrentNavMesh();
	if (order.kind!=PsKind::Spawn && point && point->validAreaGoal &&
		BotConfig::Get().unstick==1 && BotConfig::Get().subExit==1 && shoreMesh &&
		m_blackboard.waterValid && m_blackboard.waterAllowed && !m_combat.Target() &&
		!m_subSwim && !m_link.Active() && !m_ladder.Active())
	{
		const float p[3]={feet.x,feet.y,feet.z}, goal[3]={point->x,point->y,point->z};
		const auto exitStep=m_travel.Shore(*shoreMesh,m_now,point->id,p,m_blackboard.waterZ,goal,reachable);
		if (exitStep.point)
		{
			m_intent.psAction="shore_exit";
			const float* w=exitStep.point;
			const Vec3 step(w[0],w[1],w[2]);
			if (exitStep.attempted)
				WB_LOG(1,"[WarsBots] #%d SHORE EXIT actor=%u target=%d pos=(%.1f,%.1f,%.1f) step=(%.1f,%.1f,%.1f)",m_number,actor.GetEntityId(),point->id,feet.x,feet.y,feet.z,w[0],w[1],w[2]);
			m_meshPathActive=false;
			m_nextRepath=0;
			m_intent.meshPath=false;
			WBI_MOVETO(step,step+Vec3(0,0,1.2f));
			ExecuteIntent(actor,decisionTime);
			return true;
		}
	}
	else m_travel.CancelShore();
	// Playtest 09.11: standing here froze bots in a separate navmesh piece for the whole match (US on the dry lower deck
	// of the submarine, KNDR in the pit at (1995,1239): Detour other_component). No own path: hand the bot back to the
	// usual chain (unstick, trap recovery, roam, swim-out) exactly as with wb_bot_ps_squads 0; the 2 s snapshot from its
	// own position gives the order back once a path exists.
	if(order.kind!=PsKind::Spawn&&!reachable)return false;
	// D-059 (wb_bot_ps_hold 1): no free target and no defender slot - roam: the usual chain (fight, roam), not a stand.
	if(order.kind==PsKind::Spawn&&!order.hold)return false;
	// A reserve order used to stop the bot wherever the previous task ended.
	float base[3];
	if (order.reserve && shoreMesh && PSReserveBase(team,base) &&
		ReserveTravel(order,base[0]-feet.x,base[1]-feet.y,base[2]-feet.z))
	{
		const float from[3]={feet.x,feet.y,feet.z};
		NavQueryBounds water;
		if (shoreMesh->Reachable(from,base,2.6f,WaterStartBounds(m_blackboard,feet.z,water)?&water:nullptr))
		{
			const Vec3 rally(base[0],base[1],base[2]);
			m_intent.psAction="reserve";
			m_intent.psGoal=rally;
			const Vec3 step=Steer(feet,rally);
			WBI_MOVETO(step,step+Vec3(0,0,1.2f));
			TravelGait((rally-feet).GetLength());
			ExecuteIntent(actor,decisionTime);
			return true;
		}
	}
	const bool inside=reachable && PSInsideCapture(*point,feet);
	// SPEC-005b (wb_bot_ps_hold 1): a defender of an own point stands on the 15-20 m ring in cover facing the approach.
	if(holdPath&&UpdatePSHold(actor,*point,team,feet)){ExecuteIntent(actor,decisionTime);return true;}
	// In a stalemate approach the known interior destination instead of
	// waiting at opposite edges. Combat and visibility remain authoritative.
	bool advance=false;
	if(inside && reachable && !order.hold && BotConfig::Get().psHold==1)
	{
		const Vec3 delta=Vec3(point->x,point->y,point->z)-feet;
		advance=CaptureAdvance(PSBothTeamsInside(point->id),delta.x,delta.y,delta.z);
	}
	if(!reachable||(inside&&!advance))
	{
		WBI(move,false);
		m_intent.psAction=!reachable?"spawn_wait":order.hold?"hold_inside":"capture_inside";
		if(reachable)WBI(aim,Vec3(point->x,point->y,point->z+1.5f));
	}
	else
	{
		m_intent.psAction=advance?"contested_advance":order.hold?"hold_return":"capture";
		Vec3 goal(point->x,point->y,point->z);
		if (!inside && !order.hold && BotConfig::Get().unstick==1 && !m_blackboard.swimming &&
			!m_link.Active() && !m_ladder.Active() && !m_combat.Target() && !m_trapResort.Active())
		{
			const float p[3]={feet.x,feet.y,feet.z};
			const float target[3]={goal.x,goal.y,goal.z};
			const auto route=m_travel.Approach(point->id,m_now,p,shoreMesh,target);
			if (route.attempted)
				WB_LOG(1,"[WarsBots] #%d ORDER CONFINED actor=%u target=%d found=%d",m_number,m_actorId,m_travel.Order(),int(route.found));
			if (const float* v=route.point)
			{
				m_intent.psAction="capture_detour";
				goal=Vec3(v[0],v[1],v[2]);
			}
		}
		else m_travel.CancelApproach();
		const Vec3 step=Steer(feet,goal,order.target);
		WBI_MOVETO(step,step+Vec3(0,0,1.2f));
		TravelGait((goal-feet).GetLength());
	}
	ExecuteIntent(actor,decisionTime);
	return true;
}
void BotBrain::ResetPSHold(int team)
{
	if(m_psHoldTarget)PSHoldClaim(team,unsigned(m_actorId),nullptr);
	m_psHoldTarget=0; m_psHoldTimer.Reset(); m_psHoldHistory={}; m_psHoldHas=false; m_psHoldCapture=false; m_psHoldBack=false;
}
// SPEC-005b: pick (on start, every 20-40 s, after a hit) and keep a defender position; false = stage-1 behaviour this
// tick (an enemy inside the zone: p. 7 go in and fight; no candidate passed: stand inside the zone as before).
bool BotBrain::UpdatePSHold(CPlayer& actor,const PsCapturePoint& point,int team,const Vec3& feet)
{
	const unsigned self=unsigned(actor.GetEntityId());
	if(m_psHoldTarget!=point.id){ResetPSHold(team);m_psHoldTarget=point.id;}
	PsHoldInfo info; PSHoldInfo(team,point.id,info);
	if(info.contested)
	{
		if(!m_psHoldCapture)WB_LOG(1,"[WarsBots] #%d PS HOLD bot=%u target=%d pos=(%.1f,%.1f,%.1f) reason=capture t=%.1f.",m_number,self,point.id,point.x,point.y,point.z,m_now);
		m_psHoldCapture=true;
		// 57f00bed: both sides stopped at opposite boundaries of the same
		// zone. Use the existing interior destination, never an unseen actor.
		const Vec3 goal(point.x,point.y,point.z);
		const Vec3 delta=goal-feet;
		if (point.hasDestination && !HoldArrived(delta.x,delta.y,delta.z,2.0f))
		{
			m_intent.psAction="contested_return";
			const Vec3 step=Steer(feet,goal,point.id);
			WBI_MOVETO(step,step+Vec3(0,0,1.2f));
			return true;
		}
		return false; // still require the native area test in UpdatePSSquad
	}
	HoldConfig cfg;
	const float hitAt=m_blackboard.damagedUntil>0.0f?m_blackboard.damagedUntil-3.0f:-1e9f;   // damagedUntil = hit + 3 s
	HoldReason why=m_psHoldTimer.Due(m_now,hitAt);
	if(m_psHoldCapture){m_psHoldCapture=false;why=HoldReason::Back;}
	else if(why==HoldReason::None&&m_psHoldBack&&m_psHoldHas){m_psHoldBack=false;
		WB_LOG(1,"[WarsBots] #%d PS HOLD bot=%u target=%d pos=(%.1f,%.1f,%.1f) reason=back t=%.1f.",m_number,self,point.id,m_psHoldPos.x,m_psHoldPos.y,m_psHoldPos.z,m_now);}
	if(why!=HoldReason::None)
	{
		m_psHoldBack=false;
		NavMeshCore* mesh=CurrentNavMesh();
		const Vec3 c(point.x,point.y,point.z);
		const HoldApproach ap=info.approach?MakeApproach(c.x,c.y,info.ax,info.ay):HoldApproach();
		std::vector<HoldCandidate> cands;
		int sampled=0, projected=0, noPath=0, tooFar=0, clearApproach=0, clearCenter=0, covered=0;
		const float c0[3]={c.x,c.y,c.z}; float cs[3]={c.x,c.y,c.z};
		const bool centerOn=mesh&&mesh->Ready()&&mesh->Project(c0,cs,2.0f,2.0f,4.0f);
		auto scanBearing = [&](float ang, bool edge)
		{
				for(float r:{cfg.ringMin,(cfg.ringMin+cfg.ringMax)*0.5f,cfg.ringMax})
				{
					if (edge && r!=cfg.ringMax) continue;
					const float q[3]={c.x+std::cos(ang)*r,c.y+std::sin(ang)*r,c.z};
					float s[3]; HoldCandidate h; ++sampled;
					if(!mesh->Project(q,s,1.5f,6.0f,6.0f))continue;
					++projected; h.onMesh=true; h.x=s[0]; h.y=s[1]; h.z=s[2];
					std::vector<float> xyz;
					if(mesh->FindPath(cs,s,xyz))
					{
						float len=0.0f; Vec3 prev(cs[0],cs[1],cs[2]);
						for(size_t i=0;i+2<xyz.size();i+=3){const Vec3 p(xyz[i],xyz[i+1],xyz[i+2]);len+=(p-prev).GetLength();prev=p;}
						h.path=len;
					}
					else { ++noPath; continue; }
					if(h.path>cfg.pathMax){ ++tooFar; continue; }
					const Vec3 p(s[0],s[1],s[2]);
					Vec3 d=ap.valid?Vec3(ap.x,ap.y,0):Vec3(p.x-c.x,p.y-c.y,0); d.NormalizeSafe(Vec3(1,0,0));
					const bool lowBlocked=!EyeRayClear(actor,p+Vec3(0,0,0.8f),p+Vec3(0,0,0.8f)+d*3.0f);
					const bool highFree=EyeRayClear(actor,p+Vec3(0,0,1.6f),p+Vec3(0,0,1.6f)+d*30.0f);
					h.cover=lowBlocked&&highFree;
					h.seesApproach=highFree;
					h.seesCenter=EyeRayClear(actor,p+Vec3(0,0,1.6f),c+Vec3(0,0,1.0f));
					clearApproach+=int(h.seesApproach); clearCenter+=int(h.seesCenter); covered+=int(h.cover);
					cands.push_back(h);
				}
		};
		if(centerOn)
			for(float ang:SectorDirections(ap,cfg.sectorDeg)) scanBearing(ang,false);
		std::vector<float> flat; PSHoldOthers(team,self,flat);
		std::vector<HoldPos> others;
		for(size_t i=0;i+2<flat.size();i+=3)others.push_back(HoldPos{flat[i],flat[i+1],flat[i+2]});
		const HoldPos previous{m_psHoldPos.x,m_psHoldPos.y,m_psHoldPos.z};
		const bool rotate=m_psHoldHas && (why==HoldReason::Rotate || why==HoldReason::Hit);
		cfg.approachBeforeHistory=rotate && why==HoldReason::Rotate && ap.valid && point.kind==int(PsKind::Prototype);
		auto choose = [&]() { return PickHold(cands,c.x,c.y,c.z,ap,point.kind==int(PsKind::Energy),others,cfg,rotate?&previous:nullptr,&m_psHoldHistory); };
		int pick=choose();
		if (rotate && pick>=0 && m_psHoldHistory.NeedsAlternate(previous,cands[pick],cfg.spacing))
		{
			for(float ang:RotationProbes(ap,cfg,previous.x-c.x,previous.y-c.y))
				scanBearing(ang,true);
			pick=choose();
		}
		// Same final candidates and rays, no extra path queries. This measures a
		// different choice, not what would have happened after the other move.
		int baseline=pick;
		if (cfg.approachBeforeHistory)
		{
			cfg.approachBeforeHistory=false;
			baseline=choose();
		}
		WB_LOG(2,"[WarsBots] #%d POST SCAN actor=%u target=%d sampled=%d projected=%d noPath=%d tooFar=%d candidates=%d clearApproach=%d clearCenter=%d covered=%d selectedApproach=%d selectedCenter=%d baselineApproach=%d baselineCenter=%d",
			m_number,self,point.id,sampled,projected,noPath,tooFar,int(cands.size()),clearApproach,clearCenter,covered,
			pick<0?-1:int(cands[pick].seesApproach),pick<0?-1:int(cands[pick].seesCenter),
			baseline<0?-1:int(cands[baseline].seesApproach),baseline<0?-1:int(cands[baseline].seesCenter));
		m_psHoldTimer.Assign(m_now,HoldPeriod(Rand01(),cfg));
		if(pick<0)
		{
			if(m_psHoldHas||why==HoldReason::Start)
				WB_LOG(1,"[WarsBots] #%d PS HOLD bot=%u target=%d pos=none candidates=%d sector=%d reason=%s t=%.1f.",m_number,self,point.id,int(cands.size()),ap.valid?1:0,HoldReasonName(why),m_now);
			m_psHoldHas=false; m_psHoldHistory={}; PSHoldClaim(team,self,nullptr);
		}
		else
		{
			const HoldCandidate& h=cands[size_t(pick)];
			if(m_psHoldHas)m_psHoldHistory.Leave(previous,h,cfg.spacing);
			m_psHoldPos=Vec3(h.x,h.y,h.z); m_psHoldHas=true;
			m_psHoldDir[0]=ap.valid?ap.x:(h.x-c.x); m_psHoldDir[1]=ap.valid?ap.y:(h.y-c.y);
			const float pos[3]={h.x,h.y,h.z}; PSHoldClaim(team,self,pos);
			WB_LOG(1,"[WarsBots] #%d PS HOLD bot=%u target=%d pos=(%.1f,%.1f,%.1f) score=%d cover=%d up=%.1f sector=%d reason=%s t=%.1f.",
				m_number,self,point.id,h.x,h.y,h.z,HoldScore(h,c.z),h.cover?1:0,h.z-c.z,ap.valid?1:0,HoldReasonName(why),m_now);
		}
	}
	if(!m_psHoldHas)return false;
	m_intent.psGoal=m_psHoldPos;
	const Vec3 off(m_psHoldPos.x-feet.x,m_psHoldPos.y-feet.y,m_psHoldPos.z-feet.z);
	if(!HoldArrived(off.x,off.y,off.z))   // Codex #44: the upper floor is only reached at its height, keep the path
	{
		m_intent.psAction="post_approach";
		const Vec3 step=Steer(feet,m_psHoldPos,point.id);
		WBI_MOVETO(step,step+Vec3(0,0,1.2f));
		TravelGait(off.GetLength());
	}
	else
	{
		m_intent.psAction="post_arrived";
		WBI(move,false);   // on the position: watch the approach at eye height (p. 6)
		Vec3 d(m_psHoldDir[0],m_psHoldDir[1],0); d.NormalizeSafe(Vec3(1,0,0));
		WBI(aim,m_psHoldPos+d*20.0f+Vec3(0,0,1.5f));
	}
	return true;
}

static_assert(__LINE__ < 3000, "Brain telemetry range exhausted");
}
