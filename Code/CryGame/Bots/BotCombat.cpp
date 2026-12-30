#include "PortIncludes.h"
#include "CryGame/Bots/BotLog.h"
#include "CryGame/Bots/BotCombat.h"
#include "CryGame/Bots/BotPsHold.h"
#include "CryGame/Bots/BotAuditFixes.h"
#include "CryGame/Bots/BotWeapons.h"
#include "CryGame/Bots/BotFireControl.h"
#include "CryGame/Bots/BotAimControl.h"
#include "CryGame/Bots/BotDifficulty.h"
#include "CryGame/Bots/BotTargeting.h"
#include "CryGame/Bots/BotFireLane.h"
#include "CryGame/Bots/BotVehicleTarget.h"
#include "CryGame/Actors/Actor.h"
#include "CryGame/Actors/Player/Player.h"
#include "CryGame/Bots/BotConfig.h"
#include "CryGame/Game.h"
#include "CryCommon/CryAction/IActorSystem.h"
#include "CryCommon/CryAction/IItemSystem.h"
#include "CryCommon/CryAction/IWeapon.h"
#include "CryGame/Items/Weapons/Weapon.h"
#include "CryCommon/CryAction/IMovementController.h"
#include "CryCommon/CryAction/IVehicleSystem.h"
#include "CryGame/GameRules.h"

namespace WarsBots
{
namespace
{
unsigned g_rayCount = 0;
unsigned g_scanCount = 0;
// Hostility comes from the shared participant model: humans with a live channel AND
// channel-0 bots from our registry are both valid targets; teams decide alliances.
bool Enemy(IActor* target, CActor& self)
{
	return BotTargeting::IsEnemy(self, target);
}
}

unsigned BotCombat::TakeRayCount() { const unsigned n = g_rayCount; g_rayCount = 0; return n; }
unsigned BotCombat::TakeScanCount() { const unsigned n = g_scanCount; g_scanCount = 0; return n; }

void BotCombat::Reset() { StopFire(); m_nextAimChoice=0; m_preferHead=false; m_avoid=0; m_avoidUntil=0; m_lastBurstRequest=-100.0f; m_retaliator=m_hitCue=0; m_retaliatorUntil=m_selectedAt=m_nextScan=0; m_visibleEnemies=0; m_shotBlocked = false; m_target = 0; m_visible = false; m_sampleTime = m_nextDiagnostic = 0; m_lastPosition.zero(); m_lastAim.zero(); m_lastSeen = 0; m_nextBurst = 0; m_heardAt = 0; m_heardPos.zero(); m_perception.Reset(); m_dmgTarget = 0; m_dmgDealt = m_dmgLastHp = 0; m_dmgAt = m_finishStart = -100.0f; m_friendlyUntil = -100.0f; }

void BotCombat::StopFire()
{
	if (m_firingWeapon && g_pGame)
		if (IItem* item = g_pGame->GetIGameFramework()->GetIItemSystem()->GetItem(m_firingWeapon))
			if (IWeapon* weapon = item->GetIWeapon()) weapon->StopFire();
	m_firingWeapon = 0;
}

namespace
{
IPhysicalEntity* HeldPhysics(IActor& actor)
{
	IItem* item = actor.GetCurrentItem();
	return item ? item->GetEntity()->GetPhysics() : nullptr;
}
bool ClearRay(CActor& actor, IActor& target, const Vec3& origin, const Vec3& end, EntityId& obstruction)
{
	ray_hit hit;
	++g_rayCount;
	int count = gEnv->pPhysicalWorld->RayWorldIntersection(origin, end-origin,
		ent_all, rwi_stop_at_pierceable | rwi_colltype_any, &hit, 1,
		actor.GetEntity()->GetPhysics(), HeldPhysics(actor));
	if (!count || hit.pCollider == target.GetEntity()->GetPhysics()) return true;
	IEntity* entity = gEnv->pEntitySystem->GetEntityFromPhysics(hit.pCollider);
	// Living-body and character/part physics can differ while belonging to one Player.
	if (entity && entity->GetId() == target.GetEntityId()) return true;
	// wb_bot_vehicle_targets: the ray stopped on the target's own vehicle - the hull is what the shot hits
	IVehicle* vehicle = target.GetLinkedVehicle();
	if (entity && VehicleRayReaches(entity->GetId(), vehicle && vehicle->GetEntity() ? vehicle->GetEntity()->GetId() : 0, BotConfig::Get().vehicleTargets == 1))
		return true;
	obstruction = entity ? entity->GetId() : 0; // 0 includes static level geometry.
	IItem* item = entity ? g_pGame->GetIGameFramework()->GetIItemSystem()->GetItem(entity->GetId()) : nullptr;
	return item && item->GetOwnerId() == target.GetEntityId() && target.GetCurrentItem() == item;
}
Vec3 Eyes(IActor& actor)
{
	// Stance height ignores weapon animation and the victim's view direction.
	return actor.GetEntity()->GetWorldPos() + Vec3(0,0,
		clamp_tpl(static_cast<CActor&>(actor).GetStanceInfo(static_cast<CActor&>(actor).GetStance())->viewOffset.z, 0.35f, 1.8f));
}
bool Sight(CActor& actor, IActor& target, EntityId& obstruction)
{
	if (!gEnv->pPhysicalWorld) return false;
	return ClearRay(actor, target, Eyes(actor), BotCombat::AimPoint(target), obstruction) ||
		ClearRay(actor, target, Eyes(actor), Eyes(target), obstruction);
}
// Where the bullet really starts: the third-person muzzle helper (CSingle::GetFiringPos), not the movement state's
// weaponPosition - Shore server run: every teammate hit was ~1 m beside the weaponPosition line, bullets aim at the hit.
Vec3 FiringPos(IWeapon& weapon, const Vec3& probableHit, const Vec3& fallback)
{
	IFireMode* mode = weapon.GetFireMode(weapon.GetCurrentFireMode());
	const Vec3 pos = mode ? mode->GetFiringPos(probableHit) : Vec3(0,0,0);
	return pos.IsValid() && !pos.IsZero() ? pos : fallback;
}
EntityId AllyInLane(CActor& actor, const Vec3& muzzle, const Vec3& fireDirection, float range)
{
	if (!muzzle.IsValid() || !fireDirection.IsValid()) return 0;
	const Vec3 dir = fireDirection.GetNormalizedSafe(FORWARD_DIRECTION);
	IActorIteratorPtr iterator = g_pGame->GetIGameFramework()->GetIActorSystem()->CreateActorIterator();
	CGameRules* rules = g_pGame->GetGameRules();
	const int team = rules ? rules->GetTeam(actor.GetEntityId()) : 0;
	while (IActor* other = iterator->Next())
	{
		// Classify keeps passengers out of targeting (Invalid); for the fire line an ally in a vehicle is the vehicle box.
		IVehicle* vehicle = other->GetLinkedVehicle();
		if (vehicle && team != 0 && other->GetEntityId() != actor.GetEntityId() && other->GetHealth() > 0 && vehicle != actor.GetLinkedVehicle() &&
			BotTargeting::Kind(other) != ParticipantKind::None && rules->GetTeam(other->GetEntityId()) == team)
		{
			// wb_bot_tank_escort: bullets do not hurt a crew behind armour, and the muzzle ray to the target is already
			// clear. The hull box alone kept the guards from shooting at launchers beside their own tank.
			if (BotConfig::Get().tankEscort==1 && !BotWeapons::HoldsLauncher(actor) && BotCombat::InClosedHull(*other)) continue;
			// Local bounds in the vehicle frame (a world AABB of a turned tank or a VTOL is far too big); the lane stops
			// 1 m short of the target, so an enemy at the vehicle (C4, hijack) can still be shot (PR #17 review).
			AABB box;
			IEntity* hull = vehicle->GetEntity();
			hull->GetLocalBounds(box);
			const Matrix34 toLocal = hull->GetWorldTM().GetInverted();
			const Vec3 p = toLocal*muzzle, d = toLocal.TransformVector(dir).GetNormalizedSafe(FORWARD_DIRECTION);
			if (box.min.x < box.max.x && LaneHitsBox(LaneVec{p.x,p.y,p.z}, LaneVec{d.x,d.y,d.z}, range-1.0f,
				LaneVec{box.min.x,box.min.y,box.min.z}, LaneVec{box.max.x,box.max.y,box.max.z}))
				return other->GetEntityId();
			continue;
		}
		if (BotTargeting::Classify(actor, other) != Relation::Ally) continue;
		const Vec3 feet = other->GetEntity()->GetWorldPos(), head = Eyes(*other);
		if (FriendlyInLane(LaneVec{muzzle.x,muzzle.y,muzzle.z}, LaneVec{dir.x,dir.y,dir.z}, range,
			LaneVec{feet.x,feet.y,feet.z}, LaneVec{head.x,head.y,head.z}))
			return other->GetEntityId();
	}
	return 0;
}
}
void BotCombat::TraceFriendlyHit(CActor& shooter, IActor& ally, EntityId target, const Vec3& hitPos, const Vec3& hitDir)
{
	if (BotTargeting::Classify(shooter, &ally) != Relation::Ally) return;
	SMovementState state;
	shooter.GetMovementController()->GetMovementState(state);
	const Vec3 view = state.weaponPosition, dir = state.fireDirection.GetNormalizedSafe(FORWARD_DIRECTION);
	IActor* enemy = target ? g_pGame->GetIGameFramework()->GetIActorSystem()->GetActor(target) : nullptr;
	const float viewRange = enemy ? (AimPoint(*enemy)-view).GetLength() : -1.0f;
	if (!(viewRange > 0.f)) return;
	// same geometry as Attack: muzzle helper to the view's aim point; old = the weaponPosition line before the fix
	const Vec3 aimEnd = view + dir*viewRange;
	IWeapon* weapon = BotWeapons::Current(shooter);
	const Vec3 muzzle = weapon ? FiringPos(*weapon,aimEnd,view) : view, lineDir = (aimEnd-muzzle).GetNormalizedSafe(dir);
	const float range = (aimEnd-muzzle).GetLength();
	const Vec3 feet = ally.GetEntity()->GetWorldPos(), head = Eyes(ally);
	const LaneVec f{feet.x,feet.y,feet.z}, h{head.x,head.y,head.z}, m{muzzle.x,muzzle.y,muzzle.z}, v{view.x,view.y,view.z};
	float s = 0.f, sOld = 0.f;
	const float lane = SegmentDistance(m, LaneVec{aimEnd.x,aimEnd.y,aimEnd.z}, f, h, s);
	const float laneOld = SegmentDistance(v, LaneVec{aimEnd.x,aimEnd.y,aimEnd.z}, f, h, sOld);
	const Vec3 bullet = hitDir.GetNormalizedSafe(lineDir), off = hitPos-muzzle;
	const float angle = RAD2DEG(acosf(clamp_tpl(bullet.Dot(lineDir), -1.0f, 1.0f)));
	WB_LOG(2,"[WarsBots] FRIENDLY HIT shooter=%u ally=%u target=%u lane=%.2f allowed=%.2f along=%.2f range=%.2f inLane=%d laneOld=%.2f inLaneOld=%d muzzleShift=%.2f bulletAngle=%.1f hitOffLine=%.2f muzzle=(%.2f,%.2f,%.2f) view=(%.2f,%.2f,%.2f) fire=(%.3f,%.3f,%.3f) feet=(%.2f,%.2f,%.2f) head=(%.2f,%.2f,%.2f) hit=(%.2f,%.2f,%.2f).",
		shooter.GetEntityId(), ally.GetEntityId(), target, lane, 0.7f + 0.03f*s*range, s, range,
		FriendlyInLane(m, LaneVec{lineDir.x,lineDir.y,lineDir.z}, range, f, h) ? 1 : 0,
		laneOld, FriendlyInLane(v, LaneVec{dir.x,dir.y,dir.z}, viewRange, f, h) ? 1 : 0, (muzzle-view).GetLength(),
		angle, (off-lineDir*off.Dot(lineDir)).GetLength(), muzzle.x, muzzle.y, muzzle.z, view.x, view.y, view.z, dir.x, dir.y, dir.z,
		feet.x, feet.y, feet.z, head.x, head.y, head.z, hitPos.x, hitPos.y, hitPos.z);
}
bool BotCombat::InClosedHull(IActor& target)
{
	// The seat knows: the server leaves the passenger entity itself unhidden.
	IVehicle* vehicle = target.GetLinkedVehicle();
	IVehicleSeat* seat = vehicle ? vehicle->GetSeatForPassenger(target.GetEntityId()) : nullptr;
	return VehicleAimAtHull(vehicle != nullptr, target.GetEntity()->IsHidden() || (seat && seat->IsPassengerHidden()),
		BotConfig::Get().vehicleTargets == 1);
}
Vec3 BotCombat::AimPoint(IActor& target)
{
	// wb_bot_vehicle_targets: a passenger hidden by a closed hull is aimed at through the hull centre (local bounds)
	if (IVehicle* vehicle = target.GetLinkedVehicle())
		if (InClosedHull(target))
		{
			IEntity* hull = vehicle->GetEntity();
			AABB box; hull->GetLocalBounds(box);
			if (box.min.x < box.max.x) return hull->GetWorldTM() * box.GetCenter();
		}
	const Vec3 feet = target.GetEntity()->GetWorldPos();
	return feet + (Eyes(target)-feet) * 0.75f;
}
bool BotCombat::CanSee(CActor& actor, IActor& target)
	{
	EntityId obstruction = 0;
	return Sight(actor, target, obstruction);
	}
bool BotCombat::Observe(CActor& actor, IActor& target, float now, bool verbose, Observation sample)
{
	EntityId obstruction = sample.obstruction;
	m_sampleTime = now;
	const bool wasVisible=m_visible;
	const bool chest=sample.chest;
	m_visible = sample.visible;
	if (m_visible)
	{
		// A meaningful visual loss needs a fresh reaction, but brief cover flicker can be
		// anticipated. Do not restart the independent target-hold clock on reacquisition.
		if (!wasVisible && target.GetEntityId()==m_target && now>m_selectedAt && now-m_lastSeen>0.5f)
		{
			StopFire();
			m_nextBurst=m_profile.NextTargetBurst(m_nextBurst,now);
			WB_LOG(2,"[WarsBots] TARGET REACQUIRE actor=%u target=%u delay=%.2f.",
				actor.GetEntityId(),m_target,m_profile.reaction);
		}
        if(now>=m_nextAimChoice) {
            IItem* held=actor.GetCurrentItem();
            const char* name=held?held->GetEntity()->GetClass()->GetName():nullptr;
            const unsigned sample=actor.GetEntityId()*16777619u ^ target.GetEntityId()*33u ^ unsigned(now*10)*2654435761u;
            m_preferHead=BotAimControl::PreferHead(m_profile,name,
                (target.GetEntity()->GetWorldPos()-actor.GetEntity()->GetWorldPos()).GetLength(),sample);
            m_nextAimChoice=now+0.5f; // DS-035: 1.5 s was slower than a moving head ray
            if(verbose) WB_LOG(2,"[WarsBots] AIM ZONE actor=%u target=%u preferred=%s interval=0.5.",
                actor.GetEntityId(),target.GetEntityId(),m_preferHead?"head":"body");
        }
		m_lastSeen = now;
		m_lastPosition = target.GetEntity()->GetWorldPos();
        const Vec3 headPoint=Eyes(target)-Vec3(0,0,.08f);
        const bool preferredHeadClear=m_preferHead && ClearRay(actor,target,Eyes(actor),headPoint,obstruction);
        m_lastAim=preferredHeadClear?headPoint:(chest?AimPoint(target):Eyes(target));
	}
	else if (verbose && obstruction && now >= m_nextDiagnostic)
	{
		const Vec3 from = Eyes(actor), to = AimPoint(target);
		WB_LOG(2, "[WarsBots] LOS blocked target=%u obstruction=%u eyes=(%.2f,%.2f,%.2f) chest=(%.2f,%.2f,%.2f) sample=%.2f.",
			target.GetEntityId(), obstruction, from.x,from.y,from.z,to.x,to.y,to.z,now);
		m_nextDiagnostic = now + 2.0f;
	}
	return m_visible;
}

IActor* BotCombat::FindEnemy(CActor& actor, float now, bool verbose, bool contested)
{
	auto* actors = g_pGame->GetIGameFramework()->GetIActorSystem();
	IActor* old = actors->GetActor(m_target);
	const Vec3 origin=actor.GetEntity()->GetWorldPos();
	const bool oldValid = Enemy(old, actor);
	const float sight2=m_profile.sightRange*m_profile.sightRange; // 80 m unless wb_bot_difficulty
	SMovementState movement;
	actor.GetMovementController()->GetMovementState(movement);
	const bool perception=BotConfig::Get().botPerception==1;
	const Vec3 eye=Eyes(actor);
	if (perception)
	{
		ObserverState o; o.now=now;
		const Vec3 fwd=movement.eyeDirection.GetNormalizedSafe(actor.GetEntity()->GetWorldRotation().GetColumn1());
		o.eye=PVec{eye.x,eye.y,eye.z}; o.forward=PVec{fwd.x,fwd.y,fwd.z};
		m_perception.BeginTick(o);
	}
	float heardDistance=1e9f;
	// Collect once per candidate. Neither target lock nor finish grants a fresh visual sample.
	auto sense=[&](IActor& candidate, float distance) {
		Observation sample;
		const Vec3 chest=AimPoint(candidate);
		sample.chest=gEnv->pPhysicalWorld && ClearRay(actor,candidate,eye,chest,sample.obstruction);
		sample.visible=sample.chest || (gEnv->pPhysicalWorld && ClearRay(actor,candidate,eye,Eyes(candidate),sample.obstruction));
		if (!perception) return sample;
		TargetCue cue; cue.id=int(candidate.GetEntityId());
		cue.pos=PVec{chest.x,chest.y,chest.z};
		cue.losClear=sample.visible;
		CPlayer* player=CPlayer::FromIActor(&candidate);
		CNanoSuit* suit=player ? player->GetNanoSuit() : nullptr;
		cue.cloaked=suit && suit->IsActive() && suit->GetMode()==NANOMODE_CLOAK;
		if (IPhysicalEntity* phys=candidate.GetEntity()->GetPhysics())
		{
			pe_status_dynamics dyn;
			if (phys->GetStatus(&dyn))
			{
				cue.speed=Vec3(dyn.v.x,dyn.v.y,0).GetLength();
				cue.sprintSpeedMode=suit && suit->IsActive() && suit->GetMode()==NANOMODE_SPEED && cue.speed>6.0f;
			}
		}
		IItem* theirs=candidate.GetCurrentItem();
		IWeapon* weapon=theirs ? theirs->GetIWeapon() : nullptr;
		IFireMode* fire=weapon ? weapon->GetFireMode(weapon->GetCurrentFireMode()) : nullptr;
		if (fire && fire->IsFiring())
		{
			cue.sinceShot=0.f;
			cue.silenced=static_cast<CWeapon*>(weapon)->IsSilencerAttached();
		}
		// Retaliation affects target priority for 3 s. Only a fresh hit is a sensory cue.
		cue.damagedMe=candidate.GetEntityId()==m_hitCue && now<m_hitCueUntil;
		const TargetPercept seen=m_perception.Observe(cue);
		sample.visible=seen.visible;
		if (seen.heard && !seen.visible && distance<heardDistance)
		{
			heardDistance=distance;
			const Vec3 p=candidate.GetEntity()->GetWorldPos();
			m_heardPos=Vec3(4.f*roundf(p.x/4.f),4.f*roundf(p.y/4.f),p.z);
			m_heardAt=now;
		}
		return sample;
	};
	Observation current;
	if (oldValid && (old->GetEntity()->GetWorldPos()-origin).GetLengthSquared()<sight2)
	{
		current=sense(*old,(old->GetEntity()->GetWorldPos()-origin).GetLength());
		Observe(actor,*old,now,verbose,current);
	}
	else m_visible=false;
	// wb_bot_finish: health drop of the target seen while this bot was firing at it = own damage (a player sees the hits)
	if (oldValid && m_visible)
	{
		const float hp=float(old->GetHealth());
		if (m_dmgTarget!=m_target) { m_dmgTarget=m_target; m_dmgDealt=0; m_dmgAt=m_finishStart=-100.0f; }
		else if (hp<m_dmgLastHp-0.5f && now-m_lastBurstRequest<1.0f)
		{
			const bool was=m_dmgDealt>=30.0f; m_dmgDealt+=m_dmgLastHp-hp; m_dmgAt=now;
			if (!was && m_dmgDealt>=30.0f) m_finishStart=now; // DS-018 #2: the finish window has a fixed start
		}
		m_dmgLastHp=hp;
	}
	const float lastDistance2=(m_lastPosition-origin).GetLengthSquared();
	const bool remembered=oldValid && lastDistance2<sight2 && SearchLastContact(contested,now-m_lastSeen,lastDistance2);
	// Same scan cadence/range and LOS rules at every skill. Hidden targets only use cached memory.
	if (remembered && now<m_nextScan && (!m_hitCue || m_hitCue==m_target)) { m_hitCue=0; return old; }
	m_nextScan=now+0.6f;
	++g_scanCount;
	IItem* held=actor.GetCurrentItem();
	IWeapon* weapon=BotWeapons::Current(actor);
	const bool hasAmmo=weapon && BotWeapons::HasAmmunition(actor,*weapon);
	const float desired=m_profile.WeaponRange(held?held->GetEntity()->GetClass()->GetName():nullptr,actor.GetEntityId());
	const bool launcher=BotConfig::Get().launcher==1, rockets=launcher && BotWeapons::HasRockets(actor);
	IActor* best=nullptr;
	Observation selected;
	float bestScore=-1e9f, oldScore=-1e9f;
	m_visibleEnemies=0;
	IActorIteratorPtr iterator=actors->CreateActorIterator();
	while (IActor* candidate=iterator->Next())
	{
		if (!Enemy(candidate,actor) || (candidate->GetEntityId()==m_avoid && now<m_avoidUntil)) continue;
		const Vec3 delta=candidate->GetEntity()->GetWorldPos()-origin;
		const float distance=delta.GetLength();
		if (!(distance<m_profile.sightRange)) continue; // Also reject non-finite candidate positions.
		const Observation sample=candidate==old ? current : sense(*candidate,distance);
		if (!sample.visible) continue;
		EntityId obstruction=0;
		++m_visibleEnemies;
		const bool muzzle=movement.weaponPosition.IsValid() &&
			(ClearRay(actor,*candidate,movement.weaponPosition,AimPoint(*candidate),obstruction) ||
			 ClearRay(actor,*candidate,movement.weaponPosition,Eyes(*candidate),obstruction));
		const Vec3 forward=candidate->GetEntity()->GetWorldTM().GetColumn1().GetNormalizedSafe(FORWARD_DIRECTION);
		const bool facing=forward.Dot((-delta).GetNormalizedSafe(FORWARD_DIRECTION))>0.5f;
		const float score=m_profile.TargetUtility(distance,desired,muzzle,facing,
			candidate->GetEntityId()==m_retaliator && now<m_retaliatorUntil,float(actor.GetHealth()),hasAmmo)+HullUtility(launcher,launcher && InClosedHull(*candidate),rockets);
		if (candidate==old) oldScore=score;
		if (score>bestScore || (score==bestScore && best && candidate->GetEntityId()<best->GetEntityId()))
		{ best=candidate; bestScore=score; selected=sample; }
	}
	m_hitCue=0;
	if (remembered && m_visible && best && best!=old &&
		!m_profile.CanSwitchTarget(now-m_selectedAt,oldScore,bestScore)) best=old;
	if (BotConfig::Get().finish==1 && remembered && best && best!=old)
	{
		// DS-015: the hysteresis above only runs while the old target is visible - one 0.6 s scan behind a corner
		// switched instantly. Keep it for 1 s of lost sight; keep a target this bot has hurt (>= 30 HP in 5 s) for 2 s,
		// unless the bot itself is low and the newcomer is the one shooting it.
		// hard cap 6 s from the moment the bot had dealt 30 HP: someone else's damage cannot pin the target forever
		const bool finishing=m_dmgTarget==m_target && m_dmgDealt>=30.0f && now-m_dmgAt<5.0f && now-m_finishStart<6.0f && now-m_lastSeen<2.0f;
		const bool blink=!m_visible && now-m_lastSeen<1.0f;
		const bool threatened=best->GetEntityId()==m_retaliator && now<m_retaliatorUntil && actor.GetHealth()<40;
		if ((finishing || blink) && !threatened) best=old;
	}
	if (!best && remembered) return old;
	if (!best) { StopFire(); m_target=0; m_visible=false; return nullptr; }
	const EntityId previous=m_target;
	if (best->GetEntityId()!=previous)
	{
		StopFire(); m_target=best->GetEntityId(); m_selectedAt=now; m_nextAimChoice=0;
		m_nextBurst=m_profile.NextTargetBurst(m_nextBurst,now); m_shotBlocked=false;
		WB_LOG(2,"[WarsBots] TARGET CHOICE actor=%u old=%u target=%u skill=%s style=%s score=%.3f visible=%d health=%d ammo=%d.",
			actor.GetEntityId(),previous,m_target,BotProfile::SkillName(m_profile.skill),BotProfile::StyleName(m_profile.style),
			bestScore,m_visibleEnemies,actor.GetHealth(),hasAmmo?1:0);
		WB_LOG(2,"[WarsBots] Bot %u acquired enemy id=%u name=%s kind=%s.",actor.GetEntityId(),m_target,
			best->GetEntity()->GetName(),BotTargeting::Name(BotTargeting::Kind(best)));
	}
	if (best!=old) Observe(actor,*best,now,false,selected);
	return best;
}

// wb_bot_pro_fire: true while an ally is in the real fire line or during the 0.5 s hold after one was seen there.
// Shore server run: an ally 0.6 m from the muzzle slipped out of the lane for a frame and took a head shot 0.38 s
// after the hold, so once held the bot waits the 0.5 s out. Tests/test_bot_fire_lane_caller.py runs this method.
bool BotCombat::FriendlyHold(CActor& actor, IActor& target, IWeapon& weapon, const Vec3& viewPos, const Vec3& fireDir,
	const Vec3& shotPoint, float now)
{
	if (now < m_friendlyUntil)
	{
		if (now>=m_nextNoFireLog) { m_nextNoFireLog=now+0.5f; WB_LOG(2,"[WarsBots] NOFIRE actor=%u target=%u reason=friendly_hold.",actor.GetEntityId(),target.GetEntityId()); }
		return true;
	}
	const Vec3 aimEnd = viewPos + fireDir.GetNormalizedSafe(FORWARD_DIRECTION)*(shotPoint-viewPos).GetLength();
	const Vec3 firingPos = FiringPos(weapon,aimEnd,viewPos);
	if (const EntityId ally=AllyInLane(actor,firingPos,aimEnd-firingPos,(aimEnd-firingPos).GetLength()))
	{
		m_friendlyUntil=now+0.5f;
		if (now>=m_nextNoFireLog) { m_nextNoFireLog=now+0.5f; WB_LOG(2,"[WarsBots] NOFIRE actor=%u target=%u reason=friendly ally=%u.",actor.GetEntityId(),target.GetEntityId(),ally); }
		return true;
	}
	return false;
}

bool BotCombat::Attack(CActor& actor, IActor& target, float now, bool verbose)
{
	IWeapon* weapon = BotWeapons::Current(actor);
	if (!weapon || !m_visible || target.GetEntityId()!=m_target || !Enemy(&target, actor) || !CanSee(actor, target))
	{ StopFire(); return false; }
	// Detection can use eyes; shooting must also have a clear muzzle-to-chest ray.
	SMovementState muzzleState;
	actor.GetMovementController()->GetMovementState(muzzleState);
	EntityId obstruction = 0;
	// Muzzle ray to the chest, else to the head: the weapon sits lower/side of the eyes, so cover
	// that the eyes clear can still block the barrel. Report it so the brain can reposition.
	Vec3 shotPoint = m_target==target.GetEntityId() && m_visible ? m_lastAim : AimPoint(target);
	bool clear = muzzleState.weaponPosition.IsValid() &&
		ClearRay(actor, target, muzzleState.weaponPosition, shotPoint, obstruction);
	if (!clear && muzzleState.weaponPosition.IsValid())
	{
		shotPoint = (shotPoint-AimPoint(target)).GetLengthSquared()>.01f ? AimPoint(target) : Eyes(target)-Vec3(0,0,.08f);
		clear = ClearRay(actor, target, muzzleState.weaponPosition, shotPoint, obstruction);
	}
	m_shotBlocked = !clear;
	if (!clear)
	{
		if (now>=m_nextNoFireLog) { m_nextNoFireLog=now+0.5f; WB_LOG(2,"[WarsBots] NOFIRE actor=%u target=%u reason=blocked distance=%.2f.",actor.GetEntityId(),target.GetEntityId(),(shotPoint-muzzleState.weaponPosition).GetLength()); }
		StopFire(); return false;
	}
	if (BotWeapons::ReloadIfNeeded(actor, *weapon) || !BotWeapons::HasAmmunition(actor, *weapon))
	{
		if (now>=m_nextNoFireLog) { m_nextNoFireLog=now+0.5f; WB_LOG(2,"[WarsBots] NOFIRE actor=%u target=%u reason=ammo distance=%.2f clip=%d.",actor.GetEntityId(),target.GetEntityId(),(shotPoint-muzzleState.weaponPosition).GetLength(),weapon->GetFireMode(weapon->GetCurrentFireMode())?weapon->GetFireMode(weapon->GetCurrentFireMode())->GetAmmoCount():-1); }
		// DS-040: an empty weapon must not leave the bot standing; try another carried weapon next tick.
		if (BotConfig::Get().proFire==1) BotWeapons::SelectAvailable(actor);
		StopFire(); return false;
	}
	SMovementState state;
	actor.GetMovementController()->GetMovementState(state);
	Vec3 direction = (shotPoint - state.weaponPosition).GetNormalizedSafe(FORWARD_DIRECTION);
	// wb_bot_difficulty: per-skill fire gate (Elite 2 deg, Beginner 20); old gate 0.96 dot (~16 deg) for everyone
	float tolDeg=FireToleranceDeg(m_profile,(shotPoint-state.weaponPosition).GetLength());
	// DS-040: a close, clear target is a body-width target: 2 deg at <20 m stopped Elite fire for up to 2 s while
	// the view settled. Keep the long-range 2 deg, widen only the close-range body gate to 5 deg.
	if (BotConfig::Get().proFire==1 && m_profile.skill==BotSkill::Elite && (shotPoint-state.weaponPosition).GetLength()<20.0f) tolDeg=max(tolDeg,5.0f);
	const float gate=m_profile.turnRate>0.0f ? cosf(DEG2RAD(tolDeg)) : 0.96f;
	if (direction.Dot(state.fireDirection.GetNormalizedSafe(FORWARD_DIRECTION)) < gate)
	{
		if (now>=m_nextNoFireLog) { m_nextNoFireLog=now+0.5f; WB_LOG(2,"[WarsBots] NOFIRE actor=%u target=%u reason=aim distance=%.2f tol=%.1f dot=%.3f.",actor.GetEntityId(),target.GetEntityId(),(shotPoint-state.weaponPosition).GetLength(),tolDeg,direction.Dot(state.fireDirection.GetNormalizedSafe(FORWARD_DIRECTION))); }
		StopFire(); return false;
	}
	// Shore 03.11 (WarsBot_10 killed WarsBot_12): no burst while an ally stands near the real fire line; the brain
	// steps sideways for a moment. Not m_shotBlocked: a sniper on its spot only calls Attack when that flag is clear.
	// The bullet flies from the muzzle helper to the point the view aims at, range away along the fire direction.
	if (BotConfig::Get().proFire==1 && FriendlyHold(actor,target,*weapon,state.weaponPosition,state.fireDirection,shotPoint,now))
	{ StopFire(); return false; }
	IFireMode* mode=weapon->GetFireMode(weapon->GetCurrentFireMode());
    auto fire=BotFireControl::Plan(mode?mode->GetType():nullptr,mode?mode->GetFireRate():0,
        m_profile.reaction,m_burst,m_burstGap,mode?mode->GetSpinUpTime():0);
    if (m_firingWeapon && (now >= m_burstEnd || m_firingWeapon!=actor.GetCurrentItem()->GetEntityId())) StopFire();
	if (!m_firingWeapon && now >= m_nextBurst && weapon->CanFire())
	{
		m_firingWeapon = actor.GetCurrentItem()->GetEntityId();
		m_burstEnd = now + fire.holdSeconds;
		m_nextBurst = now + fire.startInterval;
		m_lastBurstRequest=now;
		weapon->StartFire();
		if (BotWeapons::HoldsLauncher(actor))
			WB_LOG(1,"[WarsBots] LAUNCHER fire actor=%u target=%u distance=%.1f.",actor.GetEntityId(),target.GetEntityId(),(shotPoint-state.weaponPosition).GetLength());
        if (fire.pulse) StopFire(); // release the native trigger; no repeated single-frame spam
		if (verbose) WB_LOG(2, "[WarsBots] Stock weapon burst requested weapon=%u target=%u.", actor.GetCurrentItem()->GetEntityId(), target.GetEntityId());
	}
	return m_firingWeapon != 0;
}
}
