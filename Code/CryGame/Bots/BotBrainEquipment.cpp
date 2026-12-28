#include "PortIncludes.h"
#define WB_BRAIN_BASE 9000
#include "BotBrainInternal.h"

namespace WarsBots
{
namespace
{
// Shared by every bot on this server (main thread only), keyed by bot number.
BotLootClaims& LootClaims() { static BotLootClaims claims; return claims; }
}

bool BotBrain::IsBadItem(EntityId id) const
{
	for (const BadItem& b : m_badItems) if (b.id == id && m_now < b.until) return true;
	return false;
}

void BotBrain::MarkBadItem(EntityId id)
{
	BadItem* slot = &m_badItems[0];
	for (BadItem& b : m_badItems) if (b.until < slot->until) slot = &b;
	slot->id = id; slot->until = m_now + 90.0f;
}

bool BotBrain::UpdateTest(CPlayer& actor,float decisionTime)
{
	if (m_now<m_testUntil)
	{
		if (m_testGait>=0) { WBI_MOVETO(m_testGoal,m_testStrafe ? m_testLook : m_testGoal+Vec3(0,0,1.4f)); WBI(gait,static_cast<BotGait>(m_testGait)); m_intent.strafe=m_testStrafe!=0; }
		WBI(jump,m_now>=m_testJumpAt?m_testJump:BotJump::None);
		if (m_testJump!=BotJump::None) WBI(suitMode,m_testJump==BotJump::Strength?NANOMODE_STRENGTH:NANOMODE_DEFENSE);
		else if (m_testGait==int(BotGait::Sprint)) WBI(suitMode,NANOMODE_SPEED);
		if (m_now>=m_testJumpAt) m_testJump=BotJump::None; // Consume the command once, including a refused attempt.
		ExecuteIntent(actor,decisionTime); return true;
	}
	m_testGait=-1;

    return false;
}

bool BotBrain::UpdateWeaponSeek(CPlayer& actor,float decisionTime,bool socomQA)
{
    if (socomQA && (!actor.GetCurrentItem() ||
        strcmp(actor.GetCurrentItem()->GetEntity()->GetClass()->GetName(),"SOCOM") ||
        !BotWeapons::Current(actor) || !BotWeapons::HasAmmunition(actor,*BotWeapons::Current(actor)))) {
        m_combat.StopFire();WBI(move,false);ExecuteIntent(actor,decisionTime);return true;
    }
	if (!BotWeapons::SelectAvailable(actor))
	{
		m_combat.StopFire();
		if (m_now >= m_nextSearch && !m_weaponTarget)
		{
			Change(State::SEEKING_WEAPON);
			// R4: each new bounded map search owns its budget, independent of life age.
			m_weaponSearchStarted = m_now;
			m_weaponTarget = BotWeapons::FindNearby(actor, 30.0f, m_previousWeaponClass, m_life, false, nullptr, 0, 20.f, BotConfig::Get().firstPrimary==1);
			m_nextSearch = m_now + 2.0f;
		}
		if (m_weaponTarget && !BotWeapons::AvailableForPickup(actor, m_weaponTarget))
		{
			WB_LOG(2, "[WarsBots] #%d weapon goal cancelled item=%u reason=unavailable.", m_number, m_weaponTarget);
			m_weaponTarget = 0;
		}
		IEntity* item = gEnv->pEntitySystem->GetEntity(m_weaponTarget);
		if (item && m_now - m_weaponSearchStarted < 6.0f)
		{
			Change(State::MOVING_TO_WEAPON);
			if ((item->GetWorldPos() - actor.GetEntity()->GetWorldPos()).GetLengthSquared2D() <= 4.0f && fabs_tpl(item->GetWorldPos().z - actor.GetEntity()->GetWorldPos().z) <= 2.2f)
			{
				WBI(move,false);
				if (BotWeapons::PickUp(actor, m_weaponTarget, PickupRange())) { m_previousWeaponClass = actor.GetCurrentItem()->GetEntity()->GetClass(); m_weaponTarget = 0; SetUpgradeTarget(0); Change(State::SEARCHING_ENEMY); }
				else m_weaponTarget = 0;
			}
			else { const Vec3 step=Steer(actor.GetEntity()->GetWorldPos(),item->GetWorldPos()); WBI_MOVETO(step,step+Vec3(0,0,1.2f)); TravelGait((item->GetWorldPos()-actor.GetEntity()->GetWorldPos()).GetLength()); }
		}
		else if (!m_fallbackGiven && (!item || m_now - m_weaponSearchStarted >= 6.0f))
		{
			WBI(move,false);
			m_fallbackGiven = true; // At most one test supply per life, never per frame.
			if (BotWeapons::GiveTestSCAR(actor)) { SetUpgradeTarget(0); Change(State::SEARCHING_ENEMY); }
		}
		else { m_weaponTarget = 0; WBI(move,false); Change(State::SEEKING_WEAPON); }
		ExecuteIntent(actor,decisionTime);
		return true;
	}


	// A usable weapon (including an external rearm) ends the previous pickup search.
	m_weaponTarget = 0;
    return false;
}

float BotBrain::PickupRange() const
{ return WarsBots::IdleHoldRange(BotConfig::Get().vantage==1 && m_traits.camper>=0.7f); }

EntityId BotBrain::UpgradeCandidate(CPlayer& actor,bool anyHeld,bool pathCost,bool sniperOnly)
{
	(void)anyHeld; // with wb_bot_weapon_rank FindNearby keeps only real upgrades over what is held
	EntityId skip[16]; int skipCount = 0;
	for (const BadItem& b : m_badItems) if (b.id && m_now < b.until) skip[skipCount++] = b.id;
	// wb_bot_tactics: an item another bot walks to is not a candidate - its second-best gun is (PR #17 review)
	if (BotConfig::Get().tactics==1)
	{
		unsigned held[8];
		const size_t n=LootClaims().HeldByOthers(unsigned(m_number),gEnv->pTimer->GetCurrTime(),held,8);
		for (size_t i=0;i<n;++i) skip[skipCount++]=held[i];
	}
	// owner 25.10 (wb_bot_vantage): Marksmen judge pickups at sniper range, so DSG1/Gauss become real upgrades
	const float typical=PickupRange();
	// c066: no bot ever reached DSG1 (22 m up) / Gauss (tower) within 45 m -> snipers look across the map
	return BotWeapons::FindNearby(actor, typical>30.0f ? 200.0f : 45.0f, nullptr, m_life, true, skip, skipCount, typical, pathCost, sniperOnly);
}

// DS-097: reset the goal and its clocks together, so a stale progress/budget stamp can never outlive its target.
void BotBrain::SetUpgradeTarget(EntityId id)
{
	if (m_upgradeTarget!=id)
		WB_LOG(2,"[WarsBots] #%d WEAPON GOAL previous=%u target=%u event=%s.",m_number,m_upgradeTarget,id,id?"acquire":"clear");
	if (m_upgradeTarget && !id) ReleaseClaims(); // given up, picked up or worthless: free it for the others now
	m_upgradeTarget = id;
	m_upgradeTracked = 0; m_upgradeBest = 1e9f; m_upgradeBestAt = 0; m_upgradePathSig = 0;
	m_upgradeSince = 0; // re-anchored on the first tick that actually pursues the goal
}

// Shore 03.11: up to 4 shooters of one victim went for the same drop. Game timer, not m_now: m_now is per bot.
bool BotBrain::ClaimUpgrade(EntityId id)
{
	if (BotConfig::Get().tactics!=1 || !id) return true;
	if (LootClaims().TryClaim(id,unsigned(m_number),gEnv->pTimer->GetCurrTime())) return true;
	WB_LOG(2,"[WarsBots] #%d LOOT skip item=%u reason=claimed.",m_number,id);
	return false;
}
// Unconditional: wb_bot_tactics may be switched off while a claim is held; releasing an empty registry changes nothing.
void BotBrain::ReleaseClaims() { LootClaims().Release(unsigned(m_number)); }
// Level boundary (BotManager::EndLevel): the game timer may not go back, so an old claim could block a reused item id.
void BotBrain::ClearAllClaims() { LootClaims().Clear(); }

// DS-097: the only place that creates a weapon goal (was BotBrain.cpp:788-792 unconditional + :1761-1762 in the arbiter).
// Active pursuit is held; unchosen candidates refresh on the same throttle. Empty scans are throttled too.
bool BotBrain::TryAcquireUpgradeGoal(CPlayer& actor)
{
	if (!WarsBots::MayAcquireWeaponGoal(m_upgradeTarget, m_now, m_nextUpgradeSearch,
		WarsBots::WeaponGoalPursues(m_upgradeSince))) return false;
	const bool sniperOnly = BotConfig::Get().sniperReach==1 && PickupRange()>30.0f && !BotWeapons::HoldsSniper(actor);
	const EntityId id = UpgradeCandidate(actor, false, BotConfig::Get().firstPrimary==1 || sniperOnly, sniperOnly);
	m_nextUpgradeSearch = m_now + 3.0f;
	if (!id) { SetUpgradeTarget(0); return false; }
	SetUpgradeTarget(id);
	return true;
}

bool BotBrain::UpdateUpgrade(BotInstance& bot,CPlayer& actor,IActor* enemy,float decisionTime,bool socomQA,bool force)
{
	// Holding only the spawn pistol and nobody in sight: go for a rifle like a player would.
	// DS-038: a sniper-minded marksman with a rifle must keep searching; the old gate stopped after the FY71 at 1.3 s.
	// force: the goal arbiter (C-032) already decided this tick is a weapon tick.
	const bool hasPrimary=BotWeapons::HasPrimary(actor);
	const bool sniperMind=PickupRange()>30.0f;
	if (!socomQA && WarsBots::ShouldSearchUpgrade(hasPrimary,BotConfig::Get().weaponRank==1,sniperMind,force,enemy && m_combat.Visible()))
	{
		const bool sniperOnly = BotConfig::Get().sniperReach==1 && sniperMind && !BotWeapons::HoldsSniper(actor);
		TryAcquireUpgradeGoal(actor);
		// DS-097: a goal is created once (3 s throttle, only when none is tracked) and the total budget starts on the
		// first tick that actually walks to it, so a mere candidate look cannot age it or restart the timeout.
		if (m_upgradeTarget && !WarsBots::WeaponGoalPursues(m_upgradeSince))
		{
			m_upgradeSince=m_now; m_upgradeTracked=m_upgradeTarget; m_upgradeBest=1e9f; m_upgradeBestAt=m_now; m_upgradePathSig=0;
			WB_LOG(2,"[WarsBots] #%d WEAPON GOAL target=%u event=pursue since=%.3f.",m_number,m_upgradeTarget,m_upgradeSince);
		}
		else if (m_upgradeTarget && m_upgradeTarget != m_upgradeTracked)
		{ m_upgradeTracked=m_upgradeTarget; m_upgradeBest=1e9f; m_upgradeBestAt=m_now; m_upgradePathSig=0; }
		// Unreachable (on a ledge, behind glass, taken): give up when the walk stops getting closer for 8 s (c067: a
		// flat 10 s dropped every DSG1/Gauss trip - 100+ m with stairs and jump links), at most 60 s, skip it for 90 s.
		if (IEntity* goal = m_upgradeTarget ? gEnv->pEntitySystem->GetEntity(m_upgradeTarget) : nullptr)
		{
			const Vec3 feet=actor.GetEntity()->GetWorldPos();
			float d=(goal->GetWorldPos()-feet).GetLength();
			// wb_bot_path_progress: progress = remaining navmesh path, not straight distance. DSG1 on Steelmill is reached
			// by stairs that first lead away from it: straight distance grew, and every marksman marked it "unreachable"
			// after 8 s (owner playtest 25.10: bot #3 x4; C-080: 7 times, 0 bots ever held a sniper rifle).
			if (BotConfig::Get().pathProgress==1 && m_meshPathActive && !m_path.empty() && (m_pathGoal-goal->GetWorldPos()).GetLength2D()<2.0f)
			{
				d=PathRemaining(m_path,m_pathIndex,feet);   // SPEC-004: shared helper (BotUnstick.h), same sum as before
				// DS-S1 #1: Steer repaths every 5 s; a longer new path must not age the old best into a false timeout.
				// New path -> restart progress from its own length (the 60 s cap still bounds endless repaths).
				ApplyPathSignature(m_upgradePathSig,m_upgradeBest,m_upgradeBestAt,PathSignature(m_path),d,m_now);
			}
			if (d < m_upgradeBest-1.0f) { m_upgradeBest=d; m_upgradeBestAt=m_now; }
		}
		// DS-048: while a jump link owns movement the bot cannot progress along the path; do not age the goal.
		if (BotConfig::Get().linkFailFast==1 && m_link.Active()) m_upgradeBestAt = m_now;
		const float progressTimeout = sniperOnly ? 20.0f : 8.0f;
		const float totalTimeout = sniperOnly ? 90.0f : 60.0f;
		if (m_upgradeTarget && WarsBots::WeaponGoalExpired(m_now, m_upgradeSince, m_upgradeBestAt, progressTimeout, totalTimeout))
		{
			WB_LOG(2, "[WarsBots] #%d weapon %u unreachable; skipping it.", m_number, m_upgradeTarget);
			MarkBadItem(m_upgradeTarget); SetUpgradeTarget(0);
		}
		// A selected item can disappear or gain an owner while we approach it.
		// Do not chase another player's gun until the ten-second timeout.
		if (m_upgradeTarget && !BotWeapons::AvailableForPickup(actor, m_upgradeTarget))
		{
			WB_LOG(2, "[WarsBots] #%d weapon goal cancelled item=%u reason=unavailable.", m_number, m_upgradeTarget);
			SetUpgradeTarget(0);
		}
		// claim on the walk, renewed every tick (10 s each), not on a mere candidate look; held by another bot -> drop it
		if (m_upgradeTarget && !ClaimUpgrade(m_upgradeTarget)) SetUpgradeTarget(0);
		IEntity* item = m_upgradeTarget ? gEnv->pEntitySystem->GetEntity(m_upgradeTarget) : nullptr;
		if (item)
		{
			Change(State::MOVING_TO_WEAPON);
			const Vec3 feet = actor.GetEntity()->GetWorldPos();
			const Vec3 delta = item->GetWorldPos() - feet;
			const float d = delta.GetLength();
			if (delta.GetLengthSquared2D() <= 4.0f && fabs_tpl(delta.z) <= 2.2f)
			{
				WBI(move,false);
				if (BotWeapons::PickUp(actor, m_upgradeTarget, PickupRange())) m_previousWeaponClass = actor.GetCurrentItem()->GetEntity()->GetClass();
				else MarkBadItem(m_upgradeTarget);
				SetUpgradeTarget(0);
			}
			else { const Vec3 step=Steer(feet,item->GetWorldPos()); WBI_MOVETO(step,step+Vec3(0,0,1.2f)); TravelGait(d); }
			ExecuteIntent(actor,decisionTime);
			if (bot.GetActor()!=&actor) return true;
			return true;
		}
	}

    return false;
}

static_assert(__LINE__ < 3000, "Brain telemetry range exhausted");
}
