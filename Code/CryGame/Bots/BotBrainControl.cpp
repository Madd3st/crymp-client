#include "PortIncludes.h"
#define WB_BRAIN_BASE 24000
#include "BotBrainInternal.h"

namespace WarsBots
{
// Log changes in the command sent to locomotion. A path query alone cannot
// distinguish arrival, a stopped capture and an override by a recovery step.
void BotBrain::TraceSquadMove(int requestedWriter, bool requestedMove)
{
	const auto& i=m_intent;
	auto& last=m_lastMoveTrace;
	if (!i.psAction || BotConfig::Get().pathTrace!=1) { last.action=nullptr; return; }
	const bool replaced=requestedWriter!=i.why.move || requestedMove!=i.move;
	if (last.action==i.psAction && last.target==m_psTarget && last.owner==i.psOwner &&
		last.writer==i.why.move && last.move==i.move && last.replaced==replaced &&
		(last.goal-i.psGoal).GetLengthSquared()<0.01f) return;
	last={i.psAction,m_psTarget,i.psOwner,i.why.move,i.move,replaced,i.psGoal};
	WB_LOG(2,"[WarsBots] #%d MOVE DECISION actor=%u move=%d reason=%s requested=%s writer=%d target=%d owner=%d goal=(%.2f,%.2f,%.2f) step=(%.2f,%.2f,%.2f)",
		m_number,m_actorId,int(i.move),replaced?"override":i.psAction,i.psAction,int(i.why.move),m_psTarget,i.psOwner,
		i.psGoal.x,i.psGoal.y,i.psGoal.z,i.destination.x,i.destination.y,i.destination.z);
}

void BotBrain::ExecuteIntent(CPlayer& actor, float dt)
{
    const int requestedWriter=m_intent.why.move;
    const bool requestedMove=m_intent.move;
    if (RecoverTrap(actor)) { m_lastMoveTrace.action=nullptr; return; }
	// DS-043 P1: hold a destination inside one state. A new state resets the commit in Change(); trap/link override it.
	if (BotConfig::Get().stateCommit>=2)
	{
		if (m_link.Active() || m_trap.Level()>=2) m_move.Reset();
		else if (m_intent.move)
		{
			const Vec3 d=m_intent.destination;
			if (!m_move.Valid(d.x,d.y,d.z,m_now))
			{
				const DecisionOwner owner=OwnerOf(m_state);
				if (!m_move.Has() || m_moveOwner==owner) { m_move.Set(d.x,d.y,d.z,m_now); m_moveOwner=owner; }
				else
				{
					float x=0,y=0,z=0; m_move.Get(x,y,z);
					m_intent.MoveTo(Vec3(x,y,z),m_intent.aim);
					m_intent.why.move=WB_BRAIN_LINE;
					if (m_verbose) WB_LOG(2,"[WarsBots] #%d MOVE COMMIT hold owner=%d actor=%u.",m_number,int(m_moveOwner),actor.GetEntityId());
				}
			}
		}
	}
    ApplyLookPolicy(actor); // C-033, wb_bot_look
	if (m_now<m_testModeUntil && m_testMode>=0 && m_intent.combat==BotCombatIntent::None && m_intent.jump==BotJump::None)
		WBI(suitMode,static_cast<ENanoMode>(m_testMode));
	m_blackboard.obstacleJump=BotJump::None;
	m_intent.linkJump=false; m_intent.unstickStrength=false; m_intent.unstickClimb=false;
	m_link.SetBlockedFailFast(BotConfig::Get().linkFailFast==1); // DS-048, default OFF
	if (BotConfig::Get().ladder!=1) CancelLadderQueue("ladder_off");
	if (BotConfig::Get().ladder==1 && ApplyLadderExecutor(actor)) { m_lastMoveTrace.action=nullptr; return; } // DS-107: immediate/exclusive ownership
	if (!m_trapResort.Active() && BotConfig::Get().jumpLinks==1) ApplyLinkExecutor(actor); else m_link.Reset(); // C-036
	UpdateUnstick(actor); // SPEC-004, wb_bot_unstick (default OFF)
	// wb_bot_jump_sanity: on a navmesh path the mesh already proved the way (jumps come from baked links); the low
	// obstacle rays read stair steps as a wall and asked for Strength jumps at every staircase (149 of 364, owner
	// playtest 25.10). Trap recovery still jumps (level 3) when stuck.
	const bool obstacleJumps=!m_intent.queueAlign && !(BotConfig::Get().jumpSanity==1 && m_intent.meshPath && m_trap.Level()<2);
	if (obstacleJumps && !m_trapResort.Active() && !m_link.Active() && m_unstickSteps.Step()==UnstickStep::None && m_intent.move && m_blackboard.grounded && m_now>=m_blackboard.nextJump && m_now>=m_testUntil &&
        !(m_trap.Level()>=2 && m_now<m_trapStepUntil))
	{
		const Vec3 direction=(m_intent.destination-m_blackboard.position).GetNormalizedSafe(FORWARD_DIRECTION);
		m_blackboard.obstacleJump=m_locomotion.Obstacle(actor,direction);
		if (m_blackboard.obstacleJump!=BotJump::None && m_intent.combat==BotCombatIntent::None)
		{
			WBI(jump,m_blackboard.obstacleJump);
			WBI(suitMode,m_intent.jump==BotJump::Strength?NANOMODE_STRENGTH:NANOMODE_DEFENSE);
	}
}
	if (!m_blackboard.grounded && m_blackboard.velocity.z < -3.0f)
		WBI(suitMode,NANOMODE_DEFENSE); // Armor before landing: native suit absorbs fall damage.
	else if (!m_blackboard.grounded && static_cast<const SPlayerStats*>(actor.GetActorStats())->jumped && m_blackboard.mode==NANOMODE_STRENGTH && m_intent.jump==BotJump::None)
		WBI(suitMode,NANOMODE_STRENGTH);
	if (!m_link.Active() && !BotPaceEnabled() && (m_now<m_blackboard.damagedUntil || m_intent.combat!=BotCombatIntent::None || m_blackboard.energy<45.0f) && m_intent.jump!=BotJump::Strength)
	{ WBI(suitMode,NANOMODE_DEFENSE); if (m_intent.gait==BotGait::Sprint) WBI(gait,BotGait::Run); }
	if(BotPaceEnabled() && m_intent.jump==BotJump::Strength)m_speedTravel=false;
    if(!m_link.Active() && BotPaceEnabled() && m_intent.jump!=BotJump::Strength && (m_now<m_blackboard.damagedUntil || m_intent.combat==BotCombatIntent::Fire)){WBI(suitMode,NANOMODE_DEFENSE);m_speedTravel=false;}
    if (BotConfig::Get().suitPolicy==1 && !m_link.Active() && !m_intent.unstickStrength) ApplySuitPolicy(actor); // roadmap 12: the last word on the suit mode
    // DS-040 (wb_bot_pro_fire): a visible enemy inside the hold range must not sprint. Native fire is blocked while
    // sprinting; C-112 had 12 visible combat gaps / 116.5 s at 60-89 % sprint. After the suit policy on purpose.
    if (ProFireBlocksSprint(BotConfig::Get().proFire==1,m_blackboard.visible,m_blackboard.distance,m_profile.holdRange,m_intent.jump!=BotJump::None,m_intent.gait==BotGait::Sprint))
    { WBI(gait,BotGait::Run); m_speedTravel=false; if (m_intent.suitMode==NANOMODE_SPEED) WBI(suitMode,NANOMODE_DEFENSE); } // DS-043 (c): no Speed suit in the fight either
    if (m_cornerSlow && !m_link.Active() && m_intent.jump==BotJump::None)
    { // wb_bot_corners: no sprint / Speed into a sharp turn; after the suit policy on purpose (c071: 6.3 m/s down the 1 m Steelmill stair, overshoot)
        if (m_intent.gait==BotGait::Sprint) WBI(gait,BotGait::Run);
        if (m_intent.suitMode==NANOMODE_SPEED) { WBI(suitMode,NANOMODE_DEFENSE); m_speedTravel=false; }
    }
    // At 10 m/s the last three metres before the 7 m queue take only
    // three decision ticks. Brake before the corner, while still on deck.
    if (BotConfig::Get().ladder==1 && BotConfig::Get().subExit==1 && m_meshPathActive &&
        m_intent.move && m_intent.meshPath && m_intent.combat==BotCombatIntent::None &&
        m_blackboard.grounded && !m_blackboard.waterMovement && m_intent.jump==BotJump::None &&
        !m_link.Active() && !m_trapResort.Active() && m_unstickSteps.Step()==UnstickStep::None)
    {
        const Vec3& feet=m_blackboard.position;
        const float p[3]={feet.x,feet.y,feet.z};
        for (const NavPathLink& link : m_pathLinks)
        {
            if (size_t(link.corner)<m_pathIndex) continue;
            if (SlowLadderLink(link.kind==NavLinkLadder,link.a,link.b) && NearLinkStart(p,link.a,10.f,.5f))
            {
                WBI(gait,BotGait::Walk);
                m_speedTravel=false;
                if (m_intent.suitMode==NANOMODE_SPEED) WBI(suitMode,NANOMODE_DEFENSE);
            }
            break; // links are in path order, never slow a jump run-up
        }
    }
    const bool suitReady=m_suit.Apply(actor,m_intent.suitMode,m_blackboard,m_now,m_profile.cloakApproach,(m_intent.linkJump || m_intent.unstickStrength) && m_intent.suitMode==NANOMODE_STRENGTH);
	if(!suitReady && m_intent.gait==BotGait::Sprint){
        if(BotPaceEnabled() && m_intent.jump==BotJump::None){m_speedTravel=false;WBI(suitMode,NANOMODE_DEFENSE);m_suit.Apply(actor,NANOMODE_DEFENSE,m_blackboard,m_now);}
        else WBI(gait,BotGait::Run);
    }
	TraceSquadMove(requestedWriter,requestedMove);
	// SPEC-006a p. 4: native swim descent only during the swim-out under a hull (flag-gated through m_subSwim)
	m_intent.swimDown = SubSwimDescending();
	m_intent.swimUp = SubSwimAscending();
	if (BotConfig::Get().botTurnCap==1)
	{
		BotIntent capped=m_intent; capped.aim=CappedLook(actor); // C-044: the decision tick never snaps the view
		m_locomotion.Execute(actor,capped,m_blackboard,m_now,dt);
	}
	else m_locomotion.Execute(actor,m_intent,m_blackboard,m_now,dt);
	// T-1 step 1: which rule decided this tick (source lines of BotBrain.cpp), logged when the suit request changes or
	// a jump is requested - the before/after evidence for the control-frame refactor.
	if (m_intent.suitMode!=m_lastSuitRequest || m_intent.jump!=BotJump::None)
		WB_LOG(2,"[WarsBots] #%d INTENT WHY suit=%d@%d jump=%d@%d gait=%d@%d move=%d@%d aim@%d state=%s actor=%u.",m_number,
			int(m_intent.suitMode),m_intent.why.suitMode,int(m_intent.jump),m_intent.why.jump,int(m_intent.gait),m_intent.why.gait,
			m_intent.move?1:0,m_intent.why.move,m_intent.why.aim,StateName(),actor.GetEntityId());
	m_lastSuitRequest=m_intent.suitMode;
	// wb_bot_pro_fire: a cloaked bot that wants to fire drops cloak now (Armor) instead of waiting on the suit policy
	if (BotConfig::Get().proFire==1 && m_intent.combat==BotCombatIntent::Fire && m_blackboard.mode==NANOMODE_CLOAK)
	{ WBI(suitMode,NANOMODE_DEFENSE); m_suit.Apply(actor,NANOMODE_DEFENSE,m_blackboard,m_now); }
	if (m_intent.combat==BotCombatIntent::Fire && m_blackboard.mode!=NANOMODE_CLOAK)
	{
		IActor* target=g_pGame->GetIGameFramework()->GetIActorSystem()->GetActor(m_combat.Target());
		if (target) m_combat.Attack(actor,*target,m_now,m_verbose); else m_combat.StopFire();
}
	else m_combat.StopFire();
	if (BotConfig::Get().weaponHandling==1)
	{
		// DS-035: zoom a visible target at >12 m even while chasing (20-30 m hits were fired with hip spread).
		const bool visibleTarget=m_combat.Target() && m_combat.Visible();
		const float dist=visibleTarget ? (m_combat.LastPosition()-m_blackboard.position).GetLength() : -1.0f;
		const bool fighting=m_intent.combat!=BotCombatIntent::None && visibleTarget;
		const bool zoomFar=visibleTarget && dist>12.0f;
		if (fighting || zoomFar)
			BotWeapons::Handle(actor,dist/max(0.2f,m_profile.zoomScale),m_blackboard.suitActive && m_blackboard.mode==NANOMODE_CLOAK);
		else
			BotWeapons::Handle(actor,dist,m_blackboard.suitActive && m_blackboard.mode==NANOMODE_CLOAK);
	}
}

// ---------------------------------------------------------------------------------------------- sprint C-047
// C-033 look policy (BotLookPolicy.h): without a visible target look ~3 m ahead along the path, at a point of interest
// (hidden enemy's last position, the weapon being fetched) only with a clear eye ray or when it is very close.
// Fixes C-042: bots looked exactly at their aim point through walls (no_route fallback aims at the far goal).
void BotBrain::ApplyLookPolicy(CPlayer& actor)
{
	// No actor target owns this sightline. Keep the HQ aim through the normal turn cap.
	if (m_hq.weapon && !m_intent.move && m_intent.combat==BotCombatIntent::Aim) return;
	if (BotConfig::Get().botLook!=1 || m_now<m_testUntil || m_vantage.Phase()==VantagePhase::Hold) return; // a held sniper spot owns the view
	if (m_combat.Target() && m_combat.Visible()) { m_look.Reset(); return; } // a seen target owns the view
	const Vec3 feet=actor.GetEntity()->GetWorldPos();
	const Vec3 eye=feet+Vec3(0,0,1.6f);
	LookInput in;
	in.now=m_now; in.eye=LookVec{eye.x,eye.y,eye.z};
	const Vec3 view=actor.GetViewRotation().GetColumn1();
	in.viewYaw=RAD2DEG(atan2f(view.x,view.y));
    in.viewPitch=RAD2DEG(atan2f(view.z,sqrtf(view.x*view.x+view.y*view.y)));
    in.pathActive=m_intent.move;
	in.speed=m_blackboard.velocity.GetLength2D();
	Vec3 interest(0,0,0), heard(0,0,0); bool hasInterest=false;
	if (m_combat.Target() && !m_combat.Visible()) { interest=m_combat.LastPosition()+Vec3(0,0,1.2f); hasInterest=true; }
	else if (BotConfig::Get().botPerception==1 && m_combat.Heard(m_now,2.5f,heard))
	{ interest=heard+Vec3(0,0,1.2f); hasInterest=true; } // C-037 hearing: glance at a gunshot (clear-ray rule still applies)
	else if (IEntity* item=gEnv->pEntitySystem->GetEntity(m_upgradeTarget?m_upgradeTarget:m_weaponTarget))
	{ interest=item->GetWorldPos(); hasInterest=true; }
	LookVec pts[8]; int n=0;
	// Swimming is view-relative. Direct boarding and temporary swim legs
	// bypass the cached corners. Keep the usual LOS and turn limits.
	if (m_intent.move && (m_intent.swimToBoard || (m_blackboard.swimming &&
		m_travel.IsSwimStep(m_now,m_intent.destination.x,m_intent.destination.y))))
		pts[n++]=LookVec{m_intent.destination.x,m_intent.destination.y,feet.z};
	else
		for (size_t i=m_pathIndex; i<m_path.size() && n<8; ++i) pts[n++]=LookVec{m_path[i].x,m_path[i].y,m_path[i].z};
	if (n==0 && m_intent.move)
	{
		// No route (BotNav fallback): look where the body actually goes, not at the far goal behind the wall.
		Vec3 v=m_blackboard.velocity; v.z=0;
		Vec3 dir=v.GetLength2D()>1.0f ? v.GetNormalized() : Vec3(m_intent.destination.x-feet.x,m_intent.destination.y-feet.y,0).GetNormalizedSafe(actor.GetBaseQuat().GetColumn1());
		const Vec3 ahead=feet+dir*4.0f;
		pts[n++]=LookVec{ahead.x,ahead.y,ahead.z};
	}
	unsigned lookRays=0;
	if (n)
	{
		in.hasCorner=true;
		in.corner=ClearPathLookAhead(LookVec{feet.x,feet.y,feet.z},pts,n,lookRays,
            [&](const LookVec& p){return EyeRayClear(actor,eye,Vec3(p.x,p.y,p.z));});
	}
    if(hasInterest && lookRays<2){
        ++lookRays;in.hasInterest=true;in.interest=LookVec{interest.x,interest.y,interest.z};
        in.interestRayClear=EyeRayClear(actor,eye,interest);
    }
	if (BotConfig::Get().threatScan==1)
	{
		// wb_bot_threat_scan: now and then a 0.6 s glance at a high sniper spot ahead with a clear eye ray
		const int skill=m_profile.skill==BotSkill::Beginner?0:m_profile.skill==BotSkill::Veteran?2:m_profile.skill==BotSkill::Elite?3:1;
		const float period=ThreatScanPeriod(skill);
		if (period>0.0f && m_now<m_glanceUntil) { in.hasGlance=true; in.glance=LookVec{m_glancePt.x,m_glancePt.y,m_glancePt.z}; }
		else if (period>0.0f && m_now>=m_nextGlance)
		{
			m_nextGlance=m_now+period*(0.7f+0.6f*Rand01());
			if (VantageMap* map=CurrentVantage())
			{
				std::vector<float> xyz; xyz.reserve(size_t(map->Count())*3);
				for (int i=0;i<map->Count();++i) { const VSpot& s=map->Spot(i); xyz.push_back(s.x); xyz.push_back(s.y); xyz.push_back(s.z); }
				const float travel=in.hasCorner ? BotLookPolicy::YawTo(in.eye,in.corner) : in.viewYaw;
				int pick[3]; const int n=ThreatScanCandidates(xyz.data(),map->Count(),eye.x,eye.y,eye.z,travel,pick,3);
				// own budget: the path look-ahead may already have spent its rays (C-098: 0 glances logged)
				for (int k=0;k<n;++k)
				{
					const VSpot& s=map->Spot(pick[k]); const Vec3 p(s.x,s.y,s.z+1.4f);
					if (EyeRayClear(actor,eye,p)) { m_glancePt=p; m_glanceUntil=m_now+0.6f; in.hasGlance=true; in.glance=LookVec{p.x,p.y,p.z};
						WB_LOG(2,"[WarsBots] #%d GLANCE spot=(%.1f,%.1f,%.1f) actor=%u.",m_number,p.x,p.y,p.z,actor.GetEntityId()); break; }
				}
			}
		}
	}
	const LookOutput o=m_look.Update(in);
	const float yaw=DEG2RAD(o.yaw), pitch=DEG2RAD(o.pitch);
	WBI(aim,eye+Vec3(sinf(yaw)*cosf(pitch),cosf(yaw)*cosf(pitch),sinf(pitch))*8.0f);
    if(m_lookDiagnostics<128 && m_now>=m_nextLookDiagnostic && BotConfig::Get().moveTrace!=0){
        static const char* const names[]={"keep","target","attacker","interest","path","next","glance"};
        const unsigned reason=static_cast<unsigned>(o.reason);
        WB_LOG(2,"[WarsBots] LOOK TRACE actor=%u reason=%s state=%s active=%d speed=%.2f interest=%d clear=%d rays=%u eye=(%.3f,%.3f,%.3f) corner=(%.3f,%.3f,%.3f) aim=(%.3f,%.3f,%.3f)",
            actor.GetEntityId(),reason<6?names[reason]:"invalid",StateName(),in.pathActive?1:0,in.speed,in.hasInterest?1:0,in.interestRayClear?1:0,lookRays,
            eye.x,eye.y,eye.z,in.corner.x,in.corner.y,in.corner.z,m_intent.aim.x,m_intent.aim.y,m_intent.aim.z);
        ++m_lookDiagnostics;m_nextLookDiagnostic=m_now+1.f;
    }
}

bool BotBrain::EyeRayClear(CPlayer& actor,const Vec3& from,const Vec3& to) const
{
	if (!gEnv->pPhysicalWorld) return false;
	ray_hit hit;
	IItem* held=actor.GetCurrentItem();
	IPhysicalEntity* heldPhysics=held ? held->GetEntity()->GetPhysics() : nullptr;
	return gEnv->pPhysicalWorld->RayWorldIntersection(from,to-from,ent_terrain|ent_static|ent_rigid|ent_sleeping_rigid,
		rwi_stop_at_pierceable|rwi_colltype_any,&hit,1,actor.GetEntity()->GetPhysics(),heldPhysics)==0;
}

// C-044: bots turned the view up to ~2000 deg/s in one 31 ms server tick (owner demo 23:33: >720 deg/s in 9.5 % of samples,
// humans 0.6 %), which reads as lag. The view now rotates toward the decided look point at a per-skill rate every frame.
float BotBrain::TurnRate() const
{
	if (m_profile.turnRate>0.0f) return m_profile.turnRate; // wb_bot_difficulty
	switch (m_profile.skill)
	{
	case BotSkill::Beginner: return 400.0f;
	case BotSkill::Veteran: return 800.0f;
	case BotSkill::Elite: return 900.0f;
	default: return 720.0f;
	}
}

void BotBrain::UpdateTurnCap(CPlayer& actor,float dt)
{
	if (m_now<m_testUntil) { m_lookValid=false; return; }
	if (m_intent.aim.IsZero()) return; // No decided look point yet after start/revive.
	const Vec3 eye=actor.GetEntity()->GetWorldPos()+Vec3(0,0,1.6f);
	Vec3 want=m_intent.aim-eye;
	const float dist=want.GetLength();
	if (dist<0.2f) return;
	want/=dist;
	if (!m_lookValid) { m_lookDir=actor.GetViewRotation().GetColumn1().GetNormalizedSafe(want); m_lookValid=true; }
	const float maxStep=DEG2RAD(TurnRate())*dt;
	const float angle=acos_tpl(clamp_tpl(m_lookDir.Dot(want),-1.0f,1.0f));
	if (angle<=maxStep) m_lookDir=want;
	else
	{
		Vec3 axis=m_lookDir.Cross(want);
		if (axis.GetLengthSquared()<1e-8f) axis=Vec3(0,0,1); // exactly behind: turn around the vertical
		axis.Normalize();
		m_lookDir=(Quat::CreateRotationAA(maxStep,axis)*m_lookDir).GetNormalizedSafe(want);
	}
	m_locomotion.Look(actor,eye+m_lookDir*max(2.0f,dist));
}

Vec3 BotBrain::CappedLook(CPlayer& actor) const
{
	if (!m_lookValid) {
        const Vec3 eye=actor.GetEntity()->GetWorldPos()+Vec3(0,0,1.6f);
        return eye+actor.GetViewRotation().GetColumn1()*max(2.0f,(m_intent.aim-eye).GetLength());
    }
	const Vec3 eye=actor.GetEntity()->GetWorldPos()+Vec3(0,0,1.6f);
	return eye+m_lookDir*max(2.0f,(m_intent.aim-eye).GetLength());
}

// C-038 aim model (BotAimModel.h): flick to a new target with a Fitts-like duration and an end error, then track with
// lag + partial lead, plus Ornstein-Uhlenbeck hand noise - instead of a low-pass filter plus fixed 2.7/1.9/1.3 Hz sines
// (the "ellipse" the owner saw as aim wandering). Uses only the observed/cached aim point (no hidden query).
Vec3 BotBrain::AimModelPoint(CPlayer& actor,const Vec3& observed,float distance,float dt)
{
	SMovementState movement; actor.GetMovementController()->GetMovementState(movement);
	const Vec3 eye=movement.eyePosition;
	const Vec3 d=observed-eye;
	const float h=sqrtf(d.x*d.x+d.y*d.y);
	const float yaw=RAD2DEG(atan2f(d.x,d.y)), pitch=RAD2DEG(atan2f(d.z,max(0.01f,h)));
	if (!m_aimModelInit)
	{
		const int skill=m_profile.skill==BotSkill::Beginner?0:m_profile.skill==BotSkill::Veteran?2:m_profile.skill==BotSkill::Elite?3:1;
		m_aimModel=BotAimModel(m_profile.turnRate>0.0f?DifficultyAim(m_profile.skill):AimSkillPreset(skill),0x9E3779B9u*unsigned(m_number+1)+m_life); // turnRate>0 = wb_bot_difficulty profile
		const Vec3 v=movement.eyeDirection.GetNormalizedSafe(actor.GetEntity()->GetWorldRotation().GetColumn1());
		m_aimModel.SetView(RAD2DEG(atan2f(v.x,v.y)),RAD2DEG(asin_tpl(clamp_tpl(v.z,-1.0f,1.0f))));
		m_aimModelInit=true; m_aimModelTarget=0;
	}
	if (m_aimModelTarget!=m_combat.Target())
	{
		// New target: the flick starts from where the bot really looks now, not from a stale model view.
		const Vec3 v=movement.eyeDirection.GetNormalizedSafe(actor.GetEntity()->GetWorldRotation().GetColumn1());
		m_aimModel.SetView(RAD2DEG(atan2f(v.x,v.y)),RAD2DEG(asin_tpl(clamp_tpl(v.z,-1.0f,1.0f))));
	}
	AimInput in;
	in.dt=max(0.02f,dt);
	in.hasTarget=m_combat.Target()!=0;
	in.targetId=int(m_combat.Target());
	in.targetYaw=yaw; in.targetPitch=pitch;
	if (m_aimModelTarget==m_combat.Target())
	{
		in.targetYawRate=BotAimModel::Wrap(yaw-m_prevTargetYaw)/in.dt;
		in.targetPitchRate=(pitch-m_prevTargetPitch)/in.dt;
	}
	in.targetSizeDeg=RAD2DEG(atan2f(0.45f,max(1.0f,distance)));
	m_aimModelTarget=m_combat.Target(); m_prevTargetYaw=yaw; m_prevTargetPitch=pitch;
	const AimOutput o=m_aimModel.Update(in);
	const float ry=DEG2RAD(o.yaw), rp=DEG2RAD(o.pitch);
	return eye+Vec3(sinf(ry)*cosf(rp),cosf(ry)*cosf(rp),sinf(rp))*max(1.0f,d.GetLength());
}

// Roadmap 12 suit policy (BotSuitPolicy.h): one decision with priorities, energy hysteresis and a 1.5 s hold instead of
// the last of ~25 scattered suitMode writes. BotSuit::Apply still enforces the native switch cooldown.
void BotBrain::ApplySuitPolicy(CPlayer& actor)
{
	SuitInput in;
	in.now=m_now;
	in.energy=m_blackboard.energy;
	in.health=m_blackboard.health;
	in.airborne=!m_blackboard.grounded;
	in.verticalSpeed=m_blackboard.velocity.z;
	in.damagedRecently=m_blackboard.damagedUntil-m_now>2.4f;
	in.enemyVisible=m_combat.Target() && m_combat.Visible();
	in.enemyKnownHidden=m_combat.Target() && !m_combat.Visible();
	in.enemyDistance=m_combat.Target() ? (m_combat.LastPosition()-actor.GetEntity()->GetWorldPos()).GetLength() : 1e9f;
	in.wantStrengthJump=m_intent.jump==BotJump::Strength;
	in.moving=m_intent.move;
	float travel=(m_intent.destination-actor.GetEntity()->GetWorldPos()).GetLength();
	for (size_t i=m_pathIndex; i+1<m_path.size(); ++i) travel+=(m_path[i+1]-m_path[i]).GetLength();
	in.travelDistance=travel;
	in.firing=m_intent.combat==BotCombatIntent::Fire;
	in.stealthStyle=m_profile.style==BotStyle::Flanker || m_profile.style==BotStyle::Hunter || m_profile.cloakApproach;
	in.cloakAllowed=m_profile.cloakApproach;
	in.canUseSpeed=m_profile.skill!=BotSkill::Beginner || m_profile.useSpeed;
	const SuitDecision d=m_suitPolicy.Update(in);
	switch (d.mode)
	{
	case SuitMode::Speed: WBI(suitMode,NANOMODE_SPEED); break;
	case SuitMode::Strength: WBI(suitMode,NANOMODE_STRENGTH); break;
	case SuitMode::Cloak: WBI(suitMode,NANOMODE_CLOAK); break;
	default: WBI(suitMode,NANOMODE_DEFENSE); break;
	}
	// DS-033: never downgrade a link's Strength jump - a Normal jump cannot cover a +4 m link (27/49 link failures).
	if (d.mode!=SuitMode::Strength && m_intent.jump==BotJump::Strength && !m_intent.linkJump) WBI(jump,BotJump::Normal); // no energy for it
	m_speedTravel=d.mode==SuitMode::Speed;
}

static_assert(__LINE__ < 3000, "Brain telemetry range exhausted");
}
