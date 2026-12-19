#include "PortIncludes.h"
#define WB_BRAIN_BASE 12000
#include "BotBrainInternal.h"

namespace WarsBots
{
void BotBrain::UpdateRoam(BotInstance& bot,CPlayer& actor,float decisionTime)
{
		// DS-034: SEARCHING_ENEMY used to be set here and MOVING_TO_WEAPON by UpdateUpgrade below in the same tick
		// (13,004 + 12,999 flips in playtest 3), and every Change() restarted m_stateTime (reaction, stuck checks).
		// The state is written once, after deciding whether this tick delegates to the weapon goal.
		const bool commit = BotConfig::Get().stateCommit == 1;
		if (!commit) Change(State::SEARCHING_ENEMY);
		m_blackboard.enemy=0; m_blackboard.visible=false; m_blackboard.distance=0;
		const Vec3 feet = actor.GetEntity()->GetWorldPos();
		if (UpdateVantage(actor,feet,decisionTime)) { Change(State::SEARCHING_ENEMY); return; } // owner 25.10: snipers hold roofs
		if (BotConfig::Get().tactics==1 && m_now<m_lootUntil && !m_upgradeTarget)
		{
			// fragmovies: take the dead enemy's gun/ammo before moving on
			const EntityId drop=BotWeapons::FindDrop(actor,m_lootPos,6.0f);
			m_lootUntil=0;
			// Shore 03.11: up to 4 shooters of one victim went for the same drop; the first one claims it
			if (drop && ClaimUpgrade(drop))
			{
				SetUpgradeTarget(drop); // DS-097: the budget starts in UpdateUpgrade when the bot actually walks to it
				WB_LOG(2,"[WarsBots] #%d LOOT item=%u at (%.1f,%.1f,%.1f) actor=%u.",m_number,drop,m_lootPos.x,m_lootPos.y,m_lootPos.z,actor.GetEntityId());
			}
		}
		if (BotConfig::Get().tactics==1 && m_upgradeTarget && UpdateUpgrade(bot,actor,nullptr,decisionTime,false,true)) return;
		if (commit) Change(State::SEARCHING_ENEMY);
		// DS-048 #3: PS-1 capture goal; roam only runs with no visible enemy, so combat still wins.
		// C-139 (owner: first money goes to a weapon at once; C-137: 0 buys because nobody died): also buy alive,
		// every 2 s for the first 20 s of a life; stock WarsBotsBuy refuses outside a buy zone.
		if (BotConfig::Get().psBuy==1 && !m_psBought && m_now>=m_nextAliveBuy && g_pGame && g_pGame->GetGameRules() &&
			BotMatch::Mode(*g_pGame->GetGameRules()).Policy().reviveBuy && m_now-m_lifeStartedAt<20.f)
		{ m_nextAliveBuy=m_now+2.f; if (PSTryBuy(bot,actor)) m_psBought=true; }
		// DS-067d: doors before capture (a closed spawn door starved the scan), capture before vehicles (unchanged).
		if (BotConfig::Get().psDoors==1 && UpdatePSDoors(bot,actor,decisionTime)) return;
		// DS-067f: a bot already in a vehicle must leave through the vehicle path before a capture goal runs from the
		// driver seat; the opportunistic enter search still runs after capture, so only the exit branch preempts.
		if (BotConfig::Get().psVehicles==1 && actor.GetLinkedVehicle() && UpdatePSInteract(bot,actor,decisionTime)) return;
		if (BotConfig::Get().psCapture==1 && g_pGame && g_pGame->GetGameRules() && BotMatch::Mode(*g_pGame->GetGameRules()).Policy().captureGoals && UpdatePSCapture(bot,actor,decisionTime)) return;
		if (BotConfig::Get().psVehicles==1 && UpdatePSInteract(bot,actor,decisionTime)) return;
		// C-037 hearing: a gunshot 6..50 m away that nobody can see is worth a look - roam toward it for a while.
		Vec3 heard;
		if (BotConfig::Get().botPerception==1 && m_vantage.Phase()!=VantagePhase::Travel && m_combat.Heard(m_now,4.0f,heard) &&
			(heard-feet).GetLengthSquared2D()>36.0f && (heard-feet).GetLengthSquared2D()<2500.0f &&
			(heard-m_patrolGoal).GetLengthSquared2D()>25.0f)
		{
			NavMeshCore* mesh = CurrentNavMesh();
			const float from[3] = {feet.x, feet.y, feet.z}, to[3] = {heard.x, heard.y, heard.z};
			float snap[3];
			NavQueryBounds water;
			const bool waterStart = WaterStartBounds(m_blackboard, feet.z, water);
			const NavQueryBounds* startBounds = waterStart ? &water : nullptr;
			const bool projected = !mesh || (startBounds
				? mesh->Project(from, snap, startBounds->side, startBounds->up, startBounds->down, true)
				: mesh->Project(from, snap));
			if (!mesh || !projected || mesh->Reachable(from, to, 2.6f, startBounds))
			{
				m_patrolGoal = heard; m_patrolUntil = m_now + 8.0f; m_detour = false;
				WB_LOG(2, "[WarsBots] #%d HEARD gunshot at (%.1f,%.1f,%.1f), investigating.", m_number, heard.x, heard.y, heard.z);
			}
		}
		if (m_vantage.Phase() != VantagePhase::Travel &&
			(m_now >= m_patrolUntil || (m_patrolGoal-feet).GetLengthSquared2D() < 4.0f))
		{
			// Roam between the map's IA spawn points (public map knowledge, like a human's),
			// in a per-bot order. After a blocked leg, one short local detour leg; SafeStep gates every move.
			CGameRules* rules = g_pGame->GetGameRules();
			const int count = rules ? rules->GetSpawnLocationCount() : 0;
			++m_patrolStep;
			IEntity* waypoint = nullptr;
			// Every other leg, go where experience on this map says fights happen.
			Vec3 hotspot(0,0,0);
			bool picked = false;
			const bool safe = m_profile.style == BotStyle::Marksman || m_profile.style == BotStyle::Defender;
			NavMeshCore* mesh = CurrentNavMesh();
			const float from[3] = {feet.x, feet.y, feet.z};
			float snap[3];
			// DS-087: project the swimming start with the bounded water box; dry floors keep the default box.
			NavQueryBounds water;
			const bool waterStart = WaterStartBounds(m_blackboard, feet.z, water);
			const NavQueryBounds* startBounds = waterStart ? &water : nullptr;
			const bool projected = !mesh || (startBounds
				? mesh->Project(from, snap, startBounds->side, startBounds->up, startBounds->down, true)
				: mesh->Project(from, snap));
			if (mesh && !projected) mesh = nullptr; // off the mesh: keep the old goal choice
			auto reachable = [&](const Vec3& p) { const float q[3] = {p.x, p.y, p.z}; return !mesh || mesh->Reachable(from, q, 2.6f, startBounds); };
			if (!m_detour && (m_patrolStep & 1) && g_pGame->GetBotManager().Nav().PickHotspot(m_rng + m_patrolStep, safe, hotspot, &feet, actor.GetEntityId()) &&
				(hotspot - feet).GetLengthSquared2D() > 64.0f && reachable(hotspot))
			{ m_patrolGoal = hotspot; m_patrolUntil = m_now + 30.0f; picked = true; }
			else if (count && !m_detour)
				for (int tries = 0; tries < count && !waypoint; ++tries, ++m_patrolStep)
				{
					IEntity* spawn = gEnv->pEntitySystem->GetEntity(rules->GetSpawnLocation(int((m_patrolStep * 7u + unsigned(m_number) * 3u) % unsigned(count))));
					if (spawn && (spawn->GetWorldPos() - feet).GetLengthSquared2D() > 64.0f && reachable(spawn->GetWorldPos())) waypoint = spawn;
				}
			if (picked) {}
			else if (waypoint)
			{
				m_patrolGoal = waypoint->GetWorldPos();
				m_patrolUntil = m_now + 30.0f;
			}
			else
			{
				const float angle = (m_patrolStep * 2.399963f) + m_phase;
				const Vec3 local = feet + Vec3(cosf(angle),sinf(angle),0) * (6.0f + (m_patrolStep%3)*2.0f);
				// DS-082 B1: the local fallback is not a path request. Walk only the reachable fraction of the leg
				// (C145 US t173..179 steered through the hull and logged NAV fallback/stuck); without a mesh keep the
				// old full-leg goal.
				float fraction = 1.0f;
				// DS-092: the local water leg is sampled and committed at the gated native water plane. The path goal is
				// projected with the dry box (up 1.0), so a goal at the swimmer's feet z is unreachable even in open
				// water; dry callers keep feet.z exactly (waterStart is false).
				const float goalZ = RoamGoalZ(mesh && waterStart, feet.z, m_blackboard.waterZ);
				if (mesh)
				{
					bool sampled[4];
					for (int i = 0; i < 4; ++i)
					{
						Vec3 p = feet + (local - feet) * (1.0f - 0.25f * float(i));
						p.z = goalZ;
						sampled[i] = reachable(p);
					}
					fraction = RoamFallbackFraction(true, sampled);
				}
				if (fraction > 0.f)
				{
					Vec3 goal = feet + (local - feet) * fraction;
					goal.z = goalZ;
					m_patrolGoal = goal;
				}
				else m_patrolGoal = feet;   // fraction 0: hold this leg at the feet, as before
				m_patrolUntil = m_now + 4.0f;
			}
			m_detour = false;
		}
		{ const Vec3 step=Steer(feet,m_patrolGoal); WBI_MOVETO(step,step+Vec3(0,0,1.3f)); }
		TravelGait((m_patrolGoal-feet).GetLength());
		ExecuteIntent(actor,decisionTime);
		if (bot.GetActor()!=&actor) return;
		if (m_blackboard.blocked && m_now - m_blockedSince > 1.5f && m_blockedSince > 0)
		{
			g_pGame->GetBotManager().Nav().ReportStuck(feet,actor.GetEntityId()); // learned: route around this spot next time
			m_detour=true; m_patrolUntil=m_now; m_blockedSince=0; m_nextRepath=0;
		}
		else if (m_blackboard.blocked && m_blockedSince <= 0) m_blockedSince=m_now;
		else if (!m_blackboard.blocked) m_blockedSince=0;

		return;

}

// owner 25.10 (wb_bot_vantage): a Marksman/Defender holding a DSG1/Gauss takes a baked sniper spot (BotVantage.h),
// holds it looking along its best view and rotates. Returns true when this tick was handled (holding).
bool BotBrain::UpdateVantage(CPlayer& actor,const Vec3& feet,float decisionTime)
{
	VantageMap* map=CurrentVantage();
	// C-104 (C-100 probes, C-098 "no sniper ever held"): vantage below starts only with a DSG1/Gauss CURRENT, but every
	// pickup and fight re-selected the SCAR/FY71 at 20 m -> deadlock. Idle sniper-minded bots re-judge at 60 m.
	// DS-026: Defenders (camper 0.6) hold too; own timer so a fight right after it re-selects at once.
	if (BotConfig::Get().weaponRank==1 && BotConfig::Get().vantage==1 && m_traits.camper>=0.5f && m_now>=m_nextIdleSelect)
	{ m_nextIdleSelect=m_now+2.0f; BotWeapons::SelectForRange(actor,WarsBots::IdleHoldRange(true)); }
	IItem* held=actor.GetCurrentItem();
	const char* cls=held ? held->GetEntity()->GetClass()->GetName() : "";
	// wb_bot_high_ground: Veteran/Elite sometimes take the height with any rifle (owner fights from roofs)
	if (map && BotConfig::Get().highGround==1 && m_profile.skill>=BotSkill::Veteran && m_now>=m_nextHighRoll && m_now>=m_highUntil)
	{
		m_nextHighRoll=m_now+20.0f;
		if (Rand01()<(m_profile.skill==BotSkill::Elite?0.45f:0.25f))
		{ m_highUntil=m_now+70.0f; m_highHolding=false; WB_LOG(2,"[WarsBots] #%d HIGH GROUND start actor=%u.",m_number,actor.GetEntityId()); }
	}
	const bool high=map && BotConfig::Get().highGround==1 && m_now<m_highUntil;
	const bool sniper=high || (map && m_traits.camper>=0.5f &&   // T-8: Marksman ~0.9, Defender ~0.6
		(!strcmp(cls,"DSG1") || !strcmp(cls,"GaussRifle")));
	if (!sniper) { if (m_vantage.Phase()!=VantagePhase::None) m_vantage.Reset(map,m_number); return false; }
	if (m_now<m_blackboard.damagedUntil) m_vantage.OnHit(m_now);
	NavMeshCore* mesh=CurrentNavMesh();
	const float from[3]={feet.x,feet.y,feet.z};
	float snap[3];
	const bool onMesh=mesh && mesh->Project(from,snap);
	const VantageOutput o=m_vantage.Update(*map,m_number,m_now,feet.x,feet.y,feet.z,m_rng+unsigned(m_life),
		[&](const VSpot& s){ const float q[3]={s.x,s.y,s.z}; return !onMesh || mesh->Reachable(from,q); });
	if (o.relocated) WB_LOG(2,"[WarsBots] #%d VANTAGE relocate actor=%u.",m_number,actor.GetEntityId());
	// DS-041: the owner holds a high spot 8-15 s (median 10.8), not a sniper's 25-45 s
	if (high && o.phase==VantagePhase::Hold && !m_highHolding)
	{ m_highHolding=true; m_highUntil=std::min(m_highUntil,m_now+8.0f+7.0f*Rand01()); }
	if (o.phase==VantagePhase::None) return false;
	if (o.phase==VantagePhase::Travel)
	{
		if ((m_patrolGoal-Vec3(o.x,o.y,o.z)).GetLengthSquared()>1.0f)
			WB_LOG(2,"[WarsBots] #%d VANTAGE travel to (%.1f,%.1f,%.1f) actor=%u.",m_number,o.x,o.y,o.z,actor.GetEntityId());
		m_patrolGoal=Vec3(o.x,o.y,o.z); m_patrolUntil=m_now+5.0f; m_detour=false;
		return false;   // the normal roam path walks there
	}
	// hold: stand on the spot and watch the best view direction (the look policy sees no path -> keeps this view)
	const Vec3 eye=feet+Vec3(0,0,1.6f);
	const float yaw=DEG2RAD(o.lookYaw);
	if (o.move) { const Vec3 step=Steer(feet,Vec3(o.x,o.y,o.z)); WBI_MOVETO(step,eye+Vec3(sinf(yaw),cosf(yaw),0)*30.0f); WBI(gait,BotGait::Walk); }
	else { WBI(move,false); WBI(aim,eye+Vec3(sinf(yaw),cosf(yaw),-0.05f)*30.0f); if (m_traits.prone>0.5f) m_intent.stance=STANCE_PRONE; }
	ExecuteIntent(actor,decisionTime);
	return true;
}

static_assert(__LINE__ < 3000, "Brain telemetry range exhausted");
}
