#include "PortIncludes.h"
#define WB_BRAIN_BASE 15000
#include "BotBrainInternal.h"

namespace WarsBots
{
// wb_bot_launcher: the launcher is in the hands only while the target sits in a closed vehicle.
void BotBrain::UpdateLauncher(CPlayer& actor,IActor* enemy)
{
	const bool holding=BotWeapons::HoldsLauncher(actor);
	if (!holding && BotConfig::Get().launcher!=1) return;
	IItem* item=BotWeapons::Launcher(actor);
	if (!item) return;
	IVehicle* v=enemy ? enemy->GetLinkedVehicle() : nullptr;
	const bool closed=v && BotCombat::InClosedHull(*enemy);
	const float distance=v ? (v->GetEntity()->GetWorldPos()-actor.GetEntity()->GetWorldPos()).GetLength() : 0.f;
	const bool rockets=BotWeapons::HasAmmunition(actor,*item->GetIWeapon());
	const bool want=WantLauncher(closed,rockets,holding,distance,m_now-m_combat.LastBurstRequest());
	if (closed && holding && fabsf(v->GetDamageRatio()-m_hullLogged)>0.01f)
	{
		m_hullLogged=v->GetDamageRatio();
		WB_LOG(1,"[WarsBots] LAUNCHER hull actor=%u vehicle=%u damage=%.2f.",m_actorId,v->GetEntityId(),m_hullLogged);
	}
	const EntityId ride=v ? v->GetEntityId() : 0;
	if (ride!=m_rideSeen)
	{
		m_rideSeen=ride;
		if (v) WB_LOG(1,"[WarsBots] LAUNCHER target actor=%u vehicle=%u closed=%d distance=%.1f rockets=%d select=%d.",m_actorId,ride,
			closed?1:0,distance,rockets?1:0,item->CanSelect()?1:0);
	}
	if (want==holding || (want && !item->CanSelect())) return;
	m_combat.StopFire();
	if (want) g_pGame->GetIGameFramework()->GetIItemSystem()->SetActorItem(&actor,item->GetEntityId(),false);
	else BotWeapons::SelectAvailable(actor,true);
	if (BotWeapons::HoldsLauncher(actor)!=want) return; // nothing else to hold, or the item system refused
	WB_LOG(1,"[WarsBots] LAUNCHER %s actor=%u vehicle=%u distance=%.1f rockets=%d visible=%d.",want?"up":"down",m_actorId,
		v?v->GetEntityId():0,distance,rockets?1:0,m_combat.Visible()?1:0);
}

// A finished TAC or Singularity tank is on everybody's minimap and sounds the alarm (OnVehicleBuilt), so a bot may
// know where it is. Whoever still has rockets goes there; FindEnemy and UpdateLauncher take over once it is in sight.
bool BotBrain::UpdateTankHunt(CPlayer& actor,float decisionTime)
{
	const Vec3 feet=actor.GetEntity()->GetWorldPos();
	if (m_now>=m_nextHunt)
	{
		m_nextHunt=m_now+2.f;
		CGameRules* rules=g_pGame->GetGameRules();
		const int team=rules ? rules->GetTeam(m_actorId) : 0;
		const auto* own=team ? g_pGame->GetBotManager().TankPlan(team) : nullptr;
		IVehicle* tank=nullptr;
		if (team && !(own && own->Guard(m_actorId)) && BotWeapons::HasRockets(actor))
			for (const auto& mark : rules->GetMinimapEntities())
			{
				IVehicle* v=mark.type==2 ? g_pGame->GetIGameFramework()->GetIVehicleSystem()->GetVehicle(mark.entityId) : nullptr;
				const int side=v ? rules->GetTeam(mark.entityId) : 0;
				if (side && side!=team && !v->IsDestroyed()) { tank=v; break; }
			}
		const EntityId id=tank ? tank->GetEntityId() : 0;
		const bool fresh=id!=m_hunt;
		m_hunt=id; m_huntReach=false;
		m_huntReach=tank && GoalAround(actor,tank->GetEntity()->GetWorldPos(),0);
		if (fresh && m_hunt)
			WB_LOG(1,"[WarsBots] LAUNCHER hunt actor=%u vehicle=%u distance=%.1f reach=%d.",m_actorId,m_hunt,
				(tank->GetEntity()->GetWorldPos()-feet).GetLength(),m_huntReach?1:0);
	}
	if (!m_hunt || !m_huntReach) return false;
	return WalkToGoal(actor,decisionTime);
}

// The cover chosen by PlanHqTanks stays with its own tank from the moment it is built until the attack ends. Each bot
// has its own side of the tank, 10 m or more away: a rocket hurts everybody within 5 m. A visible enemy still comes first.
bool BotBrain::UpdateTankEscort(CPlayer& actor,float decisionTime)
{
	CGameRules* rules=g_pGame->GetGameRules();
	const auto* plan=rules ? g_pGame->GetBotManager().TankPlan(rules->GetTeam(m_actorId)) : nullptr;
	const int side=plan && plan->tank ? plan->Cover(m_actorId) : -1;
	IVehicle* tank=side>=0 ? g_pGame->GetIGameFramework()->GetIVehicleSystem()->GetVehicle(plan->tank) : nullptr;
	if (!tank || tank->IsDestroyed()) { m_escort=0; return false; }
	const Vec3 at=tank->GetEntity()->GetWorldPos();
	if (m_escort!=plan->tank || m_now>=m_nextHunt)
	{
		m_nextHunt=m_now+1.f;
		// Diagonals of the hull, never the lane in front of it.
		const Vec3 ahead=tank->GetEntity()->GetWorldRotation().GetColumn1();
		const float turn=atan2f(ahead.y,ahead.x)/0.392699f;
		m_huntReach=GoalAround(actor,at,32+((int(floorf(turn+0.5f))+2+4*side)%16+16)%16);
		if (m_escort!=plan->tank)
			WB_LOG(1,"[WarsBots] TANK ESCORT actor=%u vehicle=%u side=%d distance=%.1f reach=%d.",m_actorId,plan->tank,side,
				(at-actor.GetEntity()->GetWorldPos()).GetLength(),m_huntReach?1:0);
		m_escort=plan->tank;
	}
	return m_huntReach && WalkToGoal(actor,decisionTime);
}

// The factory pad can be an island, so take the nearest point around the vehicle that can be walked to.
bool BotBrain::GoalAround(CPlayer& actor,const Vec3& at,int first)
{
	auto* mesh=CurrentNavMesh();
	if (!mesh || !mesh->Ready()) return false;
	const Vec3 feet=actor.GetEntity()->GetWorldPos();
	const RidePoint park={at.x,at.y,at.z}, from={feet.x,feet.y,feet.z};
	NavQueryBounds water;
	const auto* bounds=WaterStartBounds(m_blackboard,feet.z,water) ? &water : nullptr;
	for (int k=first;k<HqTank::kAround;++k)
	{
		const RidePoint s=HqTank::Around(park,k);
		RidePoint p;
		if (!mesh->Project(s.data(),p.data(),0.35f,2.f,3.f) || !mesh->Reachable(from.data(),p.data(),2.6f,bounds)) continue;
		m_huntGoal=Vec3(p[0],p[1],p[2]);
		return true;
	}
	return false;
}

bool BotBrain::WalkToGoal(CPlayer& actor,float decisionTime)
{
	const Vec3 feet=actor.GetEntity()->GetWorldPos();
	if (m_psHoldTarget) ResetPSHold(g_pGame->GetGameRules()->GetTeam(m_actorId));
	m_ride={};
	Change(State::SEARCHING_ENEMY);
	const Vec3 step=Steer(feet,m_huntGoal);
	WBI_MOVETO(step,step+Vec3(0,0,1.2f));
	TravelGait((m_huntGoal-feet).GetLength());
	ExecuteIntent(actor,decisionTime);
	return true;
}

void BotBrain::UpdateCombat(BotInstance& bot,CPlayer& actor,float decisionTime)
{
	const bool visible = m_combat.Visible();
	const Vec3 destination = m_combat.LastPosition();
	m_blackboard.enemy=m_combat.Target(); m_blackboard.visible=visible;
	m_blackboard.lastEnemyPosition=destination;
	const float distance = (destination - actor.GetEntity()->GetWorldPos()).GetLength();
	m_blackboard.distance=distance;
	// C-022: hold the best primary for this fight distance; not mid-burst, at most every 2 s (switch costs time).
	if (BotConfig::Get().weaponRank==1 && !BotWeapons::HoldsLauncher(actor) && m_now>=m_nextRangeSelect && m_now-m_combat.LastBurstRequest()>0.5f)
	{
		// wb_bot_pro_fire: a switch costs 0.6-1 s without shooting -> mid-fight only for a clear gain, at most every 4 s
		const bool pro=BotConfig::Get().proFire==1 && visible;
		m_nextRangeSelect=m_now+(pro?4.0f:2.0f); BotWeapons::SelectForRange(actor,distance,pro?0.3f:0.12f);
	}
    Vec3 aim=m_combat.LastAim();
    if(m_trackedTarget!=m_combat.Target() || m_trackedSelection!=m_combat.SelectedAt()) {
        SMovementState movement;actor.GetMovementController()->GetMovementState(movement);
        m_trackedAim=movement.eyePosition+movement.fireDirection.GetNormalizedSafe(FORWARD_DIRECTION)*max(1.f,distance);
        m_trackedTarget=m_combat.Target();m_trackedSelection=m_combat.SelectedAt();
    }
    if (BotConfig::Get().aimModel==1) aim=AimModelPoint(actor,aim,distance,decisionTime); // C-038
    else
    {
    // Track only the last observed/cached point. No velocity extrapolation or hidden query.
    m_trackedAim+=(aim-m_trackedAim)*BotAimControl::Alpha(m_profile,decisionTime);
    aim=m_trackedAim;
    const float error=BotAimControl::ErrorRadius(m_profile,distance);
	const float t = m_now + m_phase;
	aim += Vec3(sinf(t * 2.7f), cosf(t * 1.9f), sinf(t * 1.3f) * 0.3f) * error;
    }
	IItem* held=actor.GetCurrentItem();
	const float desiredRange=m_profile.WeaponRange(held?held->GetEntity()->GetClass()->GetName():nullptr,m_life+unsigned(m_number));
	const bool disadvantage=m_profile.retreatHealth>0 && (m_blackboard.health<=m_profile.retreatHealth ||
		(m_profile.skill==BotSkill::Elite && m_combat.VisibleEnemies()>=2 && m_blackboard.health<60));
	if (disadvantage && m_now>=m_nextWithdraw)
	{
		m_withdrawUntil=m_now+2.5f; m_nextWithdraw=m_now+5.0f;
		m_withdrawCoverValid=false;
		if (BotConfig::Get().withdrawCover==1)
		{
			// DS-044 #2: back off to a reachable cover spot that breaks LOS to the threat, not 4 m into the open.
			int n=0; const CoverCandidate* spots=CurrentCover(n);
			const Vec3 feet=actor.GetEntity()->GetWorldPos();
			const Vec3 chest=destination+Vec3(0,0,1.3f);
			NavMeshCore* mesh=CurrentNavMesh();
			const float from[3]={feet.x,feet.y,feet.z};
			const int i=spots ? PickCover(spots,n,TVec{feet.x,feet.y,feet.z},TVec{destination.x,destination.y,destination.z},desiredRange,
				[&](const TVec& p){
					const float q[3]={p.x,p.y,p.z};
					return (!mesh || mesh->Reachable(from,q)) && !EyeRayClear(actor,Vec3(p.x,p.y,p.z+1.6f),chest);
				}, 8.0f) : -1;
			if (i>=0) { m_withdrawCover=Vec3(spots[i].p.x,spots[i].p.y,spots[i].p.z); m_withdrawCoverValid=true; m_nextWithdrawPick=m_now+0.5f; }
			else { m_withdrawUntil=0; }
		}
		const bool aborted=BotConfig::Get().withdrawCover==1 && !m_withdrawCoverValid;
		WB_LOG(2,"[WarsBots] TACTIC actor=%u skill=%s style=%s action=%s health=%d energy=%.1f distance=%.1f visible=%d cover=%d.",
			actor.GetEntityId(),BotProfile::SkillName(m_profile.skill),BotProfile::StyleName(m_profile.style),
			aborted?"withdraw_abort":"withdraw",m_blackboard.health,m_blackboard.energy,distance,visible?1:0,m_withdrawCoverValid?1:0);
	}
	if (m_now<m_withdrawUntil)
	{
		if (BotConfig::Get().withdrawCover==1 && m_withdrawCoverValid)
		{
			const Vec3 feet=actor.GetEntity()->GetWorldPos();
			WBI_MOVETO(Steer(feet,m_withdrawCover),aim);
		}
		else
		{
			const Vec3 away=(actor.GetEntity()->GetWorldPos()-destination).GetNormalizedSafe(FORWARD_DIRECTION);
			WBI_MOVETO(actor.GetEntity()->GetWorldPos()+away*4.0f,aim);
		}
		m_intent.strafe=visible; m_intent.combat=BotCombatIntent::Aim;
		// wb_bot_pro_fire: a player backs off shooting, not just aiming
		if (BotConfig::Get().proFire==1 && visible && distance<=m_profile.fireRange && m_now>=std::max(m_stateTime,m_combat.SelectedAt())+m_profile.reaction)
			m_intent.combat=BotCombatIntent::Fire;
		WBI(suitMode,NANOMODE_DEFENSE);
		if (!BotPaceEnabled() && !visible && m_profile.useSpeed && m_blackboard.energy>120 && m_now>=m_blackboard.damagedUntil)
		{ WBI(gait,BotGait::Sprint); WBI(suitMode,NANOMODE_SPEED); m_intent.combat=BotCombatIntent::None; }
		ExecuteIntent(actor,decisionTime); return;
	}
	if (TryVantageCombat(bot,actor,aim,distance,visible,decisionTime)) return;
	m_lastFightTarget=m_combat.Target(); m_lastFightPos=destination;
	if (BotConfig::Get().tactics==1)
	{
		if (!visible && UpdateHoldAngle(bot,actor,destination,distance,desiredRange,decisionTime)) return;
		if (visible && m_hold.Phase()!=HoldPhase::None) m_hold.Update(m_now,TVec{0,0,0},true);
	}
	// DS-034: a target moving around holdRange flipped ATTACKING/CHASING every decision (2,768 times in playtest 3);
	// once attacking, keep attacking a visible target for at least 0.5 s.
	// DS-043 P1: stateCommit 2 widens the band to holdRange+4 (or preferredRange+6) and holds it for 1.5 s.
	const int commitMode=BotConfig::Get().stateCommit;
	const float attackHold=commitMode>=2?1.5f:0.5f;
	const bool attackDwell = commitMode>=1 && m_state == State::ATTACKING && m_now - m_stateTime < attackHold;
	const float leaveRange = commitMode>=2 ? max(m_profile.holdRange+4.0f,m_profile.preferredRange+6.0f) : m_profile.holdRange;
	if (visible && (attackDwell || distance <= (m_state == State::ATTACKING ? leaveRange : m_profile.engageRange)))
	{
        UpdateAttacking(actor,destination,aim,distance,desiredRange);
    }else{
        UpdateChasing(actor,destination,aim,distance,visible);
    }
    UpdateCombatPost(bot,actor,decisionTime);
}

// wb_bot_tactics: the target just broke line of sight -> hold the angle from a nearby cover spot that still sees its
// last position (BotTactics.h). Returns true when this tick was handled.
bool BotBrain::UpdateHoldAngle(BotInstance& bot,CPlayer& actor,const Vec3& threat,float distance,float desiredRange,float decisionTime)
{
	const float sinceSeen=m_combat.LastSeen()>0 ? m_now-m_combat.LastSeen() : 1e9f;
	if (!m_hold.Begin(unsigned(m_combat.Target()),m_now,sinceSeen,distance,m_traits.holder,m_rng+unsigned(m_decisionSerial)*40503u))
		return false;
	const Vec3 feet=actor.GetEntity()->GetWorldPos();
	if (m_hold.Phase()==HoldPhase::None)
	{
		int n=0; const CoverCandidate* spots=CurrentCover(n);
		const Vec3 chest=threat+Vec3(0,0,1.3f);
		const int i=spots ? PickCover(spots,n,TVec{feet.x,feet.y,feet.z},TVec{threat.x,threat.y,threat.z},desiredRange,
			[&](const TVec& p){ return EyeRayClear(actor,Vec3(p.x,p.y,p.z+1.6f),chest); }) : -1;
		if (i<0) { m_hold.Fail(); return false; }
		m_hold.Assign(spots[i].p,m_now,3.0f+2.0f*Rand01());
		WB_LOG(2,"[WarsBots] #%d HOLD angle from (%.1f,%.1f,%.1f) on (%.1f,%.1f,%.1f) actor=%u.",m_number,spots[i].p.x,spots[i].p.y,spots[i].p.z,threat.x,threat.y,threat.z,actor.GetEntityId());
	}
	const HoldPhase ph=m_hold.Update(m_now,TVec{feet.x,feet.y,feet.z},false);
	if (ph!=HoldPhase::Move && ph!=HoldPhase::Hold) return false;
	const Vec3 aim=threat+Vec3(0,0,1.3f);   // pre-aim the spot where it disappeared, chest height
	Change(State::CHASING_ENEMY);
	if (ph==HoldPhase::Move)
	{
		const TVec& s=m_hold.Spot();
		WBI_MOVETO(Steer(feet,Vec3(s.x,s.y,s.z)),aim); m_intent.strafe=true; WBI(gait,BotGait::Run);
	}
	else { WBI(move,false); WBI(aim,aim); }
	m_intent.combat=BotCombatIntent::Aim;
	UpdateCombatPost(bot,actor,decisionTime);
	return true;
}

bool BotBrain::TryVantageCombat(BotInstance& bot,CPlayer& actor,const Vec3& aim,float distance,bool visible,float decisionTime)
{
	if ((BotConfig::Get().vantage!=1 && BotConfig::Get().highGround!=1) || m_vantage.Phase()!=VantagePhase::Hold || distance<=12.0f)
		return false;
	// owner 25.10: a sniper on its spot fights from there (elite marksmen lying down: spread x0.33) instead of
	// running off the roof toward the target
	Change(visible ? State::ATTACKING : State::SEARCHING_ENEMY);
	WBI(move,false); WBI(aim,aim);
	if (m_traits.prone>0.5f) m_intent.stance=STANCE_PRONE;
	if (visible && !m_combat.ShotBlocked())
		m_intent.combat=m_now>=std::max(m_stateTime,m_combat.SelectedAt())+m_profile.reaction?BotCombatIntent::Fire:BotCombatIntent::Aim; // DS-035: one clock, not 2x reaction
	else
		m_intent.combat=BotCombatIntent::Aim; // hold angle on last seen position from the sniper spot
	UpdateCombatPost(bot,actor,decisionTime);
	return true;
}

void BotBrain::UpdateAttacking(CPlayer& actor,const Vec3& destination,const Vec3& aim,float distance,float desiredRange)
{

		// Retreat locally when crowded; obstruction checks still forbid unsafe steps.
		if (distance < (m_retreating ? m_profile.retreatExit : m_profile.retreatEnter))
		{
			m_retreating = true;
			Vec3 away = (actor.GetEntity()->GetWorldPos()-destination).GetNormalizedSafe(FORWARD_DIRECTION);
			WBI_MOVETO(actor.GetEntity()->GetWorldPos()+away*3.0f,aim);
			m_intent.combat=BotCombatIntent::Aim;
			// wb_bot_pro_fire: point blank is the moment to shoot, not to only aim while stepping back
			if (BotConfig::Get().proFire==1 && m_now>=std::max(m_stateTime,m_combat.SelectedAt())+m_profile.reaction)
				m_intent.combat=BotCombatIntent::Fire;
			m_intent.strafe=true;
		}
		else
        {
            m_retreating=false;
            if (m_now>=m_nextStrafe)
            {
                m_strafeSide=-m_strafeSide;
                m_nextStrafe=m_now+m_profile.strafePeriod+m_profile.strafeJitter*float((m_life+unsigned(m_number))%3);
            }
            Vec3 toward=destination-actor.GetEntity()->GetWorldPos(); toward.z=0;
            toward.NormalizeSafe(FORWARD_DIRECTION);
            Vec3 lateral(-toward.y,toward.x,0);
            // wb_bot_difficulty: a Beginner does not strafe - only closes / opens the distance
            Vec3 travel=lateral*float(m_profile.fightStrafe?m_strafeSide:0)+toward*clamp_tpl((distance-desiredRange)*0.1f,-0.5f,0.5f);
            // DS-024 #1: no-strafe used to walk 4 m toward the target even at the right distance (close -> retreat ->
            // close loop). Inside a deadband around desiredRange a non-strafing bot plants its feet and shoots.
            const bool plant=!m_profile.fightStrafe && fabsf(distance-desiredRange)<=2.0f+0.15f*desiredRange;
            travel.NormalizeSafe(lateral);
            // Eyes see the target but the barrel is blocked by cover: step out (forward and to
            // the current strafe side) instead of standing and staring; flip side if it persists.
            // wb_bot_pro_fire: an ally in the fire line - step sideways, not forward into it
            const bool friendly=m_combat.FriendlyBlocked(m_now);
            if (friendly) travel=lateral*float(m_strafeSide);
            else if (m_combat.ShotBlocked())
            {
                if (m_shotBlockedSince<=0) m_shotBlockedSince=m_now;
                if (m_now-m_shotBlockedSince>0.4f)
                {
                    travel=(toward*0.8f+lateral*float(m_strafeSide)*0.6f).GetNormalizedSafe(toward);
                    if (m_now-m_shotBlockedSince>2.5f) { m_strafeSide=-m_strafeSide; m_shotBlockedSince=m_now; }
                }
            }
            else m_shotBlockedSince=0;
            if (plant && m_shotBlockedSince<=0 && !friendly) { WBI(move,false); WBI(aim,aim); }
            else WBI_MOVETO(actor.GetEntity()->GetWorldPos()+travel*4.0f,aim);
            m_intent.strafe=true;
            // fragmovies: duels are strafe + hop, never standing in the open (normal jump: Armor only)
            if (BotConfig::Get().tactics==1 && m_blackboard.mode==NANOMODE_DEFENSE && m_intent.jump==BotJump::None &&
                m_jumpStrafe.Want(m_now,m_blackboard.grounded,distance,m_profile.fightJump>=0.0f?m_profile.fightJump:m_traits.jumper,m_rng+unsigned(m_decisionSerial)*2654435761u))
                WBI(jump,BotJump::Normal);
        }
		Change(State::ATTACKING);
		m_intent.combat=m_now>=std::max(m_stateTime,m_combat.SelectedAt())+m_profile.reaction?BotCombatIntent::Fire:BotCombatIntent::Aim; // DS-035: one clock, not 2x reaction
		// Just got hit: sometimes a Strength jump to break the enemy's aim (native jump, energy cost).
		const bool freshHit = m_blackboard.damagedUntil - m_now > 2.4f && m_blackboard.damagedUntil != m_lastHitSeen;
		if (freshHit)
		{
			m_lastHitSeen = m_blackboard.damagedUntil;
			if (m_blackboard.grounded && m_blackboard.energy >= 110.0f && m_now >= m_nextDodge && Rand01() < m_profile.dodgeChance)
			{ WBI(jump,BotJump::Strength); WBI(suitMode,NANOMODE_STRENGTH); m_nextDodge=m_now+4.0f; }
		}

}

void BotBrain::UpdateChasing(CPlayer& actor,const Vec3& destination,const Vec3& aim,float distance,bool visible)
{

		Change(State::CHASING_ENEMY);
		WBI_MOVETO(Steer(actor.GetEntity()->GetWorldPos(),destination),aim);
		// A visible target beyond engage range is still shot at while closing in, like a player
		// with a rifle would; outside fireRange or without LOS the bot only moves.
		if (visible && distance <= m_profile.fireRange)
		{
			m_intent.strafe=true;
			m_intent.combat=m_now>=std::max(m_stateTime,m_combat.SelectedAt())+m_profile.reaction?BotCombatIntent::Fire:BotCombatIntent::Aim; // DS-035: one clock, not 2x reaction
		}
		else m_combat.StopFire();
		// Running into geometry toward a target we cannot see: give it up and roam instead.
		if (!visible && m_blackboard.blocked) { if (m_chaseBlockedSince<=0) m_chaseBlockedSince=m_now; }
		else m_chaseBlockedSince=0;
		if (m_chaseBlockedSince>0 && m_now-m_chaseBlockedSince>m_profile.blockedChasePatience)
		{
			if (m_verbose) WB_LOG(1, "[WarsBots] #%d chase abandoned target=%u (blocked, not visible).", m_number, m_combat.Target());
			g_pGame->GetBotManager().Nav().ReportStuck(actor.GetEntity()->GetWorldPos(),actor.GetEntityId());
			m_combat.Reset(); m_chaseBlockedSince=0; m_patrolUntil=0; m_detour=true;
		}
		if (!visible || BotPaceEnabled()) TravelGait(distance); // hunting a hidden target: Speed travel like a player
		else
		{
			WBI(gait,m_profile.useSpeed && distance>(m_blackboard.mode==NANOMODE_SPEED?m_profile.sprintChaseRange-2.0f:m_profile.sprintChaseRange) && m_now-m_stateTime>0.4f && m_blackboard.energy>(m_blackboard.mode==NANOMODE_SPEED?50.0f:100.0f)?BotGait::Sprint:BotGait::Run);
			if (m_intent.gait==BotGait::Sprint) WBI(suitMode,NANOMODE_SPEED);
		}


}

void BotBrain::UpdateCombatPost(BotInstance& bot,CPlayer& actor,float decisionTime)
{

	ExecuteIntent(actor,decisionTime);
	if (bot.GetActor()!=&actor) return;
	IWeapon* activeWeapon=BotWeapons::Current(actor);
	const bool protect=m_now-m_combat.LastBurstRequest()<4.0f ||
		m_now-m_combat.SelectedAt()<0.75f || (activeWeapon && activeWeapon->IsReloading());

}

static_assert(__LINE__ < 3000, "Brain telemetry range exhausted");
}
