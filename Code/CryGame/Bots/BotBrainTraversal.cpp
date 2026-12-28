#include "PortIncludes.h"
#define WB_BRAIN_BASE 21000
#include "BotBrainInternal.h"

namespace WarsBots
{
namespace
{
LadderBanBook& LadderBans() { static LadderBanBook book; return book; }   // SPEC-009: shared by all bots of the level
// Codex 15.11 #52: the mesh the shared bans were set on. It is the static level mesh (CurrentNavMesh), never freed;
// after a level change its Reset forgets every ban, so UnbanLink there is a no-op.
NavMeshCore*& LadderBanMesh() { static NavMeshCore* mesh = nullptr; return mesh; }
// Owner 15.11: where the live bots are (feet), for the "only exit" check before a shared ban.
struct LiveBotPos { int number; float p[3]; float at; };
std::vector<LiveBotPos>& LiveBots() { static std::vector<LiveBotPos> bots; return bots; }
}
void NoteLiveBot(int number, bool alive, const Vec3& feet, float now)
{
	std::vector<LiveBotPos>& bots = LiveBots();
	bots.erase(std::remove_if(bots.begin(), bots.end(), [number](const LiveBotPos& b) { return b.number == number; }), bots.end());
	if (alive) bots.push_back({number, {feet.x, feet.y, feet.z}, now});
}

void BotBrain::ClearLadderBans()
{   // Codex 15.11 #52: a same-map reset keeps the mesh, so a shared ban must be lifted before its record is dropped
	const int lifted = LiftAllBans(LadderBans(), LadderBanMesh());
	if (lifted) WB_LOG(1,"[WarsBots] LADDER unban all=%d reason=level_end.",lifted);
	LadderBanMesh() = nullptr;
	LiveBots().clear();
}
LadderBanDecision BotBrain::SharedLinkFailure(NavMeshCore& mesh, unsigned long long ref)
{
	const float now=gEnv->pTimer->GetCurrTime();
	std::vector<float> starts, goals;
	for (const LiveBotPos& b : LiveBots())
		if (std::fabs(now-b.at)<2.f) starts.insert(starts.end(), b.p, b.p+3);
	CGameRules* rules=g_pGame?g_pGame->GetGameRules():nullptr;
	if (rules && BotMatch::IsPowerStruggle(*rules))
	{
		std::vector<PsCapturePoint> points;
		PSCaptureSnapshot(points,*rules,nullptr);
		for (const PsCapturePoint& p : points) if (p.hasDestination) { goals.push_back(p.x); goals.push_back(p.y); goals.push_back(p.z); }
	}
	LadderBanMesh()=&mesh;
	const LadderBanDecision d=ApplyLinkFailure(LadderBans(),mesh,ref,m_number,now,starts.data(),int(starts.size()/3),
		goals.data(),int(goals.size()/3));
	if (d.keptExit) WB_LOG(1,"[WarsBots] #%d LINK keep link=%llu reason=only_exit starts=%d goals=%d.",m_number,ref,
		int(starts.size()/3),int(goals.size()/3));
	return d;
}
bool BotBrain::LadderAvoidActive() const
{
	if (BotConfig::Get().ladderBan!=1) return false;
	const float t=gEnv->pTimer->GetCurrTime();
	return (m_ladderAvoidRef && t<m_ladderAvoidUntil) || (m_jumpAvoidRef && t<m_jumpAvoidUntil);
}
void BotBrain::ReleaseLadderBans()
{
	if (BotConfig::Get().ladderBan!=1) return;
	NavMeshCore* mesh=CurrentNavMesh();
	if (!mesh) return;
	std::vector<unsigned long long> lifted;
	LiftExpiredBans(LadderBans(),*mesh,gEnv->pTimer->GetCurrTime(),&lifted);   // also every ban after a clock rollback
	for (unsigned long long ref : lifted) WB_LOG(1,"[WarsBots] #%d LADDER unban link=%llu scope=level.",m_number,ref);
	// Codex 15.11 #52: a ban or unban (by any bot) changed the mesh connectivity -> replan, so a restored link is used
	// again and a banned one is dropped. Never mid-link/mid-ladder: the executor owns movement there; retried next update.
	const unsigned topology=mesh->TopologyVersion();
	if (topology!=m_navTopology && !m_link.Active() && !m_ladder.Active())
	{
		m_navTopology=topology;
		m_nextRepath=m_minRepath=0;
	}
}

// ---------------------------------------------------------------------------------------------- C154/DS-107 ladder
// Starts at a real NavLinkLadder corner. The pure policy owns approach/grab/forward-climb/native-exit/settle; the
// native CPlayerMovement top ray and animation/OnLadder completion initiate and complete the exit. Bot logic never
// requests eLAT_ExitTop, never steers sideways while attached, never snaps and never treats height alone as success.
// Read native occupants, including humans, without acquiring ownership. Before the grab
// match the same envelope as SetNative. Once attached compare the actual shaft frames.
LadderTraffic BotBrain::LadderAhead(CPlayer& actor, const NavPathLink& link, bool attached) const
{
	LadderTraffic out;
	auto* framework = g_pGame ? g_pGame->GetIGameFramework() : nullptr;
	auto* system = framework ? framework->GetIActorSystem() : nullptr;
	if (!system) { out.hold = true; return out; }
	const auto* mine = actor.GetPlayerStats();
	const Vec3 feet = actor.GetEntity()->GetWorldPos();
	const Vec3 base(link.a[0],link.a[1],link.a[2]), top(link.b[0],link.b[1],link.b[2]);
	bool descending = false;
	IActorIteratorPtr it = system->CreateActorIterator();
	while (IActor* other = it->Next())
	{
		CPlayer* player = CPlayer::FromIActor(other);
		if (!player || player->GetEntityId()==actor.GetEntityId() || player->GetHealth()<=0) continue;
		const auto* s = player->GetPlayerStats();
		if (!s || s->spectatorMode) continue;
		const Vec3 p = player->GetEntity()->GetWorldPos();
		if (!s->isOnLadder.Value() && !s->isExitingLadder)
		{
			// A live leader detached inside the shaft. Never drive into a falling actor.
			if (attached && player->GetEntityId()==m_ladder.Leader() &&
				(p-mine->ladderBottom).GetLength2D()<.8f &&
				!NativeLadderExitPhysicalReady({p.x,p.y,p.z},
					{mine->ladderBottom.x,mine->ladderBottom.y,mine->ladderBottom.z},
					{mine->ladderTop.x,mine->ladderTop.y,mine->ladderTop.z}))
				out.unsafe = true;
			continue;
		}
		if (attached)
		{
			if ((s->ladderBottom-mine->ladderBottom).len()>.3f || (s->ladderTop-mine->ladderTop).len()>.3f) continue;
			if (p.z < feet.z && player->GetEntityId()!=m_ladder.Leader()) continue;
		}
		else if ((s->ladderBottom-base).GetLength2D()>1.5f || fabs_tpl(s->ladderBottom.z-base.z)>1.5f ||
			(s->ladderTop-top).GetLength2D()>2.5f || fabs_tpl(s->ladderTop.z-top.z)>2.5f) continue;
		const float gap = p.z - (attached ? feet.z : max(max(feet.z,base.z),s->ladderBottom.z));
		if (gap >= out.gap) continue;
		pe_status_dynamics dynamics;
		auto* physics = player->GetEntity()->GetPhysics();
		const float vz = physics && physics->GetStatus(&dynamics) ? dynamics.v.z : s->velocity.z;
		out.actor = player->GetEntityId();
		out.gap = gap;
		descending = !s->isExitingLadder && vz < -.1f;
		// During the rising part of a native exit the gap can still be growing.
		// Hold on the slow crossing, or whenever the leader stops. No new
		// starts behind an exit. A normal climb is 4.5 * .5 * .5 * .8 m/s.
		const bool rising = s->isExitingLadder ? attached && vz > .9f : vz > .05f;
		out.hold = !(gap >= LadderSpacing() && rising);
	}
	if (attached && (descending || out.gap<2.f)) out.unsafe = true;
	return out;
}

bool BotBrain::YieldLadderTo(unsigned long long ref, const Vec3& a, float myDist2, int myNumber) const
{
	if (!m_running || m_number == myNumber || m_blackboard.health <= 0 || m_blackboard.swimming) return false;
	if (m_ladder.Active())
	{
		// Native occupants are counted once by LadderAhead. Keep the reservation
		// during approach, grab and settle, even between staggered decisions.
		if (BotConfig::Get().ladderFollow==1 && m_ladderNativeLocked &&
			(m_ladder.Phase()==LadderPhase::Climb || m_ladder.Phase()==LadderPhase::WaitExit)) return false;
		return ShouldYieldLadderStart(ref, myDist2, myNumber, m_ladderNow.ref, true, false, 0.f, m_number);
	}
	if (m_link.Active() || !m_meshPathActive || m_intent.combat == BotCombatIntent::Fire)
		return false;
	const NavPathLink* l = LinkAtCorner(m_pathIndex);
	if (!l || l->kind != NavLinkLadder) return false;
	const Vec3 feet = m_blackboard.position;
	const float d2 = (a - feet).GetLengthSquared2D();
	if (d2 > 4.0f || fabs_tpl(a.z - feet.z) > 2.0f) return false;
	return ShouldYieldLadderStart(ref, myDist2, myNumber, l->ref, false, true, d2, m_number);
}

bool BotBrain::ApplyLadderExecutor(CPlayer& actor)
{
	if (BotConfig::Get().subExit!=1) CancelLadderQueue("flag_off");
	if (m_ladder.Active()) { CancelLadderQueue("climbing"); return true; }
	// The ladder tick returns before locomotion. A new grab here would consume
	// the recovery attempt without executing it (Shore 57f00bed, t=223.90).
	if (m_trapResort.Active()) { CancelLadderQueue("trap4"); return false; }
	if (m_link.Active()) { CancelLadderQueue("link"); return false; } // an existing jump/drop keeps ownership until its own completion
	NavMeshCore* mesh=CurrentNavMesh();
	if (!mesh || !m_meshPathActive || !m_intent.move || m_intent.combat==BotCombatIntent::Fire) { CancelLadderQueue(m_intent.combat==BotCombatIntent::Fire?"combat":"path"); return false; }
	const NavPathLink* l=LinkAtCorner(m_pathIndex);
	if (!l || l->kind!=NavLinkLadder) { CancelLadderQueue("path"); return false; }
	const Vec3 a(l->a[0],l->a[1],l->a[2]);
	const Vec3 feet=m_blackboard.position;
	const float dist2=(a-feet).GetLengthSquared2D();
	if (BotConfig::Get().subExit==1 && UpdateLadderQueue(actor,*l,a,feet,dist2)) return m_subQueueStanding; // walking to the slot: the normal intent runs
	if (dist2>4.0f || fabs_tpl(a.z-feet.z)>2.0f) return false;
	const bool follow=BotConfig::Get().ladderFollow==1 && l->ref;
	const LadderTraffic ahead=follow ? LadderAhead(actor,*l,false) : LadderTraffic{};
	if (ahead.hold || (l->ref && g_pGame && g_pGame->GetBotManager().ShouldYieldLadder(l->ref,a,dist2,m_number)))
	{
		m_nextRepath=max(m_nextRepath,m_now+1.0f);
		m_trap.Reset(); m_trapResort.Reset(); m_trapStepUntil=0;
		m_combat.StopFire();
		m_intent=BotIntent();
		WBI(aim,Vec3(a.x,a.y,a.z+1.2f));
		m_locomotion.Stop(actor);
		actor.SetWarsBotActions(false,false,STANCE_STAND);
		return true;
	}
	m_ladderNow=*l;
	m_ladder.Start(m_now,LVec{l->a[0],l->a[1],l->a[2]},LVec{l->b[0],l->b[1],l->b[2]},follow);
	if (ahead.actor) WB_LOG(2,"[WarsBots] #%d LADDER follow leader=%u gap=%.2f actor=%u.",m_number,ahead.actor,ahead.gap,actor.GetEntityId());
	m_ladderNativeLocked=false; m_ladderCancelPending=false;
	WB_LOG(2,"[WarsBots] #%d LADDER start a=(%.2f,%.2f,%.2f) b=(%.2f,%.2f,%.2f) actor=%u.",m_number,
		l->a[0],l->a[1],l->a[2],l->b[0],l->b[1],l->b[2],actor.GetEntityId());
	return true;
}

// SPEC-006a p. 1: a bot heading to a slow ladder that someone else is climbing or waiting at closer to the base stands
// in a queue slot on its own approach line (2.5 / 4 / 5.5 m from the base). The SPEC-004 sensor is muted there (a queue
// is not a stall); after 25 s the bot leaves the slot and replans, and queues again only after 10 s. Normal movement
// to the slot, no SetPos or impulse. True while the bot is queued; m_subQueueStanding says whether it stands in its slot
// (stopped here like the gate yield) or walks to it (the normal intent of this frame carries the walk).
bool BotBrain::UpdateLadderQueue(CPlayer& actor,const NavPathLink& l,const Vec3& a,const Vec3& feet,float dist2)
{
	if (!SlowLadderLink(true,l.a,l.b) || dist2>7.0f*7.0f || fabs_tpl(a.z-feet.z)>2.0f || m_now<m_subQueueCooldown || !g_pGame)
	{ CancelLadderQueue("out_of_queue"); return false; }
	const int ahead=g_pGame->GetBotManager().LadderQueueAhead(l.ref,a,dist2,m_number)
		+ int(BotConfig::Get().ladderFollow==1 && LadderAhead(actor,l,false).hold);
	// A transient empty queue releases movement immediately. Keep only the
	// wait clock for the same ladder within the existing freshness interval.
	if (m_subQueueRef && (m_subQueueRef!=l.ref || (m_subQueueSlot<0 && m_now-m_subQueueAt>0.5f)))
		CancelLadderQueue("front");
	if (ahead<=0)
	{
		m_subQueueSlot=-1;
		m_subQueueStanding=false;
		return false;
	}
	if (!m_subQueueRef) { m_subQueueRef=l.ref; m_subQueueSince=m_now; m_subQueueSlot=-1; }
	m_subQueueAt=m_now;
	// Codex #38: the queue owns the bot - an UNSTICK chain already running (jump/strength/back-off) ends here, its intent too.
	m_unstickSteps.Reset(); m_unstickStuck=false; m_unstickHasStall=false; m_unstickBackTried=false;
	m_intent.jump=BotJump::None; m_intent.unstickStrength=false; m_intent.unstickClimb=false;
	if (LadderQueueTimedOut(m_subQueueSince,m_now))
	{
		WB_LOG(1,"[WarsBots] #%d SUB QUEUE timeout ladder=%llu waited=%.1f actor=%u.",m_number,l.ref,m_now-m_subQueueSince,actor.GetEntityId());
		m_subQueueRef=0; m_subQueueAt=-1e9f; m_subQueueCooldown=m_now+10.0f; m_nextRepath=m_minRepath=0;
		return false;
	}
	Vec3 dir=feet-a; dir.z=0;
	if (dir.GetLengthSquared()<0.01f) dir=Vec3(1,0,0);
	dir.Normalize();
	const Vec3 wanted=a+dir*LadderQueueOffset(ahead);
	const float from[3]={feet.x,feet.y,feet.z}, goal[3]={wanted.x,wanted.y,wanted.z};
	float projected[3];
	auto* mesh=CurrentNavMesh();
	const auto move=mesh ? LadderQueueLanding(*mesh,from,goal,projected) : LadderQueueMove::Wait;
	const bool safe=move!=LadderQueueMove::Wait;
	const Vec3 slot=safe ? Vec3(projected[0],projected[1],projected[2]) : feet;
	if (m_subQueueSlot!=ahead)
	{
		m_subQueueSlot=ahead;
		WB_LOG(1,"[WarsBots] #%d SUB QUEUE slot=%.1f ladder=%llu ahead=%d waited=%.1f actor=%u safe=%d requested=(%.2f,%.2f,%.2f) goal=(%.2f,%.2f,%.2f)",
			m_number,LadderQueueOffset(ahead),l.ref,ahead,m_now-m_subQueueSince,actor.GetEntityId(),int(safe),
			wanted.x,wanted.y,wanted.z,slot.x,slot.y,slot.z);
	}
	m_unstickSensor.Reset(); m_trap.Reset(); m_trapResort.Reset(); m_trapStepUntil=0;   // waiting in a queue is not a stall
	// No valid slot: wait in place under the same queue timeout. A blocked
	// ray cannot send us into ordinary movement or reset the wait budget.
	m_subQueueStanding=!safe || (move==LadderQueueMove::Slot && (slot-feet).GetLengthSquared2D()<=0.6f*0.6f);
	if (!m_subQueueStanding)
	{
		m_intent.meshPath=true;
		m_intent.arrive=move==LadderQueueMove::Align ? .10f : .5f;
		WBI_MOVETO(slot,Vec3(a.x,a.y,a.z+1.2f));
		m_intent.queueAlign=move==LadderQueueMove::Align;
		WBI(gait,BotGait::Walk); return true;
	}
	m_combat.StopFire();
	m_intent=BotIntent();
	WBI(aim,Vec3(a.x,a.y,a.z+1.2f));
	m_locomotion.Stop(actor);
	actor.SetWarsBotActions(false,false,STANCE_STAND);
	return true;
}

// SPEC-006a p. 2: the stalled transition ends within 3 m of a slow ladder start: neither a back-off ban nor memory.
bool BotBrain::UnstickAtSlowLadder(const NavMeshCore* mesh) const
{
	if (BotConfig::Get().subExit!=1 || !mesh) return false;
	const float to[3]={m_unstickTo.x,m_unstickTo.y,m_unstickTo.z};
	return mesh->NearSlowLadderStart(to);
}

// SPEC-006a p. 4 (D-058): course to the open-water target by XY. The bot view is yaw-only (Player.cpp
// UpdateWarsBotMotion) and BotMovement drops direction.z, so pitching the aim would not dive; the descent is the native
// swim control instead: ACTION_CROUCH while a deck/hull is overhead (ProcessSwimming, world-space down, only after
// 0.5 s in water); with open sky ACTION_JUMP, the native controlled ascent, up to 1.5 m under the surface
// (SubSwimVertical; Codex #41 re-review: there is no native auto float-up). Ends on the physical success (the start
// reaches the open water on the mesh again), on leaving the water, flag OFF, or after 45 s (ladder queue = backup).
Vec3 BotBrain::SubSwimStep(const Vec3& feet)
{
	NavMeshCore* mesh = CurrentNavMesh();
	if (!m_subSwim || !mesh) return m_pathGoal;   // TickSubSwim cancels at the start of the tick (single cancel path)
	const float p[3] = {feet.x, feet.y, feet.z};
	const float surface = m_blackboard.waterValid ? m_blackboard.waterZ : m_subSwimTarget.z;   // native plane, else target
	const int vertical = SubSwimVertical(mesh->SolidAbove(p), surface, feet.z);
	if (vertical > 0 && !m_subSwimUp)
		WB_LOG(1, "[WarsBots] #%d SUB SWIM ascend t=%.1f pos=(%.1f,%.1f,%.1f) surface=%.1f actor=%u.", m_number, m_now - m_subSwimSince, feet.x, feet.y, feet.z, surface, m_actorId);
	m_subSwimDown = vertical < 0; m_subSwimUp = vertical > 0;
	return Vec3(m_subSwimTarget.x, m_subSwimTarget.y, feet.z);
}

bool BotBrain::SubSwimDescending() const
{
	return m_subSwim && m_subSwimDown && m_blackboard.swimming && BotConfig::Get().subExit == 1;
}

bool BotBrain::SubSwimAscending() const
{
	return m_subSwim && m_subSwimUp && !m_subSwimDown && m_blackboard.swimming && BotConfig::Get().subExit == 1;
}

void BotBrain::CancelSubSwim(CPlayer& actor, const char* why, const Vec3& feet)
{
	if (m_subSwim)
	{
		WB_LOG(1, "[WarsBots] #%d SUB SWIM failed reason=%s t=%.1f pos=(%.1f,%.1f,%.1f) actor=%u.", m_number, why, m_now - m_subSwimSince, feet.x, feet.y, feet.z, m_actorId);
		m_subSwimCooldown = m_now + 30.f; m_nextRepath = m_minRepath = 0;
	}
	m_subSwim = false; m_subSwimDown = false; m_subSwimUp = false; m_subSwimClear = false; m_intent.swimDown = false; m_intent.swimUp = false;
	actor.SetWarsBotSwimDown(false);
}

// Every decision tick, whether or not the task calls Steer: flag OFF, out of the water or 30 s end the swim-out.
void BotBrain::TickSubSwim(CPlayer& actor, const Vec3& feet)
{
	if (!m_subSwim) return;
	if (BotConfig::Get().subExit != 1) CancelSubSwim(actor, "flag_off", feet);
	else if (!CurrentNavMesh()) CancelSubSwim(actor, "no_mesh", feet);
	else if (!m_blackboard.swimming) CancelSubSwim(actor, "left_water", feet);
	else if (m_now - m_subSwimSince > 45.f) CancelSubSwim(actor, "timeout", feet);   // 30 s descent/traverse + ~20 m ascent
}

// SPEC-006a p. 4 (Codex #41): own dispatch. A bot swimming under a deck/hull whose start does not reach the open water
// (the per-bot reach that also makes a PS task bot_unreachable) starts the swim-out here, so a task that never calls
// Steer (PS hold/unreachable, standing) cannot skip it; while active it drives the bot and ends on the physical
// success (the start reaches the open water again; no timer success, no SetPos). 2 Hz probes.
bool BotBrain::SubSwimRescue(CPlayer& actor, float decisionTime, const Vec3& feet)
{
	if (BotConfig::Get().subExit != 1 || !m_blackboard.swimming) return false;
	NavMeshCore* mesh = CurrentNavMesh();
	if (!mesh) return false;
	const float p[3] = {feet.x, feet.y, feet.z};
	NavQueryBounds water; const bool waterStart = WaterStartBounds(m_blackboard, feet.z, water);
	if (!m_subSwim)
	{
		if (m_now < m_subSwimCooldown || m_now < m_subSwimProbeAt) return false;
		m_subSwimProbeAt = m_now + 0.5f;
		float w[3];
		if (!mesh->SolidAbove(p) || !mesh->NearestOpenWater(p, 40.f, w)) return false;
		if (mesh->Reachable(p, w, 2.6f, waterStart ? &water : nullptr)) return false;   // a normal path exists
		m_subSwim = true; m_subSwimDown = true; m_subSwimSince = m_now; m_subSwimTarget = Vec3(w[0], w[1], w[2]);
		WB_LOG(1, "[WarsBots] #%d SUB SWIM start pos=(%.1f,%.1f,%.1f) target=(%.1f,%.1f,%.1f) reason=rescue actor=%u.", m_number,
			feet.x, feet.y, feet.z, w[0], w[1], w[2], m_actorId);
	}
	else if (m_now >= m_subSwimProbeAt)
	{
		m_subSwimProbeAt = m_now + 0.5f;
		const float w[3] = {m_subSwimTarget.x, m_subSwimTarget.y, m_subSwimTarget.z};
		if (mesh->Reachable(p, w, 2.6f, waterStart ? &water : nullptr))
		{   // physical success: the start reaches the open water on the mesh again
			WB_LOG(1, "[WarsBots] #%d SUB SWIM done t=%.1f pos=(%.1f,%.1f,%.1f) actor=%u.", m_number, m_now - m_subSwimSince, feet.x, feet.y, feet.z, m_actorId);
			m_subSwim = false; m_subSwimDown = false; m_subSwimUp = false; m_nextRepath = m_minRepath = 0;
			actor.SetWarsBotSwimDown(false);
			return false;
		}
	}
	const Vec3 step = SubSwimStep(feet);
	WBI_MOVETO(step, step + Vec3(0, 0, 1.2f));
	ExecuteIntent(actor, decisionTime);
	return true;
}

bool BotBrain::LadderQueued() const
{ return m_subQueueRef != 0 && m_subQueueSlot > 0 && BotConfig::Get().subExit == 1 && m_now - m_subQueueAt <= 0.5f; }

// The one way out of a queue (flag OFF, climbing, link, combat, path change, front of the queue, other ladder, reset).
void BotBrain::CancelLadderQueue(const char* why)
{
	if (!m_subQueueRef) return;
	WB_LOG(2,"[WarsBots] #%d SUB QUEUE cancel reason=%s ladder=%llu waited=%.1f.",m_number,why,m_subQueueRef,m_now-m_subQueueSince);
	m_subQueueRef=0; m_subQueueAt=-1e9f; m_subQueueSlot=-1; m_subQueueStanding=false;
}

bool BotBrain::LadderQueuedAhead(unsigned long long ref, const Vec3& a, float myDist2, int myNumber) const
{
	if (!m_running || m_number == myNumber || m_blackboard.health <= 0 || m_blackboard.swimming) return false;
	if (m_ladder.Active()) return BotConfig::Get().ladderFollow==1 ? YieldLadderTo(ref,a,myDist2,myNumber) : m_ladderNow.ref==ref;
	const bool queued = LadderQueued() && m_subQueueRef == ref;
	if (!queued && !YieldLadderTo(ref, a, 1e9f, myNumber)) return false;   // climbing or waiting at the 2 m gate
	const float d2 = (a - m_blackboard.position).GetLengthSquared2D();
	return d2 + 0.01f < myDist2 || (std::fabs(d2 - myDist2) <= 0.01f && m_number < myNumber);
}

// One cancellation path for fail / flag-OFF / death / stop / reset. It clears native ladder mode as a FAILURE
// (never success), stops bot input/fire, and optionally bans the link and re-paths.
void BotBrain::CancelLadder(CPlayer& actor, const char* why, bool ban)
{
	SPlayerStats* stats=actor.GetPlayerStats();
	const bool nativeAttached=stats && (stats->isOnLadder.Value() || stats->isExitingLadder);
	const bool hadRoute=m_ladder.Active() || m_ladderNativeLocked || m_ladderNow.ref || m_ladderCancelPending;
	m_ladderCancelPending=false; // also consume a reset whose native revive already cleared ladder stats
	actor.RestoreWarsBotLadderGraph();
	if (!hadRoute && !nativeAttached) return;
	WB_LOG(1,"[WarsBots] #%d LADDER cancel reason=%s nativeOn=%d exiting=%d pos=(%.2f,%.2f,%.2f) actor=%u.",m_number,
		why,nativeAttached?1:0,(stats&&stats->isExitingLadder)?1:0,
		actor.GetEntity()->GetWorldPos().x,actor.GetEntity()->GetWorldPos().y,actor.GetEntity()->GetWorldPos().z,
		actor.GetEntityId());
	m_combat.StopFire();
	m_intent=BotIntent();
	if (nativeAttached) actor.RequestLeaveLadder(CPlayer::eLAT_ReachedEnd); // cleanup only, never route success
	m_locomotion.Stop(actor);
	actor.SetWarsBotActions(false,false,STANCE_STAND);
	if (ban)
	{
		NavMeshCore* mesh=CurrentNavMesh();
		if (mesh && m_ladderNow.ref)
		{
			if (BotConfig::Get().ladderBan!=1) mesh->BanLink(m_ladderNow.ref);   // 0: the whole level, first failure
			else
			{   // SPEC-009: one failure -> this bot avoids the link; several bots / repeats -> everyone, for a while
				const LadderBanDecision d=SharedLinkFailure(*mesh,m_ladderNow.ref);   // bans the mesh only if no bot is stranded
				if (d.scope!=LadderBanScope::Level) { m_ladderAvoidRef=m_ladderNow.ref; m_ladderAvoidUntil=d.until; }
				WB_LOG(1,"[WarsBots] #%d LADDER ban link=%llu scope=%s until=%.1f fails=%d bots=%d kept_exit=%d actor=%u.",m_number,
					m_ladderNow.ref,d.scope==LadderBanScope::Level?"level":"bot",d.until,d.fails,d.bots,int(d.keptExit),actor.GetEntityId());
			}
		}
	}
	m_path.clear(); m_pathLinks.clear(); m_pathIndex=0; m_cornerFor=size_t(-1); m_nextRepath=m_minRepath=0; m_meshPathActive=false;
	m_ladder.Reset(); m_ladderNativeLocked=false; m_ladderNow=NavPathLink();
}

void BotBrain::UpdateLadder(CPlayer& actor, float dt)
{
	SPlayerStats* stats=actor.GetPlayerStats();
	const Vec3 feet=actor.GetEntity()->GetWorldPos();
	if (!stats || actor.IsFrozen() || stats->isRagDoll || actor.GetLinkedEntity() ||
		stats->inFreefall.Value()>0 || stats->inZeroG || stats->isGrabbed || stats->spectatorMode || stats->flyMode ||
		LadderApproachInvalid(m_ladder.Phase(),stats->isOnLadder.Value(),stats->isExitingLadder,
			m_blackboard.swimming || actor.ShouldSwim(),feet.z,m_ladderNow.a[2]))
	{
		CancelLadder(actor,"movement_state",false);
		return;
	}
	const LVec look=m_ladder.GrabLook(LVec{feet.x,feet.y,feet.z},m_now);
	const Vec3 center(look.x,look.y,look.z);
	LadderInput in;
	in.now=m_now; in.feet=LVec{feet.x,feet.y,feet.z}; in.grounded=m_blackboard.grounded;
	in.onLadder=stats && stats->isOnLadder.Value();
	in.exiting=stats && stats->isExitingLadder;
	in.atTop=stats && (stats->ladderTop - feet).len() < 2.5f;
	// Probe in the actual grab phase. Once attached, the native frame is locked: no ray may mutate it mid-climb.
	const LadderPhase phase=m_ladder.Phase();
	// Latch safety through a live flag change until this traversal ends.
	if (m_ladder.Follow() && !in.exiting && phase!=LadderPhase::Settle && phase!=LadderPhase::WaitExit)
	{
		in.ahead=LadderAhead(actor,m_ladderNow,in.onLadder);
		if (in.ahead.unsafe || (!in.onLadder && in.ahead.hold && phase!=LadderPhase::Climb &&
			(!in.ahead.actor || in.ahead.gap<LadderSpacing())))
		{
			CancelLadder(actor,in.ahead.unsafe?"leader_lost":"occupied",false);
			return;
		}
	}
	if ((phase==LadderPhase::Approach || phase==LadderPhase::Grab) && !in.onLadder && !m_ladderNativeLocked && !in.ahead.hold)
	{
		m_locomotion.Look(actor,center);
		// Validate in the actual grab phase, immediately before the native call. Lock only after attachment.
		in.canGrab=phase==LadderPhase::Grab && actor.IsLadderUsable();
		if (in.canGrab)
		{
			if (!stats || !m_ladder.SetNative(
				LVec{stats->ladderBottom.x,stats->ladderBottom.y,stats->ladderBottom.z},
				LVec{stats->ladderTop.x,stats->ladderTop.y,stats->ladderTop.z},
				LVec{stats->ladderOrientation.x,stats->ladderOrientation.y,stats->ladderOrientation.z}))
				m_ladder.RejectNative();
		}
	}
	const bool waiting=m_ladder.Waiting();
	const LadderOutput o=m_ladder.Update(in);
	if (waiting!=o.waiting)
		WB_LOG(2,"[WarsBots] #%d LADDER wait=%d leader=%u gap=%.2f actor=%u.",m_number,int(o.waiting),in.ahead.actor,
			in.ahead.actor?in.ahead.gap:0.f,actor.GetEntityId());
	if (o.grab)
	{
		actor.RequestGrabOnLadder(CPlayer::eLAT_Use);
		m_ladderNativeLocked=stats && stats->isOnLadder.Value();
		in.onLadder=m_ladderNativeLocked;
	}
	// The executor needs the actual validated landing, not an assumed distance in front of the ladder.
	if (m_ladderNativeLocked && in.onLadder)
	{
		actor.SetWarsBotLadderExitTarget(Vec3(m_ladderNow.b[0],m_ladderNow.b[1],m_ladderNow.b[2]));
	}
	if (o.phase==LadderPhase::Done)
	{
		actor.RestoreWarsBotLadderGraph();
		WB_LOG(2,"[WarsBots] #%d LADDER done nativeOn=%d exiting=%d grounded=%d pos=(%.2f,%.2f,%.2f) actor=%u.",m_number,
			in.onLadder?1:0,in.exiting?1:0,in.grounded?1:0,feet.x,feet.y,feet.z,actor.GetEntityId());
		const size_t next=size_t(m_ladderNow.corner)+1;
		m_cornerFor=size_t(-1);
		m_pathIndex=m_path.empty()?0:(next<m_path.size()?next:m_path.size()-1);
		m_ladder.Reset(); m_ladderNativeLocked=false; m_ladderCancelPending=false; m_ladderNow=NavPathLink();
		return;
	}
	if (o.phase==LadderPhase::Failed)
	{
		if (o.fail==LadderFail::Timeout && m_ladder.Waited()) { CancelLadder(actor,"traffic_timeout",false); return; }
		static const char* const why[]={"none","timeout","no_grab","lost","blocked_top","wrong_floor","wrong_ladder"};
		WB_LOG(1,"[WarsBots] #%d LADDER failed reason=%s nativeOn=%d exiting=%d grounded=%d pos=(%.2f,%.2f,%.2f) actor=%u.",
			m_number,why[int(o.fail)],in.onLadder?1:0,in.exiting?1:0,in.grounded?1:0,feet.x,feet.y,feet.z,actor.GetEntityId());
		CancelLadder(actor,why[int(o.fail)],true);
		return;
	}
	m_intent=BotIntent();
	m_combat.StopFire();
	const LVec& into=m_ladder.Into();
	WBI(aim,feet+Vec3(into.x*2.f,into.y*2.f,1.6f)); // retain a real view target while native exit owns motion
	if (o.phase==LadderPhase::WaitExit)
	{
		// Native root motion owns the exit. Do not send Stop or a sideways target: wait for native completion.
	}
	else if (o.waiting) m_locomotion.Stop(actor);
	else if (in.onLadder)
	{
		WBI(move,true);
		const Vec3 current=actor.GetEntity()->GetWorldPos();
		m_intent.destination=current+Vec3(into.x*2.f,into.y*2.f,0);
		WBI(gait,BotGait::Walk);
		WBI(suitMode,NANOMODE_DEFENSE);
		m_intent.combat=BotCombatIntent::None; m_intent.jump=BotJump::None; m_intent.linkJump=false;
		m_intent.meshPath=false; m_intent.arrive=0.5f;
		m_locomotion.ExecuteLadder(actor,m_intent.destination,m_intent.aim,dt,true);
	}
	else
	{
		// Approach, grab approach and post-exit settle use the ordinary safe executor and its canMove/gates.
		WBI(move,true);
		m_intent.destination=Vec3(o.moveTo.x,o.moveTo.y,o.moveTo.z);
		WBI(aim,center);
		WBI(gait,BotGait::Walk);
		WBI(suitMode,NANOMODE_DEFENSE);
		m_intent.combat=BotCombatIntent::None; m_intent.jump=BotJump::None; m_intent.linkJump=false;
		m_intent.meshPath=false; m_intent.arrive=o.arrive; m_intent.swimDown=false; m_intent.swimUp=false;
		m_locomotion.Execute(actor,m_intent,m_blackboard,m_now,dt);
	}
	if (m_verbose) WB_LOG(2,"[WarsBots] #%d LADDER phase=%d grab=%d climb=%d settle=%d nativeOn=%d exiting=%d grounded=%d vz=%.2f pos=(%.2f,%.2f,%.2f) actor=%u.",
		m_number,int(o.phase),o.grab?1:0,o.climbing?1:0,o.settling?1:0,in.onLadder?1:0,in.exiting?1:0,in.grounded?1:0,
		m_blackboard.velocity.z,feet.x,feet.y,feet.z,actor.GetEntityId());
}

// ---------------------------------------------------------------------------------------------- C-036 links
// After normal suit arbitration. Reserve the next switch for the first off-mesh edge
// only. Never set the urgent bit or restart the two-second cooldown with a short Speed burst.
void BotBrain::PrepareLinkSuit()
{
	const auto& bb=m_blackboard;
	const auto& cfg=BotConfig::Get();
	constexpr float maxPreparation=2.25f; // one suit cooldown plus two decision ticks
	const auto previous=m_linkPrepRef;
	const bool wasPreparing=previous && m_linkPrepLast-m_linkPrepSince<=maxPreparation;
	m_linkPrepRef=0;
	if (m_link.Active()) return; // the executor has taken over the suit
	const bool safe=cfg.linkReady==1 && cfg.jumpLinks==1 && m_meshPathActive && m_intent.meshPath &&
		m_intent.move && m_intent.combat==BotCombatIntent::None && !m_intent.strafe &&
		m_intent.jump==BotJump::None && !m_intent.unstickStrength && !m_intent.queueAlign &&
		!m_trapResort.Active() && m_trap.Level()==0 && m_unstickSteps.Step()==UnstickStep::None &&
		m_now>=m_escapeUntil && m_now>=m_withdrawUntil && m_now>=m_testModeUntil &&
		bb.canMove && bb.suitActive && !bb.waterMovement && bb.energy>=LinkParams{}.strengthEnergy &&
		!bb.visible && !m_combat.Visible() && !m_combat.DamageMemory(m_now) && m_now>=bb.damagedUntil &&
		m_intent.suitMode!=NANOMODE_CLOAK && (bb.grounded || (wasPreparing && bb.velocity.z> -3.f));
	if (safe && m_pathIndex<m_path.size() && (m_intent.destination-m_path[m_pathIndex]).GetLengthSquared()<.25f)
	{
		for (const auto& link : m_pathLinks)
		{
			if (size_t(link.corner)<m_pathIndex) continue;
			if (link.kind!=NavLinkStrength || !link.ref || size_t(link.corner)>=m_path.size() ||
				link.b[2]-link.a[2]>LinkParams{}.maxStrengthRise) break;
			Vec3 from=bb.position;
			float distance=0.f;
			for (size_t i=m_pathIndex; i<=size_t(link.corner); ++i)
			{
				distance+=(m_path[i]-from).GetLength();
				from=m_path[i];
				if (distance>20.f) break;
			}
			const float speed=bb.velocity.GetLength2D();
			if (speed<1.f || distance>20.f) break;
			const float eta=distance/speed;
			const float cooldown=max(0.f,bb.nextSuitChange-m_now);
			if (previous && previous!=link.ref) break;
			// After the deadline, leave the regular policy in control until
			// we leave this approach. A stalled bot cannot refresh the timer.
			if (previous && !wasPreparing)
			{
				m_linkPrepRef=previous;
				m_linkPrepLast=m_now;
				return;
			}
			// Preserve Armor if starting Speed now would lock out Strength.
			if (eta<=maxPreparation && bb.mode==NANOMODE_DEFENSE && m_intent.suitMode==NANOMODE_SPEED)
			{ WBI(suitMode,NANOMODE_DEFENSE); m_speedTravel=false; }
			if (eta>max(previous?1.3f:.9f,cooldown+.25f)) break;
			if (!previous)
			{
				m_linkPrepSince=m_now;
				WB_LOG(2,"[WarsBots] #%d LINK ready plan link=%llu eta=%.2f cooldown=%.2f actor=%u.",
					m_number,link.ref,eta,cooldown,m_actorId);
			}
			m_linkPrepRef=link.ref;
			m_linkPrepLast=m_now;
			if (m_now-m_linkPrepSince>maxPreparation) break;
			if (cooldown<=0.f || bb.mode==NANOMODE_STRENGTH)
			{ WBI(suitMode,NANOMODE_STRENGTH); m_speedTravel=false; }
			return;
		}
	}
	if (wasPreparing)
		WB_LOG(2,"[WarsBots] #%d LINK ready cancel link=%llu actor=%u.",m_number,previous,m_actorId);
	// Defense can always interrupt Strength, including during cooldown.
	if (wasPreparing && bb.mode==NANOMODE_STRENGTH && m_intent.jump==BotJump::None && !m_intent.unstickStrength)
	{ WBI(suitMode,NANOMODE_DEFENSE); m_speedTravel=false; }
}

// Takes over at a link take-off corner of a Detour path and runs BotJumpLink until landing; a failed link is banned.
void BotBrain::ApplyLinkExecutor(CPlayer& actor)
{
	if (m_ladder.Active()) return; // DS-107: the native ladder owns this leg
	NavMeshCore* mesh=CurrentNavMesh();
	const Vec3 feet=m_blackboard.position;
	if (!mesh) { m_link.Reset(); return; }
	if (!m_link.Active())
	{
		if (!m_meshPathActive || !m_intent.move || m_intent.combat==BotCombatIntent::Fire) return;
		const NavPathLink* l=LinkAtCorner(m_pathIndex);
		if (!l) return;
		if (l->kind!=NavLinkDrop && l->kind!=NavLinkJump && l->kind!=NavLinkStrength) return;
		const Vec3 a(l->a[0],l->a[1],l->a[2]);
		if ((a-feet).GetLengthSquared2D()>4.0f || fabs_tpl(a.z-feet.z)>2.0f) return;
		m_linkNow=*l;
		const LinkMove move=l->kind==NavLinkStrength?LinkMove::Strength:(l->kind==NavLinkJump?LinkMove::Jump:LinkMove::Drop);
		m_link.Start(m_now,move,JVec{l->a[0],l->a[1],l->a[2]},JVec{l->b[0],l->b[1],l->b[2]});
		WB_LOG(2,"[WarsBots] #%d LINK start kind=%s a=(%.2f,%.2f,%.2f) b=(%.2f,%.2f,%.2f) energy=%.0f actor=%u.",m_number,NavLinkName(l->kind),
			l->a[0],l->a[1],l->a[2],l->b[0],l->b[1],l->b[2],m_blackboard.energy,actor.GetEntityId());
	}
	LinkInput in;
	in.now=m_now; in.feet=JVec{feet.x,feet.y,feet.z}; in.grounded=m_blackboard.grounded;
	in.strengthActive=m_blackboard.suitActive && m_blackboard.mode==NANOMODE_STRENGTH;
	in.armorActive=!m_blackboard.suitActive || m_blackboard.mode==NANOMODE_DEFENSE;
	in.energy=m_blackboard.energy;
	in.speed=m_blackboard.velocity.GetLength2D();
	in.linkReady=BotConfig::Get().linkReady==1 && m_link.Move()==LinkMove::Strength;
	in.vx=m_blackboard.velocity.x; in.vy=m_blackboard.velocity.y;
	const LinkPhase before=m_link.Phase();
	if (in.linkReady && in.grounded && in.strengthActive &&
		(before==LinkPhase::RunUp || (before==LinkPhase::Approach && !m_link.RunningAlong(in))))
	{
		const JVec r=m_link.RunUpPoint();
		const float from[3]={feet.x,feet.y,feet.z}, goal[3]={r.x,r.y,r.z};
		float floor[3];
		in.clearRunUp=fabs_tpl(feet.z-r.z)<.4f && mesh->Project(goal,floor,.2f,.4f,.4f) && fabs_tpl(floor[2]-r.z)<.4f &&
			mesh->RayClear(from,goal) && mesh->RayClear(goal,m_linkNow.a);
	}
	const LinkOutput o=m_link.Update(in);
	if (in.linkReady && before!=o.phase)
		WB_LOG(2,"[WarsBots] #%d LINK phase=%d from=%d speed=%.2f aligned=%d backGap=%.2f actor=%u.",
			m_number,int(o.phase),int(before),in.speed,int(m_link.RunningAlong(in)),BotJumpLink::Dist2D(in.feet,m_link.RunUpPoint()),actor.GetEntityId());
	if (o.phase==LinkPhase::Done)
	{
		WB_LOG(2,"[WarsBots] #%d LINK done kind=%s at=(%.2f,%.2f,%.2f) actor=%u.",m_number,NavLinkName(m_linkNow.kind),feet.x,feet.y,feet.z,actor.GetEntityId());
		{ const size_t next=size_t(m_linkNow.corner)+1; m_cornerFor=size_t(-1); m_pathIndex=m_path.empty()?0:(next<m_path.size()?next:m_path.size()-1); }
		m_link.Reset();
		return;
	}
	if (o.phase==LinkPhase::Failed)
	{
		static const char* const why[]={"none","timeout","no_takeoff","missed_landing","no_energy","too_high"};
		WB_LOG(1,"[WarsBots] #%d LINK failed kind=%s reason=%s at=(%.2f,%.2f,%.2f)%s actor=%u.",m_number,NavLinkName(m_linkNow.kind),
			why[int(o.fail)],feet.x,feet.y,feet.z,o.fail==LinkFail::NoEnergy?"":" -> fail noted",actor.GetEntityId());
		// O-027: one failure can be timing (hit, cooldown, short run-up) -> ban a link only on its second failure.
		// DS-046: a link above the jump rise is impossible; ban it at once, do not waste two probes.
		if (BotConfig::Get().ladderBan!=1)
		{
			if (o.fail==LinkFail::TooHigh) mesh->BanLink(m_linkNow.ref);
			else if (o.fail!=LinkFail::NoEnergy && mesh->NoteLinkFailure(m_linkNow.ref)) mesh->BanLink(m_linkNow.ref);
		}
		else if (o.fail!=LinkFail::NoEnergy)
		{   // Codex 15.11 #52 (wb_bot_ladder_ban 1): jump links follow the ladder rule - this bot avoids the link for 30 s;
			// a shared ban only after failures by two different bots, for 120 s, then lifted (ReleaseLadderBans).
			const LadderBanDecision d=SharedLinkFailure(*mesh,m_linkNow.ref);   // bans the mesh only if no bot is stranded
			if (d.scope!=LadderBanScope::Level) { m_jumpAvoidRef=m_linkNow.ref; m_jumpAvoidUntil=d.until; }
			WB_LOG(1,"[WarsBots] #%d LINK ban link=%llu kind=%s scope=%s until=%.1f fails=%d bots=%d actor=%u.",m_number,m_linkNow.ref,
				NavLinkName(m_linkNow.kind),d.scope==LadderBanScope::Level?"level":"bot",d.until,d.fails,d.bots,actor.GetEntityId());
		}
		m_link.Reset(); m_path.clear(); m_pathLinks.clear(); m_pathIndex=0; m_cornerFor=size_t(-1); m_nextRepath=m_minRepath=0;
		return;
	}
	if (!m_link.Active()) return;
	WBI(move,true);
	m_intent.destination=Vec3(o.moveTo.x,o.moveTo.y,o.moveTo.z);
	// Active links skip SteerCorners: the default 0.8 m stop radius is
	// outside RunUp's 0.7 m arrival test. Let the link own arrival.
	WBI(gait,o.slow?BotGait::Walk:BotGait::Run);
	if (in.linkReady && o.phase==LinkPhase::RunUp)
	{
		m_intent.arrive=.2f;
		// Carry the approach sprint only on a verified straight leg, while
		// heading toward the staging point. Leave room to reverse at a run.
		const Vec3 back=m_intent.destination-feet;
		const float distance=back.GetLength2D();
		if (in.clearRunUp && in.energy>=LinkParams{}.strengthEnergy && distance>1.8f &&
			back.x*in.vx+back.y*in.vy > .7f*distance*in.speed && m_intent.combat==BotCombatIntent::None)
			WBI(gait,BotGait::Sprint);
	}
	if (m_link.Phase()==LinkPhase::Act && m_link.Move()!=LinkMove::Drop) WBI(gait,BotGait::Sprint); // c066: Strength links still land short
	WBI(jump,o.jump==LinkJumpRequest::Strength?BotJump::Strength:(o.jump==LinkJumpRequest::Normal?BotJump::Normal:BotJump::None));
	m_intent.linkJump=m_intent.jump!=BotJump::None;
	if (o.wantStrength) WBI(suitMode,NANOMODE_STRENGTH);
	else if (o.wantArmor) WBI(suitMode,NANOMODE_DEFENSE);
	m_speedTravel=false;
}

static_assert(__LINE__ < 3000, "Brain telemetry range exhausted");
}
