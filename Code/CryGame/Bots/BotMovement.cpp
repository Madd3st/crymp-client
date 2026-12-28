#include "PortIncludes.h"
#include "CryGame/Bots/BotMovement.h"
#include "CryGame/Bots/BotConfig.h"
#include "CryGame/Bots/BotLog.h"
#include "CryGame/Actors/Actor.h"
#include "CryGame/Actors/Player/Player.h"
#include "CryCommon/CryAction/IItemSystem.h"
#include "CryCommon/CryAction/IMovementController.h"

namespace WarsBots
{
void BotMovement::Reset() { m_sampleTime = 0; m_avoidTime = 0; m_side = 1; }

void BotMovement::Stop(CActor& actor)
{
	static_cast<CPlayer&>(actor).SetWarsBotMotion(actor.GetEntity()->GetWorldRotation().GetColumn1(),0,
		actor.GetEntity()->GetWorldPos()+actor.GetEntity()->GetWorldRotation().GetColumn1()*10.0f+Vec3(0,0,1.4f));
	if (auto* controller = actor.GetMovementController())
	{
		CMovementRequest request;
		request.ClearMoveTarget();
		request.SetDesiredSpeed(0);
		request.SetPseudoSpeed(0);
		controller->RequestMovement(request);
	}
}

void BotMovement::Aim(CActor& actor, const Vec3& target)
{
	static_cast<CPlayer&>(actor).SetWarsBotMotion(target-actor.GetEntity()->GetWorldPos(),0,target);
	if (auto* controller = actor.GetMovementController())
	{
		CMovementRequest request;
		request.SetLookTarget(target);
		request.SetAimTarget(target);
		request.SetFireTarget(target);
		request.SetBodyTarget(target);
		request.SetStance(STANCE_STAND);
		request.SetAllowStrafing(true);
		controller->RequestMovement(request);
	}
}

void BotMovement::Look(CActor& actor, const Vec3& target)
{
	static_cast<CPlayer&>(actor).SetWarsBotAim(target);
	if (auto* controller = actor.GetMovementController())
	{
		CMovementRequest request;
		request.SetLookTarget(target);
		request.SetAimTarget(target);
		request.SetFireTarget(target);
		controller->RequestMovement(request);
	}
}

bool BotMovement::SafeStep(CActor& actor, const Vec3& direction, float probe, bool meshGuided, float slope, bool waterMovement, const char*& reason, bool retreat) const
{
	reason="no_physics";
	if (!gEnv->pPhysicalWorld || !actor.GetEntity()->GetPhysics())
		return false;
	const Vec3 feet = actor.GetEntity()->GetWorldPos();
	IItem* held = actor.GetCurrentItem();
	IPhysicalEntity* heldPhysics = held ? held->GetEntity()->GetPhysics() : nullptr;
	ray_hit hit;
	const unsigned flags = rwi_stop_at_pierceable | rwi_colltype_any;
	// Keep centre and both shoulder probes. A back face immediately beside
	// the capsule can be the exit from an existing overlap at a ladder.
	auto bodyClear=[&](float grade)
	{
		for (float side : {-0.3f,0.0f,0.3f})
		for (float height : {0.4f,1.1f,1.6f})
		{
			if (meshGuided && height<1.f) continue;
			const Vec3 origin=feet+Vec3(-direction.y*side,direction.x*side,height);
			const Vec3 delta=(direction+Vec3(0,0,grade))*probe;
			auto blocked=[&](Vec3 start,Vec3 ray) {
				return gEnv->pPhysicalWorld->RayWorldIntersection(start,ray,ent_all,flags,&hit,1,
					actor.GetEntity()->GetPhysics(),heldPhysics)!=0;
			};
			if (!blocked(origin,delta)) continue;
			if (retreat && side!=0.f && !waterMovement && std::fabs(grade)<0.05f &&
				hit.pCollider && hit.pCollider->GetType()==PE_STATIC && hit.dist>=0.f &&
				hit.dist<0.4f && hit.n.Dot(direction)>0.95f)
			{
				// Recheck the remainder, including any front face behind this one.
				const float offset=hit.dist+0.002f;
				if (offset<probe && !blocked(origin+direction*offset,delta+direction*(-offset))) continue;
			}
			reason=height<1.f ? "knee" : height<1.5f ? "chest" : "head";
			if (BotConfig::Get().physicsDiagnostics==1 && BotConfig::Get().qaMotion>=1 && BotConfig::Get().qaMotion<=3)
			{
				auto* entity=hit.pCollider ? gEnv->pEntitySystem->GetEntityFromPhysics(hit.pCollider) : nullptr;
				WB_LOG(1,"[WarsBots] MOTOR HIT actor=%u dir=(%.2f,%.2f) side=%.1f height=%.1f dist=%.3f point=(%.2f,%.2f,%.2f) normal=(%.2f,%.2f,%.2f) collider=%u part=%d",
					actor.GetEntityId(),direction.x,direction.y,side,height,hit.dist,hit.pt.x,hit.pt.y,hit.pt.z,hit.n.x,hit.n.y,hit.n.z,entity ? entity->GetId() : 0u,hit.partid);
			}
			return false;
		}
		return true;
	};
	const bool clear=bodyClear(slope);
	if (waterMovement) { if (clear) reason="water"; return clear; }
	const float run=probe-0.3f;
	auto support=[&](float ahead,float lift) {
		// Raising the origin must not change the maximum drop of three metres.
		return gEnv->pPhysicalWorld->RayWorldIntersection(feet+direction*ahead+Vec3(0,0,0.6f+lift),
			Vec3(0,0,-3.6f-lift),ent_terrain|ent_static|ent_rigid|ent_sleeping_rigid,
			flags,&hit,1,actor.GetEntity()->GetPhysics())!=0;
	};
	if (clear && support(run,0.f)) { reason="clear"; return true; }
	if (clear) reason="no_floor";
	// A long mesh segment averages the grade. On a bank the local ground can
	// rise above the old floor-ray origin or intersect a chest ray. Retry only
	// over a supported incline, never past a vertical face or over a void.
	if (!meshGuided || slope<=0.f || run<0.2f || (!clear && hit.n.z<0.65f)) return false;
	if (!support(run,run) || hit.n.z<0.65f) return false;
	const float rise=hit.pt.z-feet.z;
	if (rise<=0.f || rise>run || !support(run*0.5f,run*0.5f) || hit.n.z<0.65f) return false;
	const float mid=hit.pt.z-feet.z;
	if (std::fabs(mid-rise*0.5f)>0.45f || mid>run*0.5f) return false;
	if (!bodyClear(max(slope,rise/run))) return false;
	reason="incline";
	return true;
}

// Detour cannot certify the part before the first polygon. Check the actual
// body (including knees) and reject gaps, ledges and a floor on another level.
bool BotMovement::MeshEntryClear(CActor& actor, const Vec3& goal, const char*& reason) const
{
	const Vec3 feet=actor.GetEntity()->GetWorldPos();
	const float dx=goal.x-feet.x, dy=goal.y-feet.y, dz=goal.z-feet.z;
	const float d=std::hypot(dx,dy);
	reason="entry_bounds";
	if (!(d>.05f && d<=1.75f && std::fabs(dz)<=.7f)) return false;
	const Vec3 dir(dx/d,dy/d,0);
	if (!SafeStep(actor,dir,d+.3f,false,dz/d,false,reason,false)) return false;
	const int n=int(std::ceil(d/.25f));
	float last=feet.z;
	for (int i=1;i<=n;++i)
	{
		const float t=float(i)/n;
		const Vec3 at=feet+Vec3(dx,dy,dz)*t;
		ray_hit floor;
		reason="entry_support";
		if (!gEnv->pPhysicalWorld->RayWorldIntersection(at+Vec3(0,0,.4f),Vec3(0,0,-.8f),
			ent_static|ent_terrain,rwi_stop_at_pierceable|rwi_colltype_any,&floor,1,actor.GetEntity()->GetPhysics()))
			return false;
		if (!(floor.n.z>=.65f && std::fabs(floor.pt.z-last)<=.3f && std::fabs(floor.pt.z-at.z)<=.3f)) return false;
		last=floor.pt.z;
	}
	reason="entry_clear";
	return true;
}

bool BotMovement::Move(CActor& actor, const Vec3& destination, const Vec3& lookAt, float dt, float speed, EStance stance, float probe, bool jumpTraverse, bool strafe, float pseudo, bool meshGuided, float arrive, bool waterMovement, TrapLeg leg)
{
	auto* controller = actor.GetMovementController();
	if (!controller) return false;
	const Vec3 feet = actor.GetEntity()->GetWorldPos();
	Vec3 direction = destination - feet;
	direction.z = 0;
	// Height differences are not a reason to stop: walking horizontally toward a target on another
	// level is how ramps and stairs get found without a pathfinder. Only arrival stops here.
	(void)jumpTraverse;
	if (direction.GetLengthSquared() < arrive * arrive)
	{
		Stop(actor);
		Aim(actor, lookAt);
		return false;
	}
	const float distance = direction.GetLength();
	direction.NormalizeSafe();
	// C-074: when corner following owns arrival (wb_bot_corners) the destination is a corner the mesh already cleared;
	// obstacles beyond it are the next leg's business. A 1.5/2.7 m probe near a corner hits the wall behind it.
	float slope = 0;
	if (meshGuided && arrive < 0.5f)
	{
		probe = min(probe, distance + 0.3f);
		// Body rays follow the leg's slope: on stairs the steps rise ~1 m per 1.5 m and level rays at 1.1/1.6 m hit
		// them - the bot declared the stairs a wall and dithered at the bottom (owner playtest 25.10 hotspot 1290,1350).
		slope = clamp_tpl((destination.z - feet.z) / max(distance, 0.5f), -1.0f, 1.0f);
	}
	if (m_sampleTime == 0) m_sample = feet;
	m_sampleTime += dt;
	if (m_sampleTime >= 2.0f)
	{
		if ((feet - m_sample).GetLengthSquared2D() < 0.09f)
		{
			m_avoidTime = 1.2f;
			m_side = -m_side;
		}
		m_sampleTime = 0;
	}
	m_avoidTime = max(0.0f, m_avoidTime - dt);
	const char* reason=jumpTraverse ? "jump" : "avoid";
	const bool entry=leg==TrapLeg::MeshEntry, retreat=leg==TrapLeg::Step;
	bool safe = entry ? (!jumpTraverse && !waterMovement && MeshEntryClear(actor,destination,reason)) :
		jumpTraverse || ((retreat || m_avoidTime <= 0) && SafeStep(actor, direction, probe, meshGuided, slope, waterMovement, reason,retreat));
	float turn=0.f;
	const char* last="none";
	auto trace=[&](bool accepted) {
		if (BotConfig::Get().physicsDiagnostics==1)
			WB_LOG(1,"[WarsBots] MOTOR actor=%u pos=(%.2f,%.2f,%.2f) goal=(%.2f,%.2f,%.2f) direct=%s turn=%.2f last=%s safe=%d accepted=%d slope=%.2f probe=%.2f mesh=%d",
				actor.GetEntityId(),feet.x,feet.y,feet.z,destination.x,destination.y,destination.z,reason,turn,last,int(safe),int(accepted),slope,probe,int(meshGuided));
	};
	m_turned = false;
	if (!safe && !entry)
	{
		// Wider fan, including backing out of corners.
		for (float angle : {m_side * 0.8f, -m_side * 0.8f, m_side * 1.57f, -m_side * 1.57f, m_side * 2.36f, -m_side * 2.36f, 3.14159f})
		{
			Vec3 candidate = Quat::CreateRotationZ(angle) * direction;
			if (SafeStep(actor, candidate, probe, meshGuided, 0.f, waterMovement,last)) { direction = candidate; safe = true; turn=angle; m_turned = fabs_tpl(angle) > 1.6f; break; }
		}
	}
	if (!safe) { trace(false); Stop(actor); Aim(actor, lookAt); return false; }
	static_cast<CPlayer&>(actor).SetWarsBotMotion(direction,speed,lookAt,strafe);
	CMovementRequest request;
	request.SetMoveTarget(entry ? destination : feet + direction * 2.0f);
	request.SetDesiredSpeed(speed);
	request.SetPseudoSpeed(pseudo>=0.f?pseudo:(speed<2.0f?0.3f:0.5f));
	request.SetStance(stance);
	request.SetLookTarget(lookAt);
	request.SetAimTarget(lookAt);
	request.SetFireTarget(lookAt);
	request.SetBodyTarget(strafe ? lookAt : feet + direction * 4.0f);
	request.SetAllowStrafing(strafe);
	const bool accepted=controller->RequestMovement(request);
	trace(accepted);
	return accepted;
}
}
