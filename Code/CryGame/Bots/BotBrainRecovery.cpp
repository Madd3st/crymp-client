#include "PortIncludes.h"
#define WB_BRAIN_BASE 18000
#include "BotBrainInternal.h"
#include "BotMovement.h"

namespace WarsBots
{
bool BotBrain::RecoverTrap(CPlayer& actor)
{
    const int& enabled=BotConfig::Get().trapRecovery;
    if (enabled!=1 || !gEnv->bServer ||
        !g_pGame->GetBotManager().Owns(actor.GetEntityId()) || !g_pGame->GetBotManager().CanRunLocalIA())
    { m_trap.Reset(); m_trapResort.Reset(); m_trapStepUntil=0; return false; }
    const Vec3 p=actor.GetEntity()->GetWorldPos();
    if (m_trapResort.Active())
        return RunTrapResort(actor,p);
    // DS-070: a gated swimmer making no progress is not a land trap; the same policy disables the watchdog here.
    const int level=m_trap.Update(p.x,p.y,p.z,m_now,m_intent.move,m_blackboard.canMove && !m_blackboard.waterMovement,false);
    // SPEC-004: with wb_bot_unstick the exit steps replace levels 1-3; the native self-kill (level 4) stays the last resort.
    // Only while the layer actually watches the bot (armed sensor or a running chain): server run f9d33a47, actor 131018
    // stood 24 s 2.1 m short of its goal, the sensor was not armed and level 1 was skipped anyway.
    const bool unstickOwns=BotConfig::Get().unstick==1 && level>0 && level<4 &&
        (m_unstickSensor.Armed() || m_unstickSteps.Step()!=UnstickStep::None);
    if (unstickOwns)
        WB_LOG(2,"[WarsBots] TRAP RECOVERY level=%d actor=%u skipped=unstick.",level,actor.GetEntityId());
    if (level && !unstickOwns)
    {
        WB_LOG(1,"[WarsBots] TRAP RECOVERY level=%d actor=%u age=%.2f pos=(%.2f,%.2f,%.2f) blocked=%d speed=%.2f grounded=%d sink=%d.",
            level,actor.GetEntityId(),m_trap.Age(m_now),p.x,p.y,p.z,m_blackboard.blocked?1:0,m_blackboard.velocity.GetLength2D(),m_blackboard.grounded?1:0,0);
        if (level==1)
        {
            m_path.clear();m_pathIndex=0;m_cornerFor=size_t(-1);m_nextRepath=m_minRepath=0;m_pathLinks.clear();m_link.Reset();
        }
        else if (level==2 || level==3)
        {
            Vec3 forward=m_intent.destination-p;forward.z=0;forward.NormalizeSafe(actor.GetBaseQuat().GetColumn1());
            m_trapDirection=level==2 ? Vec3(-forward.y,forward.x,0)*float(m_number%2?1:-1) : -forward;
            m_trapStepUntil=m_now+3.f;m_trapJumpAttempted=false;
        }
        else if (level==4)
        {
            // D-064: the self-kill is the last resort - first jumps and short navmesh steps aside (TrapLastResort)
            m_trapResort.Begin(p.x,p.y,m_now);
            m_trapResortJump=false;
            return RunTrapResort(actor,p);
        }
    }
    if (!m_trap.Level()) m_trapStepUntil=0;
    if (m_trap.Level()>=2 && m_trap.Level()<4 && m_now<m_trapStepUntil)
    {
        m_combat.StopFire();m_intent.combat=BotCombatIntent::None;
        WBI_MOVETO(p+m_trapDirection*3.f,m_intent.aim);
        m_intent.strafe=false;WBI(gait,BotGait::Run);WBI(suitMode,NANOMODE_DEFENSE);
        WBI(jump,BotJump::None);
        if (m_trap.Level()==3 && !m_trapJumpAttempted && m_blackboard.grounded &&
            m_blackboard.mode==NANOMODE_DEFENSE && m_now>=m_blackboard.nextJump)
        { WBI(jump,BotJump::Normal);m_trapJumpAttempted=true; } // Executor still requires JumpSpace.
    }
    return false;
}

// D-064 TRAP4 series: jump, step left, jump, step right, jump, step back (2 s each), then the native self-kill only if
// none of them moved the bot 2 m away from where it stood. Steps go to a point on the navmesh with a clear straight
// walk (PolyAt + RayClear, as the unstick back-off); movement requests only, no SetPos, no impulse.
bool BotBrain::RunTrapResort(CPlayer& actor,const Vec3& p)
{
    if (!m_blackboard.canMove || m_blackboard.waterMovement)
    {   // something else owns the bot now (ladder, swim, death): drop the series, the watchdog starts over
        m_trap.Reset(); m_trapResort.Reset(); m_trapStepUntil=0; m_trapResortJump=false; return false;
    }
    const TrapResortAction act=m_trapResort.Update(p.x,p.y,m_blackboard.grounded,m_now);
    if (m_trapResort.Freed())
    {
        WB_LOG(1,"[WarsBots] TRAP4 freed actor=%u attempts=%d moved=%.1f pos=(%.2f,%.2f,%.2f).",
            actor.GetEntityId(),m_trapResort.Attempt(),m_trapResort.Moved(p.x,p.y),p.x,p.y,p.z);
        m_trap.Reset(); m_trapResort.Reset(); m_trapStepUntil=0; m_trapResortJump=false;
        m_path.clear();m_pathIndex=0;m_cornerFor=size_t(-1);m_nextRepath=m_minRepath=0;m_pathLinks.clear();m_link.Reset();
        return false;
    }
    if (act==TrapResortAction::Kill)
    {
        // Native IA suicide -> ProcessDeath/OnPlayerKilled -> GameRules::KillPlayer.
        // Keeps score penalties, native death broadcasts and the existing same-actor respawn.
        m_combat.StopFire();m_locomotion.Stop(actor);
        CGameRules* rules=g_pGame->GetGameRules();
        const bool called=rules && Script::CallMethod(rules->GetEntity()->GetScriptTable(),"KillPlayer",actor.GetEntity()->GetScriptTable());
        WB_LOG(1,"[WarsBots] TRAP4 kill actor=%u slots=%d moved=%.1f pos=(%.2f,%.2f,%.2f) steps=%d jumps=%d rejected=%d.",
            actor.GetEntityId(),m_trapResort.Attempt(),m_trapResort.Moved(p.x,p.y),p.x,p.y,p.z,
            m_trapResort.stepsRequested,m_trapResort.jumpsRequested,m_trapResort.rejectedSlots);
        WB_LOG(1,"[WarsBots] TRAP RECOVERY level=4 actor=%u nativeSelfKill=%d health=%d.",actor.GetEntityId(),called?1:0,actor.GetHealth());
        m_trapResort.Reset(); m_trapStepUntil=0; m_trapResortJump=false;
        return true;
    }
    Vec3 forward=m_intent.destination-p;forward.z=0;forward.NormalizeSafe(actor.GetBaseQuat().GetColumn1());
    const Vec3 side(-forward.y,forward.x,0);
    if (act==TrapResortAction::Jump)
    {
        m_trapResortJump=true; m_trapStepUntil=0.f; // vertical only, including after the request
        WB_LOG(1,"[WarsBots] TRAP4 jump actor=%u attempt=%d pos=(%.2f,%.2f,%.2f) phase=scheduled.",actor.GetEntityId(),m_trapResort.Attempt(),p.x,p.y,p.z);
    }
    else if (act!=TrapResortAction::None)
    {
        const Vec3 preferred=act==TrapResortAction::StepLeft?side:act==TrapResortAction::StepRight?-side:-forward;
        NavMeshCore* mesh=CurrentNavMesh();
        const float a[3]={p.x,p.y,p.z};
        float snapped[3];
        const bool startOk=mesh && mesh->Project(a,snapped,0.5f,1.f,2.f);
        m_trapResort.leg=TrapLeg::None;
        const char* rejection=!mesh ? "no_mesh" : !startOk ? "off_mesh" : "blocked";
        int noPoly=0, noRay=0;
        float dist=0.f;
        m_trapResortJump=false;
        m_trapStepUntil=0.f;
        // A clear navmesh ray can still meet a physical obstacle. After a
        // stationary leg prefer a new heading, even if its clear strip is
        // shorter. Keep the original as a fallback if it is the only route.
        const bool pinned=m_trapResort.stepsRequested &&
            std::hypot(p.x-m_trapResort.stepX,p.y-m_trapResort.stepY)<0.4f;
        Vec3 old=m_trapStepGoal-p; old.z=0;
        if (pinned) old.NormalizeSafe(forward);
        Vec3 fallback=p;
        float fallbackDist=0.f;
        if (startOk) for (float d:{3.f,2.5f,2.125f,1.5f})
        {
            if (!pinned && d!=3.f && d!=1.5f) continue;
            float best=-2.f;
            for (int i=-1;i<16;++i)
            {
                const float angle=float(i)*0.3926990817f;
                const Vec3 dir=i<0 ? preferred : Vec3(std::cos(angle),std::sin(angle),0.f);
                const float score=dir.x*preferred.x+dir.y*preferred.y;
                if (score<=best) continue;
                const bool repeats=pinned && dir.x*old.x+dir.y*old.y>0.85f;
                if (repeats && fallbackDist>0.f) continue;
                const Vec3 goal=p+dir*d;
                const float q[3]={goal.x,goal.y,goal.z};
                if (!mesh->PolyAt(q)) { ++noPoly; continue; }
                if (!mesh->RayClear(a,q)) { ++noRay; continue; }
                if (repeats) { fallback=goal; fallbackDist=d; continue; }
                m_trapStepGoal=goal; best=score; dist=d;
                if (i<0) break;
            }
            if (dist>0.f) break;
        }
        if (dist==0.f && fallbackDist>0.f) { dist=fallbackDist; m_trapStepGoal=fallback; }
        // A stranded dry actor can walk back to a nearby edge. The mesh ray
        // covers only the final on-mesh piece. Physics must confirm the whole
        // segment now and at each movement request. Entry alone never frees it.
        if (!startOk && mesh && m_blackboard.grounded && mesh->Project(a,snapped,1.5f,.7f,.7f))
        {
            const float dx=snapped[0]-p.x, dy=snapped[1]-p.y;
            const float gap=std::hypot(dx,dy);
            if (gap>.5f && gap<=1.5f)
            {
                const float q[3]={snapped[0]+.2f*dx/gap,snapped[1]+.2f*dy/gap,snapped[2]};
                float landing[3], wet[3];
                rejection="entry_mesh";
                if (mesh->PolyAt(q) && mesh->RayClear(snapped,q) && mesh->Project(q,landing,.1f,.2f,.2f) &&
                    !mesh->Project(q,wet,.1f,.2f,.2f,true) && !mesh->Project(snapped,wet,.1f,.2f,.2f,true) &&
                    std::hypot(landing[0]-q[0],landing[1]-q[1])<.05f)
                {
                    const Vec3 entry(q[0],q[1],landing[2]);
                    if (BotMovement().MeshEntryClear(actor,entry,rejection))
                    {
                        m_trapStepGoal=entry;
                        dist=gap+.2f;
                        m_trapResort.leg=TrapLeg::MeshEntry;
                    }
                }
            }
        }
        if (dist>0.f)
        {
            if (startOk) m_trapResort.leg=TrapLeg::Step;
            m_trapResort.stepX=p.x;
            m_trapResort.stepY=p.y;
            ++m_trapResort.stepsRequested;
            m_trapStepUntil=m_now+m_trapResort.attemptTime;
            WB_LOG(1,"[WarsBots] TRAP4 step actor=%u attempt=%d preferred=%s dist=%.1f to=(%.2f,%.2f,%.2f) pos=(%.2f,%.2f,%.2f) polyReject=%d rayReject=%d",
                actor.GetEntityId(),m_trapResort.Attempt(),startOk?TrapResortName(act):"mesh_entry",dist,m_trapStepGoal.x,m_trapStepGoal.y,m_trapStepGoal.z,p.x,p.y,p.z,noPoly,noRay);
        }
        else
        {
            ++m_trapResort.rejectedSlots;
            WB_LOG(1,"[WarsBots] TRAP4 rejected actor=%u slot=%d reason=%s pos=(%.2f,%.2f,%.2f) polyReject=%d rayReject=%d",
                actor.GetEntityId(),m_trapResort.Attempt(),rejection,p.x,p.y,p.z,noPoly,noRay);
        }
    }
    // the request of the running attempt (held until the attempt's time is over)
    m_combat.StopFire();m_intent.combat=BotCombatIntent::None;
    if (m_now<m_trapStepUntil)
    {
        // A 2.125 m retreat must not stop at the ordinary 0.8 m tolerance
        // before the 2 m grounded release threshold is reached.
        m_intent.arrive=0.1f;
        m_intent.trapLeg=m_trapResort.leg;
        WBI_MOVETO(m_trapStepGoal,m_intent.aim);
    }
    else
        WBI_MOVETO(p,m_intent.aim);
    m_intent.strafe=false;WBI(gait,BotGait::Run);WBI(suitMode,NANOMODE_DEFENSE);
    WBI(jump,BotJump::None);
    if (m_trapResortJump && m_blackboard.grounded && m_blackboard.mode==NANOMODE_DEFENSE && m_now>=m_blackboard.nextJump)
    {
        WBI(jump,BotJump::Normal); m_trapResortJump=false;
        ++m_trapResort.jumpsRequested;
        WB_LOG(1,"[WarsBots] TRAP4 jump_request actor=%u slot=%d",actor.GetEntityId(),m_trapResort.Attempt());
    } // Executor still requires JumpSpace.
    return false;
}

// SPEC-004 (wb_bot_unstick): stuck = the best remaining navmesh path did not drop by 1 m in 4 s (BotUnstick.h). Exit
// steps are movement requests only (gait, jump, Strength, suit mode, destination): no SetPos, no impulse, and success is
// progress of the remaining path, never a timer. Muted while a link/ladder owns the bot, in combat, holding, in water.
void BotBrain::UpdateUnstick(CPlayer& actor)
{
	BotManager& manager=g_pGame->GetBotManager();
	if (m_trapResort.Active() || BotConfig::Get().unstick!=1 || !gEnv->bServer || !manager.Owns(actor.GetEntityId()) || !manager.CanRunLocalIA() || LadderQueued())
	{ m_unstickSteps.Reset(); m_unstickSensor.Reset(); m_unstickStuck=false; m_unstickHasStall=false; m_unstickBackTried=false; return; }
	const Vec3 feet=actor.GetEntity()->GetWorldPos();
	const float world=gEnv->pTimer->GetCurrTime();
	NavMeshCore* mesh=CurrentNavMesh();
	const char* hash=CurrentNavMeshHash();
	if (m_unstickHash!=hash) { m_unstickHash=hash; m_unstickBlocks.clear(); m_unstickSteps=UnstickSteps(); m_unstickSensor.Reset(); }
	// Skipped ticks mean something else owned the bot (ladder, waiting at a ladder, link, test, death): settle first.
	if (m_now-m_unstickLast>0.75f) m_unstickMuteUntil=max(m_unstickMuteUntil,m_now+1.5f);
	m_unstickLast=m_now;
	if (m_link.Active() || m_ladder.Active() || m_ladderNativeLocked) m_unstickMuteUntil=max(m_unstickMuteUntil,m_now+2.0f);
	const bool combat=UnstickCombatMute(m_blackboard.visible,m_state==State::ATTACKING,m_intent.combat!=BotCombatIntent::None);
	const bool water=m_blackboard.waterMovement || m_blackboard.swimming;
	const bool muted=!mesh || !m_meshPathActive || m_path.empty() || !m_intent.move || combat || water || !m_blackboard.canMove || m_now<m_unstickMuteUntil;
	const float rem=m_path.empty()?0.f:PathRemaining(m_path,m_pathIndex,feet);
	const float xy[2]={feet.x,feet.y};
	m_unstickStuck=m_unstickSensor.Update(rem,PathSignature(m_path),m_now,muted,xy);
	// trodden passes (shared spread layer): once a second while walking a navmesh path
	if (mesh && m_meshPathActive && m_now>=m_unstickNextTrodden && m_blackboard.velocity.GetLength2D()>1.0f)
	{
		m_unstickNextTrodden=m_now+1.0f;
		const float p[3]={feet.x,feet.y,feet.z};
		if (TroddenMap* trodden=CurrentTrodden()) if (const unsigned long long ref=mesh->PolyAt(p)) trodden->Pass(ref,world);
	}
	if (muted)
	{
		if (m_unstickSteps.Step()!=UnstickStep::None)
			WB_LOG(2,"[WarsBots] #%d UNSTICK abort step=%s reason=muted actor=%u.",m_number,UnstickStepName(m_unstickSteps.Step()),actor.GetEntityId());
		m_unstickSteps.Reset(); m_unstickStuck=false; m_unstickHasStall=false; m_unstickBackTried=false;
		return;
	}
	std::vector<Vec3> standing;
	const int stuckNear=manager.UnstickAllies(feet,5.0f,actor.GetEntityId(),nullptr);
	// A standing or stuck ally on the next 30 m: replan once with +50 % cost around it (a detour under 1.5x wins).
	if (m_unstickSteps.Step()==UnstickStep::None && m_now>=m_unstickNextAlly)
	{
		m_unstickNextAlly=m_now+1.0f;
		manager.UnstickAllies(feet,34.0f,actor.GetEntityId(),&standing);
		bool ahead=false;
		for (const Vec3& a:standing) if ((a-feet).GetLength2D()>1.0f && AllyNearPathAhead(m_path,m_pathIndex,feet,a)) { ahead=true; break; }
		if (ahead)
		{
			m_unstickPoints.clear();
			for (const Vec3& a:standing) { NavCostPoint pt; pt.p[0]=a.x; pt.p[1]=a.y; pt.p[2]=a.z; m_unstickPoints.push_back(pt); if (m_unstickPoints.size()>=8) break; }
			m_unstickPointsUntil=m_now+5.0f; m_unstickNextAlly=m_now+3.0f; m_nextRepath=m_minRepath=0;
			WB_LOG(2,"[WarsBots] #%d UNSTICK spread allies=%u actor=%u.",m_number,unsigned(m_unstickPoints.size()),actor.GetEntityId());
		}
	}
	const Vec3 corner=m_path[min(m_pathIndex,m_path.size()-1)];
	const bool chain=m_unstickSteps.Step()!=UnstickStep::None;
	const Vec3 from=chain?m_unstickFrom:feet, to=chain?m_unstickTo:corner;
	Vec3 forward=corner-feet; forward.z=0; forward.NormalizeSafe(actor.GetBaseQuat().GetColumn1());
	if (standing.empty()) manager.UnstickAllies(feet,3.0f,actor.GetEntityId(),&standing);
	bool crowdAhead=false;
	for (const Vec3& a:standing) { const Vec3 d=a-feet; if (d.GetLength2D()<2.5f && d.x*forward.x+d.y*forward.y>0.f) crowdAhead=true; }
	UnstickInput in;
	in.stuck=m_unstickStuck; in.grounded=m_blackboard.grounded;
	{
		const float s3[3]={m_unstickFrom.x,m_unstickFrom.y,m_unstickFrom.z}, c3[3]={m_unstickTo.x,m_unstickTo.y,m_unstickTo.z};
		const float n3[3]={m_unstickNext.x,m_unstickNext.y,m_unstickNext.z}, f3[3]={feet.x,feet.y,feet.z};
		in.escaped=chain && UnstickEscaped(s3,c3,m_unstickHasNext?n3:nullptr,f3);
	}
	// Real head room and landing (the executor's own JumpSpace probe), asked only when a step may need it. A step that
	// cannot jump is skipped and a Strength attempt is not spent (Codex review of 96a09959).
	const bool needJump=m_unstickStuck || chain;
	const UnstickJumpAbility ability=UnstickJumpInput(needJump,needJump && m_locomotion.CanJump(actor,forward,false),
		needJump && m_locomotion.CanJump(actor,forward,true),m_blackboard.energy,crowdAhead);
	in.canJump=ability.canJump; in.canStrength=ability.canStrength;
	in.transition=TransitionKey(from.x,from.y,to.x,to.y);
	const UnstickStep step=m_unstickSteps.Update(m_now,in);
	switch (m_unstickSteps.Event())
	{
	case UnstickEvent::Started:
		if (!chain)
		{
			m_unstickFrom=feet; m_unstickTo=corner;
			const size_t ni=min(m_pathIndex,m_path.size()-1)+1;
			m_unstickHasNext=ni<m_path.size(); m_unstickNext=m_unstickHasNext?m_path[ni]:corner;
			// one stall circle across the chains that restart inside it (back-off and wait are measured from it)
			if (!m_unstickHasStall || (feet-m_unstickStall).GetLength2D()>UnstickTuning().placeRadius)
			{ m_unstickStall=feet; m_unstickHasStall=true; m_unstickBackTried=false; }
		}
		m_unstickJumped=false;
		WB_LOG(1,"[WarsBots] #%d UNSTICK step=%s pos=(%.1f,%.1f,%.1f) corner=(%.1f,%.1f,%.1f) remaining=%.1f stuckFor=%.1f energy=%.0f allies5m=%d actor=%u.",
			m_number,UnstickStepName(step),feet.x,feet.y,feet.z,m_unstickTo.x,m_unstickTo.y,m_unstickTo.z,rem,m_unstickSensor.StuckFor(m_now),
			m_blackboard.energy,stuckNear,actor.GetEntityId());
		if (step==UnstickStep::Backoff)
		{
			// back off where the allies are not: previous corner, either side, straight back, both back diagonals. Only the
			// best tier (UnstickSpotTier): on the mesh, straight walk clear, out of the stall circle, not the spot that failed.
			Vec3 c[6]; int n=0, tier=3;
			const Vec3 side(-forward.y,forward.x,0);
			const Vec3 prev=m_pathIndex>0 && m_pathIndex-1<m_path.size()?m_path[m_pathIndex-1]:m_pathStart;
			const Vec3 opts[6]={prev,feet+side*5.0f,feet-side*5.0f,feet-forward*6.0f,feet+(side-forward)*3.5f,feet-(side+forward)*3.5f};
			const Vec3 stall=m_unstickHasStall?m_unstickStall:feet;
			const float p[3]={feet.x,feet.y,feet.z};
			for (const Vec3& o:opts)
			{
				if ((o-feet).GetLength2D()<2.0f) continue;
				const float q[3]={o.x,o.y,o.z};
				const bool onMesh=mesh->PolyAt(q)!=0;
				const int t=UnstickSpotTier(onMesh,onMesh && mesh->RayClear(p,q),(o-stall).GetLength2D(),
					m_unstickBackTried?(o-m_unstickBack).GetLength2D():1e9f);
				if (t>=3) continue;
				if (t<tier) { tier=t; n=0; }
				if (t==tier) c[n++]=o;
			}
			std::vector<Vec3> alliesNear;
			manager.UnstickAllies(feet,12.0f,actor.GetEntityId(),nullptr,&alliesNear);
			const int pick=n?UnstickPickBackoff(c,n,alliesNear.empty()?nullptr:alliesNear.data(),int(alliesNear.size())):-1;
			m_unstickBack=pick>=0?c[pick]:feet-forward*5.0f; m_unstickBackTried=true;
			WB_LOG(2,"[WarsBots] #%d UNSTICK backoff to=(%.1f,%.1f,%.1f) choices=%d tier=%d fromStall=%.1f allies12m=%u actor=%u.",m_number,
				m_unstickBack.x,m_unstickBack.y,m_unstickBack.z,n,tier,(m_unstickBack-stall).GetLength2D(),unsigned(alliesNear.size()),actor.GetEntityId());
			if (UnstickAtSlowLadder(mesh)) { WB_LOG(1,"[WarsBots] #%d UNSTICK ladder_start no_ban to=(%.1f,%.1f,%.1f) actor=%u.",m_number,m_unstickTo.x,m_unstickTo.y,m_unstickTo.z,actor.GetEntityId()); break; }
			NavCostBlock b;
			b.from[0]=m_unstickFrom.x; b.from[1]=m_unstickFrom.y; b.from[2]=m_unstickFrom.z;
			b.to[0]=m_unstickTo.x; b.to[1]=m_unstickTo.y; b.to[2]=m_unstickTo.z;
			b.until=m_unstickSteps.ClosedSet().count(in.transition)?-1.f:m_now+m_unstickSteps.banTime;
			if (m_unstickBlocks.size()>=16) m_unstickBlocks.erase(m_unstickBlocks.begin());
			m_unstickBlocks.push_back(b);
		}
		break;
	case UnstickEvent::Exited:
	{
		const bool strength=m_unstickSteps.LastExitByStrength();
		m_unstickHasStall=false; m_unstickBackTried=false;
		WB_LOG(1,"[WarsBots] #%d UNSTICK exit strength=%d pos=(%.1f,%.1f,%.1f) remaining=%.1f actor=%u.",m_number,strength?1:0,feet.x,feet.y,feet.z,rem,actor.GetEntityId());
		if (UnstickShouldRecord(strength,stuckNear,combat) && !UnstickAtSlowLadder(mesh))
		{ const float f[3]={m_unstickFrom.x,m_unstickFrom.y,m_unstickFrom.z}, t[3]={m_unstickTo.x,m_unstickTo.y,m_unstickTo.z}; UnstickRecord(f,t,world); }
		break;
	}
	case UnstickEvent::Failed:
	{
		WB_LOG(1,"[WarsBots] #%d UNSTICK failed next=%s pos=(%.1f,%.1f,%.1f) allies5m=%d actor=%u.",m_number,UnstickStepName(step),feet.x,feet.y,feet.z,stuckNear,actor.GetEntityId());
		if (UnstickShouldRecord(true,stuckNear,combat) && !UnstickAtSlowLadder(mesh))
		{ const float f[3]={m_unstickFrom.x,m_unstickFrom.y,m_unstickFrom.z}, t[3]={m_unstickTo.x,m_unstickTo.y,m_unstickTo.z}; UnstickRecord(f,t,world); }
		const float location[3]={feet.x,feet.y,feet.z};
		if (!muted && !stuckNear && mesh)
		{
			const float goal[3]={m_pathGoal.x,m_pathGoal.y,m_pathGoal.z};
			const float failedCorner[3]={m_unstickTo.x,m_unstickTo.y,m_unstickTo.z};
			const auto retry=m_travel.Failure(*mesh,m_now,location,goal,
				UnstickAtSlowLadder(mesh)?nullptr:failedCorner);
			if (retry.attempted)
			{
				const float* via=retry.point;
				WB_LOG(1,"[WarsBots] #%d ORDER RETRY actor=%u target=%d found=%d via=(%.1f,%.1f,%.1f)",m_number,m_actorId,m_travel.Order(),int(retry.found),via[0],via[1],via[2]);
			}
		}
		m_nextRepath=m_minRepath=0;   // replan now: the cost context carries this bot's new block
		m_unstickSensor.Reset();
		if (step==UnstickStep::Wait)
		{   // wait aside, not in the lane, and out of the stall circle (UnstickSpotTier); the old 2 m aside only as the last resort
			const Vec3 side=Vec3(-forward.y,forward.x,0)*(m_number%2?1.0f:-1.0f);
			const Vec3 stall=m_unstickHasStall?m_unstickStall:feet;
			const Vec3 opts[4]={feet+side*4.0f,feet-side*4.0f,feet+(side-forward)*3.0f,feet-(side+forward)*3.0f};
			const float p[3]={feet.x,feet.y,feet.z};
			int best=3; m_unstickWait=feet+side*2.0f;
			for (const Vec3& o:opts)
			{
				const float q[3]={o.x,o.y,o.z};
				const bool onMesh=mesh->PolyAt(q)!=0;
				const int t=UnstickSpotTier(onMesh,onMesh && mesh->RayClear(p,q),(o-stall).GetLength2D(),
					m_unstickBackTried?(o-m_unstickBack).GetLength2D():1e9f);
				if (t<best) { best=t; m_unstickWait=o; }
			}
			WB_LOG(2,"[WarsBots] #%d UNSTICK wait at=(%.1f,%.1f,%.1f) tier=%d fromStall=%.1f actor=%u.",m_number,
				m_unstickWait.x,m_unstickWait.y,m_unstickWait.z,best,(m_unstickWait-stall).GetLength2D(),actor.GetEntityId());
		}
		break;
	}
	default: break;
	}
	switch (step)
	{
	case UnstickStep::Sprint:
		WBI(gait,BotGait::Sprint); m_cornerSlow=false;
		// keep the energy for the strength step while it is still ahead on this transition (UnstickSprintSpeed)
		if (UnstickSprintSpeed(m_blackboard.energy,!m_unstickSteps.StrengthUsed(in.transition))) WBI(suitMode,NANOMODE_SPEED);
		break;
	case UnstickStep::Jump:
		WBI(gait,BotGait::Run); WBI(suitMode,NANOMODE_DEFENSE); m_intent.unstickClimb=true;
		if (!m_unstickJumped && m_blackboard.grounded && m_now>=m_blackboard.nextJump && m_blackboard.mode!=NANOMODE_STRENGTH)
		{ WBI(jump,BotJump::Normal); m_unstickJumped=true; }
		break;
	case UnstickStep::Strength:
		WBI(gait,BotGait::Sprint); WBI(suitMode,NANOMODE_STRENGTH); m_cornerSlow=false; m_intent.unstickStrength=true; m_intent.unstickClimb=true;
		// the jump only once the suit is in Strength; the executor checks JumpSpace again (no linkJump bypass)
		if (!m_unstickJumped && m_blackboard.grounded && m_now>=m_blackboard.nextJump && m_blackboard.mode==NANOMODE_STRENGTH)
		{ WBI(jump,BotJump::Strength); m_unstickJumped=true; }
		break;
	case UnstickStep::Backoff:
	{
		// to the point picked when the back-off started (away from allies)
		WBI_MOVETO(m_unstickBack,m_unstickBack+Vec3(0,0,1.2f)); WBI(gait,BotGait::Run); WBI(jump,BotJump::None);
		break;
	}
	case UnstickStep::Wait:
	{
		WBI_MOVETO(m_unstickWait,corner+Vec3(0,0,1.2f)); WBI(gait,BotGait::Walk); WBI(jump,BotJump::None);
		break;
	}
	default: break;
	}
}

static_assert(__LINE__ < 3000, "Brain telemetry range exhausted");
}
