// Team commander: a pair finishes its task. Matching pairs to targets by list index shifted everybody after each captured
// point: 45 % of 5137 capture orders in 29 Shore runs were cancelled, 28 % arrived. Here an order ends only for a reason:
//   taken / lost / unreachable target, prototype guard duty, two pairs on one point while another is open,
//   or cfg.giveUp seconds without taking it and nobody in the capture area. Owner rules: D-057, D-059, sole-prototype reserve.
// Pure logic, no engine types. Tests/BotStickyOrdersTests.cpp, Tests/BotTeamOrdersTests.cpp.
#pragma once
#include "CryGame/Bots/BotTeamOrders.h"
#include <functional>
#include <map>

namespace WarsBots {

using TeamPathCost = std::function<float(unsigned bot, int target)>;   // metres; >= 1e8 = unknown

inline std::vector<TeamOrder> PlanStickyOrders(const std::vector<TeamTarget>& targets, std::vector<TeamBot> bots, int team,
	float now, TeamEvent event, const std::vector<TeamOrder>& prev, const TeamPlanConfig& cfg, const TeamPathCost& cost)
{
	using namespace TeamOrdersDetail;
	std::vector<TeamOrder> out;
	if (bots.empty()) return out;
	std::sort(bots.begin(), bots.end(), [](const TeamBot& a, const TeamBot& b) { return a.id < b.id; });
	const int n = int(bots.size());
	const std::vector<TeamTarget> freeT = FreeTargets(targets, team, n >= cfg.prototypeFrom);
	std::vector<TeamTarget> owned = OwnedTargets(targets, team);
	// a point that has a living defender keeps it while the budget lasts; a new point does not pull the post away
	std::stable_partition(owned.begin(), owned.end(), [&](const TeamTarget& t)
	{
		for (const TeamBot& b : bots)
			if (const TeamOrder* p = FindPrev(prev, b.id)) if (b.alive && !b.respawned && p->hold && p->target == t.id) return true;
		return false;
	});
	const bool protoFirst = !freeT.empty() && freeT[0].kind == PsKind::Prototype && (n >= cfg.prototypeFrom || freeT.size() == 1);
	const bool reserveOnly = protoFirst && freeT.size() == 1;   // one pair there, the others are a reserve
	// The missing half of the energy link comes first: two pairs for the prototype, or energy before bunkers.
	const auto has = [&](PsKind k) { for (const TeamTarget& t : targets) if (t.kind == k && t.owner == team) return true; return false; };
	const bool needProto = cfg.tankLink && protoFirst && n >= 6 && has(PsKind::Energy);
	const bool needEnergy = cfg.tankLink && has(PsKind::Prototype) && !has(PsKind::Energy);
	const TeamTarget* mandatory = nullptr;
	const std::vector<const TeamTarget*> guard = D059Guards(targets, owned, n, freeT.empty(), cfg, mandatory);

	auto freeTarget = [&](int id) -> const TeamTarget*
	{ for (const TeamTarget& t : freeT) if (t.id == id) return &t; return nullptr; };
	auto walk = [&](unsigned bot, const TeamTarget& t)
	{ const float c = cost ? cost(bot, t.id) : 1e9f; return c < 1e8f ? c : t.path; };
	auto attacks = [](const TeamOrder& o) { return !o.hold && o.kind != PsKind::Spawn; };
	auto put = [&](const TeamBot& b, const TeamTarget* t, bool hold, int pair, const char* reason)
	{
		TeamOrder o; o.bot = b.id; o.hold = hold; o.pair = pair; o.reason = reason; o.since = o.begun = now;
		if (t) { o.target = t->id; o.kind = t->kind; }
		out.push_back(o);
	};
	// Why the old task of this bot ended.
	auto ended = [&](const TeamBot& b, const TeamOrder* p) -> const char*
	{
		if (!p) return "start";
		if (b.respawned) return "respawn";
		if (event != TeamEvent::None) return TeamEventName(event);
		if (p->hold) for (const TeamTarget& t : owned) if (t.id == p->target) return "quiet";   // the slot is gone, the point is not
		return "invalid";
	};

	// 1. Defenders. A living one stays; otherwise somebody of the pair that took the point, then the nearest bot.
	std::vector<TeamBot> pool;
	int building = 0;
	for (const TeamBot& b : bots)
	{
		const TeamTarget* post = nullptr;
		if (b.alive && b.tankGuard)
			for (const auto& t : owned) if (t.id == b.tankGuard) post = &t;
		if (!post) { pool.push_back(b); continue; }
		building = post->id;
		const auto* p = FindPrev(prev, b.id);
		if (p && p->hold && p->target == building && !b.respawned) out.push_back(*p);
		else put(b, post, true, 0, "tank");
	}
	for (const TeamTarget* g : guard)
	{
		if (g->id == building) continue;
		auto rank = [&](const TeamBot& b)
		{
			const TeamOrder* p = FindPrev(prev, b.id);
			if (!b.alive) return 9;
			if (!p || p->target != g->id) return 4;
			if (p->hold) return b.respawned ? 1 : 0;
			return b.insideCapture ? 2 : 3;
		};
        auto guardCost = [&](const TeamBot& b)
        {
            const TeamOrder* p = FindPrev(prev, b.id);
            // At equal duty rank allow up to two seconds of extra walking
            // (5 m/s) to keep an active ride intact. Never protect stale trips.
            const bool recall = b.riding && !b.respawned && p && attacks(*p)
                && p->target != g->id && freeTarget(p->target);
            return walk(b.id, *g) + (recall ? 10.f : 0.f);
        };
		size_t best = pool.size();
		for (size_t i = 0; i < pool.size(); ++i)
		{
			const int r = rank(pool[i]);
			if (r == 9) continue;
			if (best == pool.size()) { best = i; continue; }
			const int rb = rank(pool[best]);
			if (r != rb ? r < rb : guardCost(pool[i]) < guardCost(pool[best])) best = i;
		}
		if (best == pool.size()) break;   // nobody alive
		const TeamBot b = pool[best];
		pool.erase(pool.begin() + std::ptrdiff_t(best));
		const TeamOrder* p = FindPrev(prev, b.id);
		if (p && p->hold && p->target == g->id && !b.respawned) out.push_back(*p);
		else put(b, g, true, 0, p && !b.respawned && event == TeamEvent::None ? "guard" : ended(b, p));
	}

	// 2. Everybody whose task still stands keeps it. A dead bot keeps its slot; it rejoins its pair on the respawn.
	std::vector<TeamBot> idle;
	std::vector<TeamBot> back;
	for (const TeamBot& b : pool)
	{
		const TeamOrder* p = FindPrev(prev, b.id);
		if (p && !b.alive) { out.push_back(*p); continue; }
		if (p && b.respawned) { back.push_back(b); continue; }
		const bool roam = p && p->kind == PsKind::Spawn && !p->hold && freeT.empty() && !owned.empty();
		const bool reserve = p && p->reserve && reserveOnly;
		const bool nothing = p && p->kind == PsKind::Spawn && p->hold && !p->reserve && freeT.empty() && owned.empty();
		if (p && (roam || reserve || nothing || (attacks(*p) && freeTarget(p->target)))) out.push_back(*p);
		else idle.push_back(b);
	}
	for (const TeamBot& b : back)
	{
		const TeamOrder p = *FindPrev(prev, b.id);
		TeamOrder o = p;
		for (const TeamOrder& mate : out) if (p.pair > 0 && mate.pair == p.pair && mate.bot != b.id && attacks(mate) && freeTarget(mate.target)) { o = mate; break; }
		if (!attacks(o) || !freeTarget(o.target)) { idle.push_back(b); continue; }
		o.bot = b.id; o.since = now; o.reason = "respawn";
		out.push_back(o);
	}

	auto attackers = [&](int id) { int c = 0; for (const TeamOrder& o : out) if (attacks(o) && o.target == id) ++c; return c; };
	auto pairOn = [&](int id) { for (const TeamOrder& o : out) if (attacks(o) && o.target == id) return o.pair; return 0; };
	auto pairs = [&](int id) { std::map<int, int> p; for (const TeamOrder& o : out) if (attacks(o) && o.target == id) ++p[o.pair]; return int(p.size()); };
	auto protoShort = [&] { return protoFirst && pairs(freeT[0].id) < (needProto ? 2 : 1); };
	auto newPair = [&]
	{
		for (int id = 1;; ++id)
		{
			bool used = false;
			for (const TeamOrder& o : out) used |= o.pair == id;
			if (!used) return id;
		}
	};
	auto groupWalk = [&](const std::vector<TeamBot>& g, const TeamTarget& t)
	{ float sum = 0; for (const TeamBot& b : g) sum += walk(b.id, t); return sum / float(g.size()); };

	// 3. New tasks, whole pairs together. Bots that shared a target stay together; the rest pair up by skill.
	std::vector<std::vector<TeamBot>> groups;
	{
		std::map<int, std::vector<TeamBot>> shared;
		std::vector<TeamBot> loose;
		for (const TeamBot& b : idle) { const TeamOrder* p = FindPrev(prev, b.id); (p && attacks(*p) ? shared[p->target] : loose).push_back(b); }
		for (const auto& s : shared)
			if (s.second.size() < 2) loose.push_back(s.second[0]);
			else for (const auto& g : MakePairs(s.second)) groups.push_back(g);
		if (!loose.empty()) for (const auto& g : MakePairs(loose)) groups.push_back(g);
		std::stable_sort(groups.begin(), groups.end(), [](const std::vector<TeamBot>& a, const std::vector<TeamBot>& b) { return a.size() > b.size(); });
	}
	for (const std::vector<TeamBot>& g : groups)
	{
		const TeamTarget* pick = nullptr;
		if (protoShort()) pick = &freeT[0];
		else if (!freeT.empty())
		{
			// best class first: a lone attacker to join, an open target, else the least crowded one; the prototype never doubles
			int bestClass = 1 << 30; float bestWalk = 0;
			for (const TeamTarget& t : freeT)
			{
				const int c = attackers(t.id);
				const bool join = g.size() == 1 && c == 1;
				if (protoFirst && t.id == freeT[0].id && !join) continue;
				const int cls = join ? 0 : 10 * (c + (needEnergy && t.kind == PsKind::Energy ? 0 : 1)) + Rank(t.kind);
				const float w = groupWalk(g, t);
				if (cls < bestClass || (cls == bestClass && w < bestWalk)) { bestClass = cls; bestWalk = w; pick = &t; }
			}
		}
		const int pair = !pick ? 0 : g.size() == 1 && attackers(pick->id) == 1 ? pairOn(pick->id) : newPair();
		for (const TeamBot& b : g)
		{
			const TeamOrder* p = FindPrev(prev, b.id);
			if (pick) { put(b, pick, false, pair, ended(b, p)); continue; }
			const char* why = ended(b, p);
			if (reserveOnly) { put(b, nullptr, true, 0, "reserve"); out.back().reserve = true; }
			else if (!owned.empty()) put(b, nullptr, false, 0, why[0] == 'q' ? "quiet" : "roam");
			else put(b, nullptr, true, 0, "unreachable");
		}
	}

	// 4. At most one deliberate move per plan, of a whole living pair that has had its task for quietChange seconds.
	struct Squad { int pair, target; float since, begun; std::vector<TeamBot> live; bool inside = false; };
	std::vector<Squad> squads;
	for (const TeamOrder& o : out)
	{
		if (!attacks(o)) continue;
		const TeamBot* bot = nullptr;
		for (const TeamBot& b : bots) if (b.id == o.bot) bot = &b;
		if (!bot->alive) continue;
		Squad* s = nullptr;
		for (Squad& x : squads) if (x.pair == o.pair) s = &x;
		if (!s) { squads.push_back(Squad{o.pair, o.target, o.since, o.begun, {}}); s = &squads.back(); }
		s->since = std::max(s->since, o.since); s->begun = std::min(s->begun, o.begun);
		s->live.push_back(*bot);
		// The timer measures order age, not capture progress. A contested area can take longer.
		if (bot->insideCapture && !bot->respawned)
		{
			const TeamOrder* p = FindPrev(prev, o.bot);
			if (p && p->target == o.target) s->inside = true;
		}
	}
	const Squad* mover = nullptr; const TeamTarget* open = nullptr; const char* why = nullptr; float bestWalk = 0;
	auto offer = [&](const Squad& s, const TeamTarget& t, const char* reason)
	{
		if (now - s.since < cfg.quietChange) return;
		const float w = groupWalk(s.live, t);
		if (!mover || w < bestWalk) { mover = &s; open = &t; why = reason; bestWalk = w; }
	};
	if (protoShort())          // D-057: one pair always goes for the prototype
		for (const Squad& s : squads) if (s.target != freeT[0].id) offer(s, freeT[0], "prototype");
	if (needEnergy && !mover)
	{
		bool going = false;
		for (const TeamTarget& t : freeT) going |= t.kind == PsKind::Energy && attackers(t.id) > 0;
		if (!going)
			for (const TeamTarget& t : freeT) if (t.kind == PsKind::Energy) for (const Squad& s : squads) offer(s, t, "energy");
	}
	if (!mover)
		for (const TeamTarget& t : freeT)
		{
			if (attackers(t.id) || (protoFirst && t.id == freeT[0].id)) continue;
			for (const Squad& s : squads)
			{
				bool doubled = false;
				for (const Squad& x : squads) doubled |= x.pair != s.pair && x.target == s.target;
				if (needProto && s.target == freeT[0].id) doubled = false;
				if (doubled) offer(s, t, "spread");
				else if (!s.inside && now - s.begun >= cfg.giveUp) offer(s, t, "stalled");
			}
		}
	if (mover)
		for (TeamOrder& o : out)
		{
			bool member = false;
			for (const TeamBot& b : mover->live) member |= b.id == o.bot;
			if (member) { o.target = open->id; o.kind = open->kind; o.reason = why; o.since = o.begun = now; }
		}
	return out;
}

} // namespace WarsBots
