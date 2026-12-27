// SPEC-005 stage 1 (owner ok 07.11, D-054..D-056): team commander for Power Struggle. One commander per team hands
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
	float begun = 0.f;       // wb_bot_ps_sticky: first given to this pair; a respawn renews `since`, not this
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
	bool d059 = false;         // wb_bot_ps_hold 1: D-059 defender budget; false = stage 1 (D-054) exactly as before
	int maxDefenders = 2;      // D-059 (owner 09.11): no neutral point left -> at most 2 defenders per team (prototype apart)
	float releaseAfter = 45.f; // D-059: a point with no enemy within 40 m for 45 s loses its defender, who attacks
	float giveUp = 240.f;      // wb_bot_ps_sticky: a pair that has not taken its target by then may try another free one
	bool teamHasTac = false;   // D-059: the team has had a TACGun (native inventory, sticky for the level; engine side)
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
	// D-059 (owner 09.11, wb_bot_ps_hold 1): while any neutral point is on the map (reachable or not - Codex: the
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

// One plan for one team. `prev` are the orders of the last plan (for the 20 s rule and to keep defenders in place).
inline std::vector<TeamOrder> PlanTeamOrders(const std::vector<TeamTarget>& targets, const std::vector<TeamBot>& bots,
	int team, float now, TeamEvent event, const std::vector<TeamOrder>& prev,
	const TeamPlanConfig& cfg = TeamPlanConfig())
{
	using namespace TeamOrdersDetail;
	std::vector<TeamOrder> desired;
	if (bots.empty()) return desired;
	const bool prototypeFirst = int(bots.size()) >= cfg.prototypeFrom;
	const std::vector<TeamTarget> freeT = FreeTargets(targets, team, prototypeFirst);
	// extra pairs (more pairs than free targets) go to the most valuable target that is not the prototype: one pair there
	size_t extra = 0;
	while (extra + 1 < freeT.size() && freeT[extra].kind == PsKind::Prototype) ++extra;
	// Codex #35 BLOCK: the prototype is the only free target - one pair there, the extra pairs hold the spawn as a reserve
	// (reason=reserve; own points keep their single D-054 defender), never a second pair on the prototype (D-057).
	const bool reserveOnly = !freeT.empty() && freeT[extra].kind == PsKind::Prototype;
	const std::vector<TeamTarget> owned = OwnedTargets(targets, team);

	std::vector<TeamBot> pool(bots);
	auto take = [&pool](size_t i) { TeamBot b = pool[i]; pool.erase(pool.begin() + std::ptrdiff_t(i)); return b; };
	auto order = [](const TeamBot& b, const TeamTarget* t, bool hold, int pair)
	{
		TeamOrder o; o.bot = b.id; o.hold = hold; o.pair = pair;
		if (t) { o.target = t->id; o.kind = t->kind; } else { o.target = 0; o.kind = PsKind::Spawn; o.hold = true; }
		return o;
	};

	if (freeT.empty() && owned.empty())
	{
		for (const TeamBot& b : pool) { TeamOrder o = order(b, nullptr, true, 0); o.reason = "unreachable"; desired.push_back(o); }
		pool.clear();
	}

	const int n = int(bots.size());
	const TeamTarget* mandatory = nullptr;
	std::vector<const TeamTarget*> guard;
	if (!cfg.d059)
	{
		// D-054 defenders (stage 1, wb_bot_ps_hold 0): one per taken point from `defendFrom` bots; with free targets
		// left at least one pair attacks.
		if (!pool.empty() && !owned.empty() && n >= cfg.defendFrom)
		{
			const int maxDef = freeT.empty() ? int(owned.size()) : std::max(0, std::min(int(owned.size()), n - 2));
			for (int d = 0; d < maxDef; ++d) guard.push_back(&owned[size_t(d)]);
		}
	}
	else
	{
		guard = D059Guards(targets, owned, n, freeT.empty(), cfg, mandatory);
	}
	auto released = [&](int id)
	{
		if (!cfg.d059) return false;
		for (const TeamTarget& t : owned)
			if (t.id == id) { for (const TeamTarget* g : guard) if (g->id == id) return false; return true; }
		return false;
	};
	{
		for (size_t d = 0; d < guard.size() && !pool.empty(); ++d)
		{
			const TeamTarget& t = *guard[d];
			size_t pick = pool.size();
			for (size_t i = 0; i < pool.size(); ++i)
			{
				const TeamOrder* p = FindPrev(prev, pool[i].id);
				if (p && p->target == t.id && p->hold) { pick = i; break; }   // keep the current defender
			}
			if (pick == pool.size())
				for (size_t i = 0; i < pool.size(); ++i)
				{
					const TeamOrder* p = FindPrev(prev, pool[i].id);
					if (p && p->target == t.id) { pick = i; break; }          // one of the pair that took it
				}
			if (pick == pool.size())
			{
				pick = 0;   // otherwise the weakest bot (lowest skill, then id)
				for (size_t i = 1; i < pool.size(); ++i)
					if (pool[i].skill < pool[pick].skill || (pool[i].skill == pool[pick].skill && pool[i].id < pool[pick].id)) pick = i;
			}
			desired.push_back(order(take(pick), &t, true, 0));
		}
	}

	if (!pool.empty())
	{
		const std::vector<std::vector<TeamBot>> pairs = MakePairs(pool);
		for (size_t p = 0; p < pairs.size(); ++p)
		{
			const bool reserve = reserveOnly && p >= freeT.size();
			const bool attack = !freeT.empty() && !reserve;
			// Codex D-059 BLOCK (1588030a): no free target left - with D-059 the rest are not handed out as holds past the
			// limit; they get a roam task (no target, not a hold): the bot plays the usual chain (fight, roam).
			if (cfg.d059 && freeT.empty())
			{
				for (const TeamBot& b : pairs[p])
				{
					TeamOrder o; o.bot = b.id; o.target = 0; o.kind = PsKind::Spawn; o.hold = false; o.pair = 0; o.reason = "roam";
					desired.push_back(o);
				}
				continue;
			}
			const TeamTarget* t = attack ? &freeT[p < freeT.size() ? p : extra] : (reserve || owned.empty() ? nullptr : &owned[p % owned.size()]);
			for (const TeamBot& b : pairs[p])
			{
				TeamOrder o = order(b, t, !attack, attack ? int(p) + 1 : 0);
				if (reserve && !t) { o.reserve = true; o.reason = "reserve"; }
				else if (!t) o.reason = "unreachable";
				desired.push_back(o);
			}
		}
	}

	// The first desired slot is the mandatory prototype guard. If it belongs to a dead
	// bot, leave the pair layout intact and substitute just one live bot before stability.
	if (mandatory)
	{
		auto priority = [&](const TeamBot& b)
		{
			const TeamOrder* p = FindPrev(prev, b.id);
			if (!b.alive) return 4;
			if (!p || p->target != mandatory->id) return 3;
			if (!p->hold) return 2;
			return b.respawned ? 1 : 0;
		};
		const auto chosen = std::min_element(bots.begin(), bots.end(), [&](const TeamBot& a, const TeamBot& b)
		{
			const int pa = priority(a), pb = priority(b);
			if (pa != pb) return pa < pb;
			// A returning guard may still have a frozen, older order. Keep the replacement.
			if (pa == 0) return FindPrev(prev, a.id)->since > FindPrev(prev, b.id)->since;
			// A capture order can still be hundreds of metres away. Prefer the
			// attacker who is already there, preserving the old tie order otherwise.
			if (pa == 2) return a.insideCapture && !b.insideCapture;
			if (pa != 3) return false;
			return a.skill != b.skill ? a.skill < b.skill : a.id < b.id;
		});
		if (chosen->alive && chosen->id != desired.front().bot)
			for (TeamOrder& o : desired)
				if (o.bot == chosen->id) { std::swap(o.bot, desired.front().bot); break; }
	}

	// Stability: an event or a respawn changes a task at once; otherwise at most once per `quietChange` seconds, and only
	// while the old task is still valid (target known, reachable, and capture/hold still matches its owner).
	auto stillValid = [&](const TeamOrder& o)
	{
		if (o.kind == PsKind::Spawn && !o.hold) return cfg.d059 && freeT.empty();   // D-059 roam: until a target is free
		if (o.kind == PsKind::Spawn) return (freeT.empty() && owned.empty()) || reserveOnly;
		for (const TeamTarget& t : targets)
			if (t.id == o.target) return t.reachable && (o.hold ? t.owner == team : t.owner != team);
		return false;
	};
	std::vector<TeamOrder> out;
	std::vector<int> freshPairs;   // attacking pairs given a new task by a captured/lost event (retargeted below)
	for (TeamOrder o : desired)
	{
		const TeamOrder* p = FindPrev(prev, o.bot);
		// D-059: a defender whose point lost its defender slot (quiet 45 s, a neutral point again, over the limit)
		// leaves at once, not after the 20 s quiet-change rule
		const bool freed = cfg.d059 && p && p->hold && p->kind != PsKind::Spawn && !(o.hold && o.target == p->target) && released(p->target);
		bool respawned = false, alive = true;
		for (const TeamBot& b : bots) if (b.id == o.bot) { respawned = b.respawned; alive = b.alive; }
		// Audit 14.11 p. 2 (order leapfrog): a death or a respawn replans that bot only. The dead bot keeps its slot, so
		// the pairs of the others are not rebuilt; its own task is frozen while it is dead and given anew on the respawn.
		if (p && !alive) { out.push_back(*p); continue; }
		if (!respawned && p && p->target == o.target && p->hold == o.hold && p->kind == o.kind)
		{
			TeamOrder keep = o; keep.since = p->since; keep.reason = p->reason; out.push_back(keep); continue;
		}
		const bool valid = p && stillValid(*p);
		// Codex 15.11 (package adb16bb8, NK 364 / US 288 event replans): a point captured/lost replans at once only the
		// bots whose own task it ended (capture of a now own point, hold of a now lost one = invalid). A bot whose task
		// is still valid waits for the 20 s rule, as with no event. Unreachable and Roster still replan everybody.
		const bool pointEvent = event == TeamEvent::Captured || event == TeamEvent::Lost;
		const bool eventNow = event != TeamEvent::None && !(pointEvent && valid);
		const bool guardChange = mandatory && ((o.hold && o.target == mandatory->id) ||
			(p && p->hold && p->target == mandatory->id));
		if (p && valid && !guardChange && !freed && !respawned && !eventNow && now - p->since < cfg.quietChange)
		{
			out.push_back(*p); continue;   // a quiet change waits for the 20 s rule
		}
		o.since = now;
		if (o.kind == PsKind::Spawn && !o.hold) o.reason = freed ? "quiet" : "roam";               // D-059 roam
		else if (o.kind == PsKind::Spawn && o.reserve) o.reason = "reserve";   // sole-prototype reserve
		else if (o.kind == PsKind::Spawn || (o.reason && o.reason[0] == 'u')) o.reason = "unreachable";
		else if (!p) o.reason = "start";
		else if (respawned) o.reason = "respawn";
		else if (freed) o.reason = "quiet";
		else if (!valid) o.reason = event != TeamEvent::None ? TeamEventName(event) : "invalid";
		else if (eventNow) o.reason = TeamEventName(event);
		else o.reason = "rebalance";
		out.push_back(o);
		if (pointEvent && p && !valid && !o.hold && o.kind != PsKind::Spawn && o.pair > 0) freshPairs.push_back(o.pair);
	}
	// The bots that kept their task under the 20 s rule still hold their old targets, while the desired plan shifted the
	// pairs along the free targets. A pair freed by the event therefore takes the first free target nobody else attacks
	// (so it does not double a kept pair while another target stays empty); with none left it keeps the desired one.
	for (size_t f = 0; f < freshPairs.size(); ++f)
	{
		const int pair = freshPairs[f];
		bool seenBefore = false;
		for (size_t g = 0; g < f; ++g) seenBefore |= freshPairs[g] == pair;
		if (seenBefore) continue;
		// members: the bots of this pair given their task by this plan (a kept bot may carry an old, equal pair number)
		auto member = [&](const TeamOrder& x) { return x.pair == pair && x.since == now && !x.hold && x.kind != PsKind::Spawn; };
		auto taken = [&](int id)
		{
			for (const TeamOrder& x : out) if (!member(x) && !x.hold && x.kind != PsKind::Spawn && x.target == id) return true;
			return false;
		};
		int cur = 0;
		for (const TeamOrder& x : out) if (member(x)) cur = x.target;
		if (!cur || !taken(cur)) continue;
		for (const TeamTarget& t : freeT)
		{
			if (taken(t.id)) continue;
			for (TeamOrder& x : out) if (member(x)) { x.target = t.id; x.kind = t.kind; }
			break;
		}
	}
	return out;
}

} // namespace WarsBots
