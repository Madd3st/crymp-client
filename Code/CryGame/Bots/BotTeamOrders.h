// SPEC-005 (owner ok 07.11, D-054..D-057, D-059): shared rules of the Power Struggle team commander. The plan itself is
// PlanStickyOrders (BotStickyOrders.h). One commander per team hands
// every bot a task {target, role capture|hold, pair}. Pure logic, no engine types: the engine side (BotPSCapture.cpp)
// supplies targets with the navmesh path-length cache built at level load, the team's bots with their skill, and the
// events since the last plan. Tests/BotTeamOrdersTests.cpp (unit + property test N = 3..16).
#pragma once
#include <algorithm>
#include <cstddef>
#include <vector>

namespace WarsBots {

enum class PsKind { Energy = 0, Factory = 1, Prototype = 2, Bunker = 3, Spawn = 4 };

inline const char* PsKindName(PsKind k)
{
	switch (k)
	{
	case PsKind::Energy: return "energy";
	case PsKind::Factory: return "factory";
	case PsKind::Prototype: return "prototype";
	case PsKind::Bunker: return "bunker";
	default: return "spawn";
	}
}

struct TeamTarget
{
	int id = 0;
	PsKind kind = PsKind::Factory;
	int owner = 0;            // 0 neutral, else team id
	bool reachable = false;   // a navmesh path from the team base or from one of the team's own points (cache)
	float path = 1e9f;        // shortest cached path length to it, metres
	float quiet = 1e9f;       // D-059: seconds since an enemy was within 40 m of it (engine; capture counts as a contact)
};

struct TeamBot
{
	unsigned id = 0;          // actor entity id
	int skill = 1;            // BotSkill: 0 beginner .. 3 elite
	bool respawned = false;   // event: came back to life since the last plan
	bool alive = true;        // false: dead, waiting for the respawn. It stays a member of the plan (audit 14.11 p. 2)
	bool insideCapture = false;  // in the native area of this bot's previous capture order
	bool riding = false;      // physically seated when the commander samples the roster
	int tankGuard = 0;         // owned factory to defend while a TAC tank is in production
};

struct TeamOrder
{
	unsigned bot = 0;
	int target = 0;           // 0 with kind Spawn: hold the own spawn (nothing reachable)
	PsKind kind = PsKind::Spawn;
	bool hold = false;        // false = capture
	int pair = 0;             // 1.. for attacking pairs, 0 for defenders and spawn holders
	const char* reason = "start";
	float since = 0.f;        // time this task was given (the 20 s quiet-change rule)
	bool reserve = false;    // rally at team spawn when only the prototype is free
	float begun = 0.f;       // first given to this pair; a respawn renews `since`, not this
};

inline bool ReserveTravel(const TeamOrder& o, float dx, float dy, float dz)
{
    // Do not funnel the entire reserve onto the same spawn transform.
    return o.reserve && o.kind == PsKind::Spawn && o.hold &&
        (dx*dx + dy*dy > 12.f*12.f || dz > 3.f || dz < -3.f);
}

// Events of one plan, highest priority first (SPEC-005 p. 5). The caller passes the strongest one seen since the
// last plan; respawn is per bot (TeamBot::respawned). Roster = a bot joined or left the team; a death is not a roster
// change (audit 14.11 p. 2): the dead bot stays in `bots` with alive = false and keeps its slot until it respawns.
enum class TeamEvent { None = 0, Lost = 1, Captured = 2, Unreachable = 3, Roster = 5 };

inline const char* TeamEventName(TeamEvent e)
{
	switch (e)
	{
	case TeamEvent::Lost: return "lost";
	case TeamEvent::Captured: return "captured";
	case TeamEvent::Unreachable: return "unreachable";
	case TeamEvent::Roster: return "roster";
	default: return "rebalance";
	}
}

// Lower number = stronger event (respawn is handled per bot and beats all of these).
inline TeamEvent StrongerEvent(TeamEvent a, TeamEvent b)
{
	if (a == TeamEvent::None) return b;
	if (b == TeamEvent::None) return a;
	return int(a) <= int(b) ? a : b;
}

// SPEC-005 p. 6: combat is over when the bot has had no visible target for 5 s and was not hit for 5 s.
inline bool CombatOver(float now, float lastSeen, float lastHit, float quiet = 5.f)
{
	return now - lastSeen >= quiet && now - lastHit >= quiet;
}

struct TeamPlanConfig
{
	int defendFrom = 5;        // defenders only from 5 bots in the team (D-054 threshold; D-059 sets how many)
	int prototypeFrom = 4;     // owner 08.11: from 4 bots one pair goes to the prototype from the first plan (no energy gate);
	                           // D-059/SPEC-005b: from 4 bots the taken prototype keeps one defender until the team has TAC
	float quietChange = 20.f;  // a task changes without an event at most once per 20 s
	int maxDefenders = 2;      // D-059 (owner 09.11): no neutral point left -> at most 2 defenders per team (prototype apart)
	float releaseAfter = 45.f; // D-059: a point with no enemy within 40 m for 45 s loses its defender, who attacks
	float giveUp = 240.f;      // a pair that has not taken its target by then may try another free one
	bool teamHasTac = false;   // D-059: the team has had a TACGun (native inventory, sticky for the level; engine side)
	bool tankLink = false;     // wb_bot_ps_tactank: team energy grows only while the team holds the prototype AND an energy point
};

namespace TeamOrdersDetail {

inline int Rank(PsKind k) { return (k == PsKind::Bunker || k == PsKind::Energy) ? 0 : 1; }

// Defence order of own points: prototype, bunkers, factories, then energy; energy close to the own base is the first
// to go without a defender (the owner's ok 07.11: "energy far from the enemy").
inline int DefenceRank(PsKind k)
{
	switch (k)
	{
	case PsKind::Prototype: return 0;
	case PsKind::Bunker: return 1;
	case PsKind::Factory: return 2;
	default: return 3;
	}
}

inline const TeamOrder* FindPrev(const std::vector<TeamOrder>& prev, unsigned bot)
{
	for (const TeamOrder& o : prev) if (o.bot == bot) return &o;
	return nullptr;
}

} // namespace TeamOrdersDetail

// Free targets in commander order: the prototype first when `prototypeFirst` (owner 08.11: from 4 bots, from the first
// plan, no energy precondition), then bunkers and energy before factories, each by cached path length, id as tie-break.
inline std::vector<TeamTarget> FreeTargets(const std::vector<TeamTarget>& targets, int team, bool prototypeFirst)
{
	std::vector<TeamTarget> out;
	for (const TeamTarget& t : targets)
		if (t.kind != PsKind::Spawn && t.owner != team && t.reachable) out.push_back(t);
	std::sort(out.begin(), out.end(), [prototypeFirst](const TeamTarget& a, const TeamTarget& b)
	{
		const bool pa = prototypeFirst && a.kind == PsKind::Prototype, pb = prototypeFirst && b.kind == PsKind::Prototype;
		if (pa != pb) return pa;
		const int ra = TeamOrdersDetail::Rank(a.kind), rb = TeamOrdersDetail::Rank(b.kind);
		if (ra != rb) return ra < rb;
		if (a.path != b.path) return a.path < b.path;
		return a.id < b.id;
	});
	return out;
}

// Own reachable points in the order they deserve a defender.
inline std::vector<TeamTarget> OwnedTargets(const std::vector<TeamTarget>& targets, int team)
{
	using TeamOrdersDetail::DefenceRank;
	std::vector<TeamTarget> owned;
	for (const TeamTarget& t : targets) if (t.kind != PsKind::Spawn && t.owner == team && t.reachable) owned.push_back(t);
	std::sort(owned.begin(), owned.end(), [](const TeamTarget& a, const TeamTarget& b)
	{
		const int ra = DefenceRank(a.kind), rb = DefenceRank(b.kind);
		if (ra != rb) return ra < rb;
		if (a.kind == PsKind::Energy && a.path != b.path) return a.path > b.path; // far from the base = near the enemy
		if (a.path != b.path) return a.path < b.path;
		return a.id < b.id;
	});
	return owned;
}

// Points that get a defender under D-059; `mandatory` is the taken prototype. The pointers point into `owned`.
inline std::vector<const TeamTarget*> D059Guards(const std::vector<TeamTarget>& targets, const std::vector<TeamTarget>& owned,
	int n, bool noFree, const TeamPlanConfig& cfg, const TeamTarget*& mandatory)
{
	std::vector<const TeamTarget*> guard;
	// D-059 (owner 09.11): while any neutral point is on the map (reachable or not - Codex: the
	// unreachable 344 still counts), a taken point keeps no defender (capture and go on); with no neutral point left
	// at most `maxDefenders` per team, only on points an enemy came within 40 m of in the last `releaseAfter` s.
	// Exception: the taken prototype keeps one defender from `prototypeFrom` bots until the team has TAC, outside
	// the limit. With free targets one pair attacks; everybody else attacks or roams (below), never an extra hold.
	bool neutralLeft = false;
	for (const TeamTarget& t : targets) if (t.kind != PsKind::Spawn && t.owner == 0) neutralLeft = true;
	if (n >= cfg.prototypeFrom && !cfg.teamHasTac)
		for (const TeamTarget& t : owned) if (t.kind == PsKind::Prototype) { mandatory = &t; guard.push_back(&t); break; }
	const int protoGuards = int(guard.size());
	if (n >= cfg.defendFrom && !neutralLeft)
	{
		const int cap = noFree ? cfg.maxDefenders : std::max(0, std::min(cfg.maxDefenders, n - 2 - protoGuards));
		int count = 0;
		for (const TeamTarget& t : owned)
		{
			if (count >= cap) break;
			if (protoGuards && t.id == guard[0]->id) continue;
			if (t.quiet >= cfg.releaseAfter) continue;   // no enemy near for 45 s: no defender, the bot attacks
			guard.push_back(&t); ++count;
		}
	}
	return guard;
}

// Pairs from bots sorted by skill (count first, then skill): first with last; with an odd count the middle bot joins
// the pair with the lowest skill sum. Skill never changes a pair size. Input order does not matter.
inline std::vector<std::vector<TeamBot>> MakePairs(std::vector<TeamBot> bots)
{
	std::sort(bots.begin(), bots.end(), [](const TeamBot& a, const TeamBot& b)
	{ return a.skill != b.skill ? a.skill > b.skill : a.id < b.id; });
	const size_t n = bots.size();
	std::vector<std::vector<TeamBot>> pairs;
	if (n == 1) { pairs.push_back({bots[0]}); return pairs; }
	for (size_t i = 0; i < n / 2; ++i) pairs.push_back({bots[i], bots[n - 1 - i]});
	if (n & 1)
	{
		size_t best = 0; int bestSum = 1 << 30;
		for (size_t i = 0; i < pairs.size(); ++i)
		{
			const int s = pairs[i][0].skill + pairs[i][1].skill;
			if (s < bestSum) { bestSum = s; best = i; }
		}
		pairs[best].push_back(bots[n / 2]);
	}
	return pairs;
}

} // namespace WarsBots
