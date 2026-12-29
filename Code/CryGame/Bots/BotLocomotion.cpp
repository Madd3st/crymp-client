#include "PortIncludes.h"
#include "CryGame/Bots/BotLog.h"
#include "CryGame/Bots/BotPace.h"
#include "CryGame/Bots/BotLocomotion.h"
#include "CryGame/Game.h"
#include "CryGame/Bots/BotManager.h"
#include "CryGame/Actors/Player/Player.h"
#include "CryCommon/CryAction/IMovementController.h"

namespace WarsBots
{
namespace
{
bool Ray(CPlayer& actor, const Vec3& from, const Vec3& delta, ray_hit& hit)
{
	IItem* held = actor.GetCurrentItem();
	return gEnv->pPhysicalWorld->RayWorldIntersection(from,delta,ent_all,
		rwi_stop_at_pierceable|rwi_colltype_any,&hit,1,actor.GetEntity()->GetPhysics(),
		held ? held->GetEntity()->GetPhysics() : nullptr) != 0;
}
}
void BotLocomotion::Reset()
{
	m_movement.Reset(); m_pending=m_airborne=m_strength=m_sprinting=false;
	m_requested=m_startZ=m_apex=m_nextLog=0;
}
void BotLocomotion::Stop(CPlayer& actor)
{
	m_movement.Stop(actor);
	actor.SetWarsBotActions(false,false,STANCE_STAND);
	actor.SetWarsBotSwimDown(false);   // Codex #41: a stopped bot never keeps the native swim descent
	const float nextLog=m_nextLog; Reset(); m_nextLog=nextLog;
}
void BotLocomotion::Refused(CPlayer& actor, const char* reason, float now)
{
	if (now >= m_nextLog) { WB_LOG(2, "[WarsBots] ACTION REFUSED: %s actor=%u.",reason,actor.GetEntityId()); m_nextLog=now+2.0f; }
}
void BotLocomotion::Observe(CPlayer& actor, BotBlackboard& state, float now)
{
	if (state.health<=0) { if (m_pending || m_airborne) Stop(actor); return; }
	// Water is a native movement state, not a grounded landing. Clear the land-jump carry without publishing a fake landing.
	if (state.waterMovement) { m_pending=m_airborne=m_strength=false; return; }
	if (m_pending && !state.grounded && state.velocity.z>0.2f)
	{
		m_pending=false; m_airborne=true;
		actor.PublishWarsBotJump(m_strength);
        g_pGame->GetBotManager().Demo().Jump(actor.GetEntityId(),m_strength);
		WB_LOG(2, "[WarsBots] JUMP TAKEOFF: strength=%d vz=%.2f energy=%.1f actor=%u.",m_strength?1:0,state.velocity.z,state.energy,actor.GetEntityId());
	}
	if (m_pending && now-m_requested>1.0f) { m_pending=false; Refused(actor,"jump_not_accepted_by_native_movement",now); }
	if (m_airborne)
	{
		m_apex=max(m_apex,state.position.z);
		if (state.grounded)
		{
			WB_LOG(2, "[WarsBots] JUMP LANDING: strength=%d rise=%.2f displacementZ=%.2f energy=%.1f actor=%u.",m_strength?1:0,m_apex-m_startZ,state.position.z-m_startZ,state.energy,actor.GetEntityId());
            g_pGame->GetBotManager().Demo().Land(actor.GetEntityId(),m_apex-state.position.z);
			m_airborne=false;
            if(BotPaceEnabled())state.nextJump=now+.5f;
		}
	}
}
BotJump BotLocomotion::Obstacle(CPlayer& actor, const Vec3& direction) const
{
	ray_hit hit;
	const Vec3 feet=actor.GetEntity()->GetWorldPos();
	if (!Ray(actor,feet+Vec3(0,0,0.4f),direction*1.5f,hit)) return BotJump::None;
	if (Ray(actor,feet+Vec3(0,0,1.8f),direction*2.0f,hit)) return BotJump::None;
	const bool strength=Ray(actor,feet+Vec3(0,0,1.0f),direction*2.0f,hit);
	if (!JumpSpace(actor,direction,true,strength)) return BotJump::None;
	return strength?BotJump::Strength:BotJump::Normal;
}
bool BotLocomotion::JumpSpace(CPlayer& actor, const Vec3& direction, bool moving, bool strength, bool climb) const
{
	const Vec3 feet=actor.GetEntity()->GetWorldPos();
	ray_hit hit;
	// Conservative standing clearance; never infer a safe jump just from the low obstacle ray.
	for (float side : {-0.3f,0.0f,0.3f})
		if (Ray(actor,feet+Vec3(-direction.y*side,direction.x*side,1.65f),Vec3(0,0,strength?7.0f:2.5f),hit)) return false;
	Vec3 landing=feet+direction*(moving?(strength?3.0f:2.0f):0.0f);
	// SPEC-004 climb (wb_bot_unstick exit step only): the landing may be uphill on a slope - higher start of the down ray,
	// rise up to 1.0 m (normal) / 2.8 m (Strength), a walkable normal down to 0.6 (~53 deg) like the far touchdown below.
	// Every other jump keeps the flat-ground rule.
	const float rayUp=climb?(strength?3.5f:1.5f):(strength?3.0f:1.0f);
	if (!Ray(actor,landing+Vec3(0,0,rayUp),Vec3(0,0,-(rayUp+1.0f)),hit) || hit.n.z<(climb?0.6f:0.75f)) return false;
	landing=hit.pt;
	const Vec3 normal=hit.n;
	const float rise=landing.z-feet.z;
	if (climb ? (rise>(strength?2.8f:1.0f) || rise<-(strength?1.5f:0.6f)) : fabs_tpl(rise)>(strength?1.5f:0.6f)) return false;
	// the arc check runs parallel to feet->landing at head height, so it also clears an uphill landing
	if (moving && Ray(actor,feet+Vec3(0,0,strength?2.5f:1.3f),landing-feet,hit)) return false;
	// A moving Strength jump carries ~5-6 m: the far touchdown must not be a ledge drop either.
	if (moving && strength)
	{
		ray_hit far;
		const Vec3 farPoint=feet+direction*5.5f;
		// climb: 5.5 m up a 41 deg slope is ~4.8 m higher - start the probe above it, not inside the hill
		const float farUp=climb?6.0f:3.0f;
		if (!Ray(actor,farPoint+Vec3(0,0,farUp),Vec3(0,0,-(farUp+3.0f)),far) || far.n.z<0.6f || far.pt.z<feet.z-2.5f) return false;
	}
	// climb: on a slope the body stands off the surface along its normal (0.4 m straight up is inside a 41 deg slope)
	primitives::sphere body; body.r=0.35f; body.center=climb?landing+normal*0.45f:landing+Vec3(0,0,0.4f);
	IPhysicalEntity* skip[2]; int skipCount=0;
	if (IPhysicalEntity* bodyPhysics=actor.GetEntity()->GetPhysics()) skip[skipCount++]=bodyPhysics;
	IItem* held=actor.GetCurrentItem();
	if (held && held->GetEntity()->GetPhysics()) skip[skipCount++]=held->GetEntity()->GetPhysics();
	geom_contact* contact=nullptr;
	const float collision=gEnv->pPhysicalWorld->PrimitiveWorldIntersection(body.type,&body,Vec3(0,0,1.3f),
		ent_static|ent_terrain|ent_rigid|ent_sleeping_rigid|ent_living,&contact,0,
		(geom_colltype_player<<rwi_colltype_bit)|rwi_stop_at_pierceable,0,0,0,skip,skipCount);
	return collision<=0.001f;
}
bool BotLocomotion::Execute(CPlayer& actor, const BotIntent& intent, BotBlackboard& state, float now, float dt)
{
	const bool pace=BotPaceEnabled();
	// SPEC-006a p. 4; cleared on every other tick
	actor.SetWarsBotSwimVertical(state.waterMovement ? (intent.swimDown ? -1 : intent.swimUp ? 1 : 0) : 0);
    if (!state.canMove) { Stop(actor); Refused(actor,"movement_state",now); return false; }
	const Vec3 direction=(intent.destination-state.position).GetNormalizedSafe(actor.GetBaseQuat().GetColumn1());
	const bool strength=intent.jump==BotJump::Strength;
	bool jump=false;
	if (intent.jump!=BotJump::None)
	{
		if (state.waterMovement) Refused(actor,"jump_swimming",now);
		else if (!state.grounded || m_pending || m_airborne) Refused(actor,"jump_not_grounded_or_pending",now);
		else if (intent.stance==STANCE_PRONE || actor.GetStance()==STANCE_PRONE) Refused(actor,"jump_prone",now);
		else if (now<state.nextJump) Refused(actor,"jump_cooldown",now);
		else if (strength && (!state.suitActive || state.mode!=NANOMODE_STRENGTH || state.energy<(pace?70.f:90.f))) Refused(actor,"jump_strength_mode_or_energy",now);
		else if (!strength && state.mode==NANOMODE_STRENGTH) Refused(actor,"normal_jump_waiting_for_defense",now);
		else if (!intent.linkJump && !JumpSpace(actor,direction,intent.move,strength,intent.unstickClimb)) Refused(actor,"jump_clearance_or_landing",now);
		else
		{
			jump=true; m_pending=true; m_strength=strength; m_requested=now;
			m_startZ=m_apex=state.position.z; state.nextJump=now+(pace?.5f:3.f);
			WB_LOG(2, "[WarsBots] BOT ACTION: JUMP strength=%d energy=%.1f actor=%u.",strength?1:0,state.energy,actor.GetEntityId());
		}
	}
	// Let a validated jump carry forward through the low obstruction; never a position change.
    const bool eligible=intent.move && !state.waterMovement && intent.gait==BotGait::Sprint &&
        (pace?intent.combat!=BotCombatIntent::Fire:intent.combat==BotCombatIntent::None) &&
        state.grounded && state.suitActive && !jump && !m_pending && !m_airborne && !actor.WarsBotWeaponFiring();
    const bool sprint=eligible && (pace?PaceSprintEnergy(m_sprinting,state.energy):state.energy>45.f);
    m_sprinting=sprint;
    const EStance stance=state.waterMovement?STANCE_SWIM:intent.stance;
    bool accepted=false;
    if(intent.move){
        const float base=intent.gait==BotGait::Walk?1.3f:(pace?actor.GetStanceMaxSpeed(stance):2.5f);
        const float pseudo=pace?actor.CalculatePseudoSpeed(sprint):-1.f;
        // DS-070: ProcessSwimming applies the request in view space (PlayerMovement.cpp:835-836) and the WarsBot view
        // follows the aim while strafing (Player.cpp:5085-5090), so strafing in water would swim toward the aim.
        const bool strafe=intent.strafe && !state.waterMovement;
        const auto step=intent.trapStep ? BotMovement::Step::Retreat :
            intent.queueAlign ? BotMovement::Step::QueueAlign :
            intent.linkProbe>0.f && !state.waterMovement ? BotMovement::Step::LinkRun : BotMovement::Step::Travel;
        const float probe=sprint?2.7f:1.5f;
        accepted=m_movement.Move(actor,intent.destination,intent.aim,dt,base,stance,
            step==BotMovement::Step::LinkRun ? min(probe,intent.linkProbe) : probe,
            (jump||m_pending||m_airborne)&&!state.waterMovement,strafe,pseudo,intent.meshPath,intent.arrive,state.waterMovement,step);
    }else {m_movement.Stop(actor);m_movement.Aim(actor,intent.aim);}
	state.blocked=intent.move && !accepted;
	actor.SetWarsBotActions(sprint && accepted,intent.move && accepted,stance);
	CMovementRequest request;
	request.SetStance(jump?STANCE_STAND:stance);
	if (jump) request.SetJump();
	actor.GetMovementController()->RequestMovement(request);
	return accepted;
}
// DS-107: while the native ladder is active, ordinary canMove/SafeStep must not Stop the climb. This still goes
// through BotMovement::Move and the real movement controller, so ProcessMovementOnLadder receives desiredVelocity.y.
bool BotLocomotion::ExecuteLadder(CPlayer& actor, const Vec3& moveTo, const Vec3& aim, float dt, bool nativeAttached)
{
	const SPlayerStats* stats=actor.GetPlayerStats();
	actor.SetWarsBotSwimDown(false);
	if (!nativeAttached || !stats || !stats->isOnLadder.Value() || stats->isExitingLadder) return false;
	// The SafeStep exception exists only while the native ladder is attached. Approach and post-exit settle call
	// the ordinary safe executor instead.
	// PlayerMovementController divides desired speed by stance speed. Supply normal full forward input, not 1 m/s
	// (which would become a ~0.25 m/s climb and exhaust the route deadline before reaching the 9.5 m shaft top).
	// DS-124: the native non-sprint input value is CPlayer::CalculatePseudoSpeed(false) == 1.0
	// (Player.cpp:2503-2515), not BotMovement's 0.3/0.5 fallback. Match this graph input to the native value;
	// the bot still uses a move target rather than human delta input. This does not prove the exit root cause.
	const bool accepted = m_movement.Move(actor, moveTo, aim, dt, actor.GetStanceMaxSpeed(STANCE_STAND), STANCE_STAND, 1.5f,
		nativeAttached, false, actor.CalculatePseudoSpeed(false), false, 0.5f, false);
	actor.SetWarsBotActions(false, accepted, STANCE_STAND);
	if (!accepted) m_movement.Aim(actor, aim);
	return accepted;
}
void BotLocomotion::Look(CPlayer& actor, const Vec3& target) { m_movement.Look(actor, target); }
}
