#include "PortIncludes.h"
#define WB_BRAIN_BASE 3000
#include "BotBrainInternal.h"
#ifdef _WIN32
#include <windows.h>
#endif

namespace WarsBots
{
namespace {
// Sample only for wb_path_trace. Windows accounts CPU time in coarse
// increments. Cycles are independent evidence, not a conversion to ms.
struct PathThreadSample
{
	long long ticks=-1, cycles=-1;
	static PathThreadSample Read()
	{
		PathThreadSample s;
#ifdef _WIN32
		const auto thread=GetCurrentThread();
		FILETIME created, exited, kernel, user;
		if (GetThreadTimes(thread,&created,&exited,&kernel,&user))
		{
			auto ticks100ns=[](FILETIME t) { return (static_cast<long long>(t.dwHighDateTime)<<32) | t.dwLowDateTime; };
			s.ticks=ticks100ns(kernel)+ticks100ns(user);
		}
		ULONG64 count=0;
		if (QueryThreadCycleTime(thread,&count)) s.cycles=static_cast<long long>(count);
#endif
		return s;
	}
	double MsSince(PathThreadSample start) const
	{
		return start.ticks>=0 && ticks>=start.ticks ? (ticks-start.ticks)*.0001 : -1.;
	}
	long long CyclesSince(PathThreadSample start) const
	{
		return start.cycles>=0 && cycles>=start.cycles ? cycles-start.cycles : -1;
	}
};
}

// Long moves use native Speed sprint like a player holding Shift, with energy hysteresis;
// occasionally a forward Strength jump once Speed has been held long enough to switch modes.
void BotBrain::TravelGait(float distance)
{
    if(BotPaceEnabled()){
        const bool allowed=m_profile.skill!=BotSkill::Beginner || m_profile.useSpeed;
        m_speedTravel=allowed && PaceSpeedBurst(m_speedTravel,distance,m_blackboard.energy);
        // Basic Armor sprint is available to every skill; complex Speed burst keeps the Beginner gate.
        WBI(gait,distance>=3.f?BotGait::Sprint:BotGait::Run);
        WBI(suitMode,m_speedTravel?NANOMODE_SPEED:NANOMODE_DEFENSE);
        if(!m_speedTravel)return;
    }else{
	if (!m_profile.useSpeed) { WBI(gait,BotGait::Run); return; }
	if (m_speedTravel) { if (m_blackboard.energy < 55.0f || distance < 8.0f) m_speedTravel = false; }
	else if (m_blackboard.energy > 120.0f && distance > 15.0f) m_speedTravel = true;
	WBI(gait,m_speedTravel ? BotGait::Sprint : BotGait::Run);
	if (!m_speedTravel) return;
	WBI(suitMode,NANOMODE_SPEED);
    }
	// Speed drains energy fast, so a ">160" threshold was almost never met: jump at >130 instead.
	// Owner playtest 25.10: 157 of 364 Strength jumps came from this random travel hop - "jumps in Strength for no
	// reason". wb_bot_jump_sanity drops it.
	if (BotConfig::Get().jumpSanity != 1 && distance > 15.0f && m_blackboard.grounded && m_blackboard.energy > 130.0f &&
		m_now >= m_blackboard.nextSuitChange && m_now >= m_nextTravelJump)
	{
		m_nextTravelJump = m_now + 5.0f + Rand01() * 5.0f;
		if (Rand01() < 0.7f) { WBI(jump,BotJump::Strength); WBI(suitMode,NANOMODE_STRENGTH); }
	}
}

Vec3 BotBrain::Steer(const Vec3& feet, const Vec3& goal, int squadTarget)
{
	const BotNav& nav = g_pGame->GetBotManager().Nav();
	NavMeshCore* mesh = CurrentNavMesh(); // P0, wb_bot_navmesh: Detour corners instead of the sparse ray graph
	m_cornerSlow = false;
	if (m_pathClearance && BotConfig::Get().cornerClearance!=1)
	{
		if (!m_path.empty()) m_path.swap(m_clearanceRawPath);
		m_clearanceRawPath.clear();
		m_pathClearance=false; m_cornerFor=size_t(-1);
	}
	if (!mesh || BotConfig::Get().trafficRetry!=1 || BotConfig::Get().unstick!=1) m_trafficRetry = {};
    NavQueryBounds swimBounds;
    if (mesh && BotConfig::Get().unstick==1 && BotConfig::Get().subExit==1 &&
        m_blackboard.swimming && m_state==State::SEARCHING_ENEMY && !m_combat.Target() &&
        !m_subSwim && !m_link.Active() &&
        (goal-feet).GetLengthSquared2D()>144.f && WaterStartBounds(m_blackboard, feet.z, swimBounds))
    {
        const float p[3]={feet.x,feet.y,feet.z}, g[3]={goal.x,goal.y,goal.z};
        CPlayer* swimmer=nullptr;
        int rejected=0;
        const auto detour=m_travel.Swim(*mesh,m_now,p,g,swimBounds,[&](const float* end) {
            if (!swimmer) swimmer=CPlayer::FromIActor(g_pGame->GetIGameFramework()->GetIActorSystem()->GetActor(m_actorId));
            if (swimmer && m_blackboard.waterMovement && m_locomotion.ClearSwimLeg(*swimmer,end)) return true;
            ++rejected;
            return false;
        });
        if (detour.attempted)
        {
            const bool found=detour.found;
            if (found) m_nextRepath=0;
            const float* via=detour.point;
            WB_LOG(1,"[WarsBots] #%d SWIM DETOUR actor=%u found=%d pos=(%.1f,%.1f,%.1f) leg=%.1f via=(%.1f,%.1f,%.1f) rejected=%d",m_number,m_actorId,int(found),feet.x,feet.y,feet.z,
                via ? std::hypot(via[0]-feet.x,via[1]-feet.y) : 0.f,via?via[0]:0.f,via?via[1]:0.f,via?via[2]:0.f,rejected);
        }
        if (detour.point)
        {
            m_meshPathActive=false;
            const float* w=detour.point;
            return Vec3(w[0],w[1],w[2]);
        }
    }
    else m_travel.CancelSwim();
	if (!nav.Ready() && !mesh) return goal; // fallback: straight line + local avoidance
	// Failed paths also respect the two-second retry deadline. An empty failed path is
	// a cached result, not a reason to repeat A* at the 0.75-second global throttle.
	if (m_link.Active()) return Vec3(m_linkNow.b[0], m_linkNow.b[1], m_linkNow.b[2]); // C-036: the link executor owns movement
	if (((goal - m_pathGoal).GetLengthSquared() > 16.0f || m_now >= m_nextRepath) && m_now >= m_minRepath)
	{
		m_minRepath = m_now + 0.75f;
		BotNav::PathTrace trace;
		bool found = false;
		m_meshPathActive = false;
		m_pathClearance=false; m_clearanceRawPath.clear();
		// SPEC-006a (Codex b2a0a02 p. 5): the sparse-graph fallback resets trace, so keep the Detour cause separately.
		const char* detourReason = "none";   // no navmesh on this level
		const char* fallbackReason = "not_run";
		if (mesh)
		{
			std::vector<float> xyz; const char* why = "navmesh";
			const float a[3] = {feet.x, feet.y, feet.z}, b[3] = {goal.x, goal.y, goal.z};
			// DS-089: a native swimmer floats 1.2-2.3 m below the water surface; use the plane-sized bounded water start
			// box only while the native water movement is active. The core accepts only the baked water polygon and
			// fails closed on a missing/non-water ref (no dry/seabed/stacked fallback).
			NavQueryBounds water;
			const bool waterStart = WaterStartBounds(m_blackboard, feet.z, water); // DS-089: sized from the native plane
			// SPEC-004 (wb_bot_unstick): climb/memory/trodden/noise cost and this bot's blocks for this one query.
			NavCostContext cost;
			const bool layered = BotConfig::Get().unstick == 1;
			const bool allowRetry = layered && BotConfig::Get().trafficRetry==1;
			if (!allowRetry) m_trafficRetry = {};
			const bool retry = allowRetry && m_trafficRetry.Consume(m_now,mesh->TopologyVersion(),waterStart,
				(goal-m_pathGoal).GetLengthSquared(),(feet-m_pathStart).GetLengthSquared(),
				!m_path.empty() && m_nextRepath>0.f);
			const bool avoid = LadderAvoidActive();   // SPEC-009: this bot's failed ladder/jump link costs x50 for 30 s
			if (layered)
			{
				cost.botSeed = unsigned(m_number) * 2654435761u; cost.trodden = retry ? nullptr : CurrentTrodden(); cost.now = gEnv->pTimer->GetCurrTime(); cost.blockNow = m_now;
				cost.memoryClock = UnstickClock(cost.now);
				cost.blocks = m_unstickBlocks.empty() ? nullptr : m_unstickBlocks.data(); cost.blockCount = int(m_unstickBlocks.size());
				if (m_now < m_unstickPointsUntil && !m_unstickPoints.empty()) { cost.points = m_unstickPoints.data(); cost.pointCount = int(m_unstickPoints.size()); }
			}
			else if (avoid) { cost.climb = false; cost.noise = 0.f; }   // only the avoided link, no SPEC-004 costs
			if (avoid)
			{
				const float t = gEnv->pTimer->GetCurrTime();
				cost.avoidLinks[0] = t < m_ladderAvoidUntil ? m_ladderAvoidRef : 0;
				cost.avoidLinks[1] = t < m_jumpAvoidUntil ? m_jumpAvoidRef : 0;
				cost.avoidMult = kLadderAvoidCost;
			}
			// A PS exit that led back to the same shallows is local to this order.
			// Preserve any ally costs and keep the borrowed storage alive for this query.
			const NavCostPoint* shore = layered && squadTarget && BotConfig::Get().subExit==1
				? m_travel.ShoreCost(m_now,squadTarget,a) : nullptr;
			const NavCostPoint* slope = layered && squadTarget ? m_travel.ReturnCost(squadTarget,m_now) : nullptr;
			std::vector<NavCostPoint> combined;
			if (shore || slope)
			{
				combined.reserve(cost.pointCount+2);
				if (cost.pointCount) combined.assign(cost.points,cost.points+cost.pointCount);
				if (shore) combined.push_back(*shore);
				if (slope) combined.push_back(*slope);
				cost.points=combined.data();
				cost.pointCount=int(combined.size());
			}
			if (layered || avoid) mesh->SetCostContext(&cost);
			const bool tracing=BotConfig::Get().pathTrace==1;
			int nodes=0;
			const auto before=tracing ? PathThreadSample::Read() : PathThreadSample{};
			const auto queryStart = std::chrono::steady_clock::now();
			const bool clearance=BotConfig::Get().cornerClearance==1 && BotConfig::Get().corners==1 && !waterStart && !m_subSwim;
			bool dryRoute=false;
			found = mesh->FindPathLinks(a, b, xyz, m_pathLinks, &why, waterStart ? &water : nullptr, tracing ? &nodes : nullptr, clearance ? &dryRoute : nullptr);
			if (found && clearance && dryRoute)
			{
				for (size_t i=0;i+2<xyz.size();i+=3) m_clearanceRawPath.push_back(Vec3(xyz[i],xyz[i+1],xyz[i+2]));
				m_pathClearance=mesh->ClearPathCorners(a,xyz,m_pathLinks,true)>=0;
				if (!m_pathClearance) m_clearanceRawPath.clear();
			}
			const float queryMs=std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - queryStart).count();
			const auto after=tracing ? PathThreadSample::Read() : PathThreadSample{};
			PathQueryTimed(queryMs, gEnv->pTimer->GetCurrTime());   // D-042 gate: measured with the layer ON and OFF alike
			if (layered || avoid) mesh->SetCostContext(nullptr);
			if (found && retry) m_trafficRetry.Succeeded(m_now);
			if (!found && allowRetry && !retry && !std::strcmp(why,"search_exhausted"))
				m_trafficRetry.Arm(m_now,mesh->TopologyVersion(),waterStart);
			if (tracing)
				WB_LOG(2, "[WarsBots] #%d PATHQUERY actor=%u ps=%d start=(%.2f,%.2f,%.2f) goal=(%.2f,%.2f,%.2f) trigger=%s result=%s nodes=%d ms=%.4f water=%d layered=%d avoid=%d blocks=%d points=%d trafficRetry=%d shoreRetry=%d slopeRetry=%d threadMs=%.4f cycles=%lld",
					m_number,m_actorId,m_psTarget,feet.x,feet.y,feet.z,goal.x,goal.y,goal.z,
					(goal-m_pathGoal).GetLengthSquared()>16.f?"goal":m_nextRepath<=0.f?"reset":m_path.empty()?"retry":"refresh",
					found?"ok":why,nodes,queryMs,int(waterStart),int(layered),int(avoid),cost.blockCount,cost.pointCount,int(retry),int(shore!=nullptr),int(slope!=nullptr),
					after.MsSince(before),after.CyclesSince(before));
			if (!found) m_pathLinks.clear();
			m_meshPathActive = found;
			m_path.clear();
			for (size_t i = 0; i + 2 < xyz.size(); i += 3) m_path.push_back(Vec3(xyz[i], xyz[i + 1], xyz[i + 2]));
			trace.reason = why;
			detourReason = why;
		}
		if (!found) m_pathLinks.clear();
		if (!found && nav.Ready()) { found = nav.FindPath(feet, goal, m_path, &trace); fallbackReason = trace.reason; }
		m_pathIndex = 0; m_cornerFor = size_t(-1); m_pathStart = feet;
		m_pathGoal = goal;
		m_nextRepath = m_now + (found ? 5.0f : 2.0f);
		if (found && m_subSwim)
		{   // SPEC-006a p. 4: physical success - the path start projects on the mesh again (no timer, no SetPos)
			WB_LOG(1, "[WarsBots] #%d SUB SWIM done t=%.1f pos=(%.1f,%.1f,%.1f) actor=%u.", m_number, m_now - m_subSwimSince, feet.x, feet.y, feet.z, m_actorId);
			m_subSwim = false; m_subSwimDown = false;
		}
		if (!found && mesh && BotConfig::Get().subExit == 1 && !m_subSwim && m_now >= m_subSwimCooldown && m_blackboard.swimming &&
			!std::strncmp(detourReason, "start_", 6))
		{
			const float p[3] = {feet.x, feet.y, feet.z}; float w[3];
			if (mesh->SolidAbove(p) && mesh->NearestOpenWater(p, 40.f, w))
			{   // under a deck/hull in water: swim out to the nearest open water (D-058); target from the baked mesh
				m_subSwim = true; m_subSwimDown = true; m_subSwimSince = m_now; m_subSwimTarget = Vec3(w[0], w[1], w[2]);
				WB_LOG(1, "[WarsBots] #%d SUB SWIM start pos=(%.1f,%.1f,%.1f) target=(%.1f,%.1f,%.1f) reason=%s actor=%u.", m_number,
					feet.x, feet.y, feet.z, w[0], w[1], w[2], detourReason, m_actorId);
			}
		}
		if (!found)
		{
			m_path.clear();
			WB_LOG(2, "[WarsBots] #%d NAV fallback start=(%.2f,%.2f,%.2f) goal=(%.2f,%.2f,%.2f) retry=2.0. actor=%u reason=%s from=%d to=%d expanded=%d detour_reason=%s fallback_reason=%s",
				m_number, feet.x, feet.y, feet.z, goal.x, goal.y, goal.z,
                m_actorId,trace.reason,trace.from,trace.to,trace.expanded,detourReason,fallbackReason);
		}
	}
	if (m_path.empty() && m_subSwim) { m_meshPathActive = false; return SubSwimStep(feet); }   // SPEC-006a p. 4
	if (m_path.empty()) { m_meshPathActive = false; return goal; } // Sparse graph can miss a physically reachable item.
	m_intent.meshPath = m_meshPathActive; // stairs on the corner path are walkable (BotMovement knee ray off)
	// C-074: BotMovement::Move stops 0.8 m short of its destination; corners v2 passes a corner only within 0.35 m, so
	// the bot stood 0.8 m short of every aim point (c074 stalls 343 -> 1704 s). Corner following owns arrival.
	m_intent.arrive = 0.8f;
	if (mesh && m_meshPathActive && BotConfig::Get().corners == 1) { m_intent.arrive = 0.2f; return SteerCorners(*mesh, feet); }
	// Advance past reached waypoints; skip ahead when the next-but-one is directly reachable.
	while (m_pathIndex + 1 < m_path.size())
	{
		const Vec3& p = m_path[m_pathIndex];
		if (m_meshPathActive && LinkAtCorner(m_pathIndex)) break; // a link take-off is passed only by the executor
		if ((p - feet).GetLengthSquared2D() < 2.25f && fabs_tpl(p.z - feet.z) < 2.0f) ++m_pathIndex;
		else break;
	}
	return m_path[m_pathIndex];
}

// wb_bot_corners v2 (BotCorners.h): aim at each corner moved 0.15 m to the outside of the turn, pass it only when
// reached or crossed, and ask for no sprint before sharp turns.
Vec3 BotBrain::SteerCorners(NavMeshCore& mesh, const Vec3& feet)
{
	for (;;)
	{
		if (m_pathIndex + 1 >= m_path.size() || LinkAtCorner(m_pathIndex)) break; // final goal / link take-off: exact
		const Vec3& c = m_path[m_pathIndex];
		const Vec3& n = m_path[m_pathIndex + 1];
		if (m_cornerFor != m_pathIndex)
		{
			const Vec3& a = m_pathIndex ? m_path[m_pathIndex - 1] : m_pathStart;
			const float pa[2] = {a.x, a.y}, pc[2] = {c.x, c.y}, pn[2] = {n.x, n.y};
			m_cornerFor = m_pathIndex;
			if (m_pathClearance)
			{ m_cornerPlan.x=c.x; m_cornerPlan.y=c.y; m_cornerPlan.moved=false; m_cornerPlan.turnDeg=CornerTurnAngle(pa,pc,pn); }
			else m_cornerPlan=OffsetCorner(pa,pc,pn);
			if (!m_pathClearance && m_cornerPlan.moved)
			{
				// keep the moved point on the mesh (it moves away from the obstacle, so normally it is)
				const float q[3] = {m_cornerPlan.x, m_cornerPlan.y, c.z}; float s[3];
				if (!mesh.Project(q, s, 0.2f, 0.6f, 0.6f) || (s[0] - q[0]) * (s[0] - q[0]) + (s[1] - q[1]) * (s[1] - q[1]) > 0.0025f)
				{ m_cornerPlan.x = c.x; m_cornerPlan.y = c.y; m_cornerPlan.moved = false; }
			}
		}
		if (fabs_tpl(c.z - feet.z) >= 2.0f) break;
		const float pf[2] = {feet.x, feet.y}, pc[2] = {c.x, c.y}, pn[2] = {n.x, n.y};
		bool byPlane = false;
		if (!CornerReached(pf, pc, pn, m_cornerPlan, 0.35f, 0.05f, &byPlane)) break;
		if (byPlane || m_pathClearance)
		{
			const float a3[3] = {feet.x, feet.y, feet.z}, b3[3] = {n.x, n.y, n.z};
			// DS-089: a swimmer's raw feet are below the water poly, so the ray start is snapped with the same bounded
			// water box; without it RayClear failed on every water corner (0/1085) and blocked corner advancement.
			NavQueryBounds water;
			const bool waterStart = WaterStartBounds(m_blackboard, feet.z, water);
			if (!mesh.RayClear(a3, b3, waterStart ? &water : nullptr)) break; // crossed the line but the next leg is not in straight reach yet
		}
		++m_pathIndex;
	}
	const Vec3& c = m_path[m_pathIndex];
	if (const NavPathLink* l = LinkAtCorner(m_pathIndex))
	{
		if (l->kind == NavLinkLadder && (c - feet).GetLength2D() < 4.0f) m_cornerSlow = true;
		return c;
	}
	if (m_pathIndex + 1 >= m_path.size() || m_cornerFor != m_pathIndex) return c;
	// A sharp turn is often split into two close corners (Steelmill stair mouth: 42 + 48 deg): count both.
	CornerPlan turn = m_cornerPlan;
	if (m_pathIndex + 2 < m_path.size() && (m_path[m_pathIndex + 1] - c).GetLength2D() < 1.5f)
	{
		const Vec3& n = m_path[m_pathIndex + 1]; const Vec3& nn = m_path[m_pathIndex + 2];
		const float pc[2] = {c.x, c.y}, pn[2] = {n.x, n.y}, pnn[2] = {nn.x, nn.y};
		turn.turnDeg += m_pathClearance ? CornerTurnAngle(pc,pn,pnn) : OffsetCorner(pc, pn, pnn).turnDeg;
	}
	m_cornerSlow = CornerSlow(turn, (c - feet).GetLength2D());
	return Vec3(m_cornerPlan.x, m_cornerPlan.y, c.z);
}

static_assert(__LINE__ < 3000, "Brain telemetry range exhausted");
}
