// Team commander: how a pair keeps its task, deaths and respawns, random states and a toy match.
#include "CryGame/Bots/BotStickyOrders.h"
#include <cmath>
#include <cstdio>
#include <cstring>
#include <set>

using namespace WarsBots;

static int failures = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); if (++failures > 20) return 1; } } while (0)

using Orders = std::vector<TeamOrder>;
struct P { float x, y; };
static const int kIds[9] = {64, 316, 211, 96, 689, 243, 654, 579, 344};
static const PsKind kKinds[9] = {PsKind::Energy, PsKind::Energy, PsKind::Bunker, PsKind::Bunker, PsKind::Bunker, PsKind::Bunker,
	PsKind::Factory, PsKind::Factory, PsKind::Prototype};
static const P kPos[9] = {{300, 0}, {250, 350}, {100, 300}, {200, 100}, {400, 250}, {50, 550}, {150, 30}, {380, 420}, {330, 330}};
static float Dist(P a, P b) { return std::hypot(a.x - b.x, a.y - b.y); }

static std::vector<TeamTarget> Map()
{
	std::vector<TeamTarget> v;
	for (int i = 0; i < 9; ++i) { TeamTarget t; t.id = kIds[i]; t.kind = kKinds[i]; t.reachable = true; t.path = Dist({0, 0}, kPos[i]); t.quiet = 0; v.push_back(t); }
	return v;
}
static TeamTarget& At(std::vector<TeamTarget>& t, int id) { for (TeamTarget& x : t) if (x.id == id) return x; return t[0]; }
static std::vector<TeamBot> Bots(int n) { std::vector<TeamBot> v(n); for (int i = 0; i < n; ++i) { v[i].id = 100u + unsigned(i); v[i].skill = i % 4; } return v; }
static const TeamOrder* Of(const Orders& o, unsigned bot) { for (const TeamOrder& x : o) if (x.bot == bot) return &x; return nullptr; }
static int On(const Orders& o, int target, bool hold) { int c = 0; for (const TeamOrder& x : o) c += x.target == target && x.hold == hold; return c; }
static bool Same(const TeamOrder* a, const TeamOrder* b) { return a && b && a->target == b->target && a->hold == b->hold && a->kind == b->kind && a->since == b->since && a->pair == b->pair; }

static unsigned g_seed = 4242u;
static unsigned Rnd() { g_seed = g_seed * 1103515245u + 12345u; return (g_seed >> 16) & 0x7fffu; }

struct Score { int captures = 0, given = 0, cancelled = 0; float wasted = 0, power = 0; };

// Two teams, 5 m/s, straight lines, 15 s in the zone to take a point, a random death now and then, respawn after 10 s.
// Not a forecast for the game: it only shows what the planner itself does to otherwise equal matches.
static Score Play(unsigned seed, bool link = false)
{
	g_seed = seed;
	const P base[3] = {{0, 0}, {0, 0}, {500, 500}};
	struct Unit { P p; float deadUntil = 0, walked = 0; bool was = true; int goal = 0; };
	std::vector<Unit> units[3];
	std::vector<TeamTarget> map = Map();
	std::vector<float> progress(9, 0.f);
	Orders orders[3];
	TeamEvent pending[3] = {TeamEvent::None, TeamEvent::None, TeamEvent::None};
	Score s;
	for (int team = 1; team <= 2; ++team) for (int i = 0; i < 7; ++i) { Unit u; u.p = base[team]; units[team].push_back(u); }
	for (float now = 0; now < 600; now += 1)
	{
		for (int team = 1; team <= 2; ++team)
		{
			std::vector<TeamBot> bots = Bots(7);
			for (int i = 0; i < 7; ++i)
			{
				Unit& u = units[team][i];
				const bool alive = now >= u.deadUntil;
				bots[i].alive = alive; bots[i].respawned = alive && !u.was;
				if (bots[i].respawned) u.p = base[team];
				u.was = alive;
			}
			std::vector<TeamTarget> t = map;
			for (int i = 0; i < 9; ++i)
			{
				t[i].path = Dist(base[team], kPos[i]);
				for (int j = 0; j < 9; ++j) if (j != i && map[j].owner == team) t[i].path = std::min(t[i].path, Dist(kPos[i], kPos[j]));
			}
			TeamPlanConfig cfg; cfg.tankLink = link;
			int points = 0;
			for (int i = 0; i < 9; ++i) points += map[i].kind == PsKind::Energy && map[i].owner == team;
			if (map[8].owner == team) s.power += 0.1125f * points;   // measured: nothing without the prototype
			const auto cost = [&](unsigned bot, int id) { for (int i = 0; i < 9; ++i) if (kIds[i] == id) return Dist(units[team][bot - 100].p, kPos[i]); return 1e9f; };
			orders[team] = PlanStickyOrders(t, bots, team, now, pending[team], orders[team], cfg, cost);
			pending[team] = TeamEvent::None;
			for (const TeamOrder& o : orders[team])
			{
				Unit& u = units[team][o.bot - 100];
				const int goal = o.hold ? 0 : o.target;
				if (goal == u.goal || now < u.deadUntil) continue;
				if (u.goal && At(map, u.goal).owner != team) { ++s.cancelled; s.wasted += u.walked; }
				u.goal = goal; u.walked = 0; s.given += goal != 0;
			}
		}
		int inside[9][3] = {};
		for (int team = 1; team <= 2; ++team)
			for (Unit& u : units[team])
			{
				const unsigned dice = Rnd();
				if (now < u.deadUntil) continue;
				if (dice % 90 == 0) { u.deadUntil = now + 10; u.walked = 0; continue; }
				for (int i = 0; i < 9; ++i)
				{
					if (kIds[i] != u.goal) continue;
					const float d = Dist(u.p, kPos[i]);
					if (d <= 5) { ++inside[i][team]; continue; }
					u.p.x += (kPos[i].x - u.p.x) / d * 5; u.p.y += (kPos[i].y - u.p.y) / d * 5; u.walked += 5;
				}
			}
		for (int i = 0; i < 9; ++i)
		{
			const int team = inside[i][1] && !inside[i][2] ? 1 : inside[i][2] && !inside[i][1] ? 2 : 0;
			if (!team || map[i].owner == team) { progress[i] = 0; continue; }
			if (++progress[i] < 15) continue;
			if (map[i].owner) pending[map[i].owner] = StrongerEvent(pending[map[i].owner], TeamEvent::Lost);
			map[i].owner = team; pending[team] = StrongerEvent(pending[team], TeamEvent::Captured); progress[i] = 0; ++s.captures;
		}
	}
	return s;
}

int main()
{
	const TeamPlanConfig cfg;
	const TeamPathCost none;
    // Shore: #96 is still open when #689 needs a guard. Do not recall
    // someone already aboard if an equally suitable foot bot is close.
    {
        auto map=Map();
        for (auto& point:map) point.owner=2;
        At(map,689).owner=1;
        auto team=Bots(6);
        Orders previous;
        TeamOrder attack; attack.bot=100; attack.target=96; attack.kind=PsKind::Bunker; attack.pair=1;
        previous.push_back(attack);
        auto guard=[&](float secondCost) {
            auto orders=PlanStickyOrders(map,team,1,1,TeamEvent::Captured,previous,cfg,
                [=](unsigned id,int){return id==100 ? 10.f : id==101 ? secondCost : 100.f;});
            for(const auto& order:orders) if(order.hold && order.target==689) return order.bot;
            return 0u;
        };
        CHECK(guard(15.f)==100);
        team[0].riding=true;
        CHECK(guard(15.f)==101);
        CHECK(guard(60.f)==100);
        team[1].alive=false;
        CHECK(guard(15.f)==100);
        team[1].alive=true;
        At(map,96).reachable=false;
        CHECK(guard(15.f)==100);
        At(map,96).reachable=true;
        At(map,96).owner=1;
        At(map,96).quiet=100;
        CHECK(guard(15.f)==100);
    }
	// 1. The first plan: whole pairs, different targets, one pair on the prototype.
	auto t = Map();
	auto bots = Bots(8);
	Orders first = PlanStickyOrders(t, bots, 1, 0, TeamEvent::None, {}, cfg, none);
	{
		std::set<int> targets; for (const TeamOrder& o : first) { targets.insert(o.target); CHECK(!o.hold && !std::strcmp(o.reason, "start")); }
		CHECK(first.size() == 8 && targets.size() == 4 && On(first, 344, false) == 2);
		for (int id : targets) CHECK(On(first, id, false) == 2);
	}
	// 2. A captured point moves only its own pair, at any time - no shift for the others 20 s later (the old defect).
	{
		int taken = 0; for (const TeamOrder& o : first) if (o.target != 344 && (!taken || At(t, o.target).path < At(t, taken).path)) taken = o.target;   // first in the old list
		At(t, taken).owner = 1;
		const Orders a = PlanStickyOrders(t, bots, 1, 30, TeamEvent::Captured, first, cfg, none);
		std::set<int> next;
		for (const TeamOrder& o : first)
		{
			const TeamOrder* x = Of(a, o.bot);
			if (o.target != taken) { CHECK(Same(&o, x)); continue; }
			CHECK(x && !x->hold && !std::strcmp(x->reason, "captured") && x->since == 30);
			next.insert(x->target); CHECK(On(a, x->target, false) == 2);
		}
		CHECK(next.size() == 1);
		const Orders b = PlanStickyOrders(t, bots, 1, 90, TeamEvent::None, a, cfg, none);
		for (const TeamOrder& o : a) CHECK(Same(&o, Of(b, o.bot)));
		t = Map();
	}
	// 3. The next target is the one near the pair, not the one near the base (same class: bunkers and energy).
	{
		Orders one = first;
		int from = 0; for (const TeamOrder& o : first) if (o.target != 344) from = o.target;
		At(t, from).owner = 1;
		const auto near689 = [](unsigned, int id) { return id == 689 ? 10.f : 500.f; };
		for (const TeamOrder& o : PlanStickyOrders(t, bots, 1, 30, TeamEvent::Captured, one, cfg, near689)) if (o.since == 30) CHECK(o.target == 689);
		t = Map();
	}
	// 4. Death and respawn: the slot waits, the bot rejoins its partner; if the partner has moved on, it follows.
	{
		const TeamOrder dead = first[0];
		auto b = bots; for (TeamBot& x : b) if (x.id == dead.bot) x.alive = false;
		const Orders a = PlanStickyOrders(t, b, 1, 10, TeamEvent::None, first, cfg, none);
		for (const TeamOrder& o : first) CHECK(Same(&o, Of(a, o.bot)));
		for (TeamBot& x : b) if (x.id == dead.bot) { x.alive = true; x.respawned = true; }
		const TeamOrder* r = nullptr;
		Orders c = PlanStickyOrders(t, b, 1, 20, TeamEvent::None, a, cfg, none);
		r = Of(c, dead.bot); CHECK(r && r->target == dead.target && r->pair == dead.pair && r->since == 20 && r->begun == 0 && !std::strcmp(r->reason, "respawn"));
		Orders moved = a;
		for (TeamOrder& o : moved) if (o.pair == dead.pair && o.bot != dead.bot) o.target = 243, o.kind = PsKind::Bunker;
		c = PlanStickyOrders(t, b, 1, 20, TeamEvent::None, moved, cfg, none);
		CHECK(Of(c, dead.bot)->target == 243);
	}
	// 5. D-059: the taken prototype keeps one of the bots that took it (the one inside); its partner attacks on.
	//    A dead guard is replaced and does not take the post back from the substitute.
	{
		At(t, 344).owner = 1;
		unsigned in = 0; for (const TeamOrder& o : first) if (o.target == 344) in = o.bot;
		auto b = bots; for (TeamBot& x : b) x.insideCapture = x.id == in;
		Orders a = PlanStickyOrders(t, b, 1, 30, TeamEvent::Captured, first, cfg, none);
		CHECK(On(a, 344, true) == 1 && Of(a, in)->hold);
		for (const TeamOrder& o : first) if (o.target != 344) CHECK(Same(&o, Of(a, o.bot)));
		for (TeamBot& x : b) { x.insideCapture = false; if (x.id == in) x.alive = false; }
		a = PlanStickyOrders(t, b, 1, 40, TeamEvent::None, a, cfg, none);
		unsigned sub = 0; for (const TeamOrder& o : a) if (o.hold && o.bot != in) sub = o.bot;
		CHECK(sub && !std::strcmp(Of(a, sub)->reason, "guard"));
		for (TeamBot& x : b) if (x.id == in) { x.alive = true; x.respawned = true; }
		a = PlanStickyOrders(t, b, 1, 50, TeamEvent::None, a, cfg, none);
		CHECK(On(a, 344, true) == 1 && Of(a, sub)->hold && !Of(a, in)->hold);
		TeamPlanConfig tac = cfg; tac.teamHasTac = true;
		CHECK(On(PlanStickyOrders(t, bots, 1, 60, TeamEvent::None, a, tac, none), 344, true) == 0);
		// the prototype is lost: a pair goes back for it, everybody else carries on
		At(t, 344).owner = 2;
		a = PlanStickyOrders(t, bots, 1, 90, TeamEvent::Lost, a, cfg, none);
		if (!On(a, 344, false)) a = PlanStickyOrders(t, bots, 1, 120, TeamEvent::None, a, cfg, none);
		CHECK(On(a, 344, false) >= 1);
		t = Map();
	}
	// 6. A hopeless target is dropped after giveUp, only for an open one, one pair per plan; not a second earlier.
	{
		CHECK(Same(&first[0], Of(PlanStickyOrders(t, bots, 1, 239, TeamEvent::None, first, cfg, none), first[0].bot)));
		const Orders a = PlanStickyOrders(t, bots, 1, 240, TeamEvent::None, first, cfg, none);
		int moved = 0; for (const TeamOrder& o : a) if (o.since == 240) { ++moved; CHECK(!std::strcmp(o.reason, "stalled")); }
		CHECK(moved == 2);
	}
	// 7. The prototype is the only thing left: one pair there, the rest a reserve, stable.
	{
		for (TeamTarget& x : t) { x.owner = 1; x.quiet = 60; }
		At(t, 344).owner = 0;
		const Orders a = PlanStickyOrders(t, bots, 1, 0, TeamEvent::None, {}, cfg, none);
		int reserve = 0; for (const TeamOrder& o : a) reserve += o.reserve && o.hold && o.kind == PsKind::Spawn;
		CHECK(On(a, 344, false) == 2 && reserve == 6);
		const Orders b = PlanStickyOrders(t, bots, 1, 60, TeamEvent::None, a, cfg, none);
		for (const TeamOrder& o : a) CHECK(Same(&o, Of(b, o.bot)));
		t = Map();
	}
	// 8. Random histories: every bot one legal task, D-059 budget, never two pairs on the prototype, input order irrelevant,
	//    an unchanged world changes nothing once the team is spread.
	for (int rep = 0; rep < 6000; ++rep)
	{
		const int n = 3 + int(Rnd() % 14);
		auto b = Bots(n);
		auto m = Map();
		Orders prev;
		float now = 0;
		for (int step = 0; step < 8; ++step, now += float(1 + Rnd() % 40))
		{
			TeamEvent ev = TeamEvent::None;
			TeamTarget& flip = m[Rnd() % 9];
			if (step && Rnd() % 2) { const int was = flip.owner; flip.owner = int(Rnd() % 3); if (flip.owner != was) ev = flip.owner == 1 ? TeamEvent::Captured : was == 1 ? TeamEvent::Lost : TeamEvent::None; }
			if (Rnd() % 6 == 0) m[Rnd() % 9].reachable ^= true;
			for (TeamTarget& x : m) x.quiet = Rnd() % 2 ? 10.f : 60.f;
			for (TeamBot& x : b) { const bool was = x.alive; x.alive = !step || Rnd() % 5 != 0; x.respawned = x.alive && !was; }
			const Orders o = PlanStickyOrders(m, b, 1, now, ev, prev, cfg, none);
			CHECK(int(o.size()) == n);
			std::set<unsigned> seen; std::set<int> protoPairs; std::map<int, int> holds;
			int freeN = 0, ownN = 0; for (const TeamTarget& x : m) if (x.reachable) ++(x.owner == 1 ? ownN : freeN);
			for (const TeamOrder& x : o)
			{
				CHECK(seen.insert(x.bot).second);
				if (!b[x.bot - 100].alive) continue;   // frozen slot
				if (x.kind == PsKind::Spawn) { CHECK(x.reserve ? freeN == 1 : x.hold ? !freeN && !ownN : !freeN && ownN); continue; }
				const TeamTarget& g = At(m, x.target);
				CHECK(g.id == x.target && g.reachable && (g.owner == 1) == x.hold);
				if (x.hold) ++holds[x.target];
				else if (x.kind == PsKind::Prototype) protoPairs.insert(x.pair);
			}
			for (const auto& h : holds) CHECK(h.second == 1);
			CHECK(int(holds.size()) <= 3);
			if (n >= 4) CHECK(protoPairs.size() <= 1);
			const std::vector<TeamBot> rev(b.rbegin(), b.rend());
			for (const TeamOrder& x : PlanStickyOrders(m, rev, 1, now, ev, prev, cfg, none)) CHECK(Same(&x, Of(o, x.bot)));
			auto calm = b; for (TeamBot& x : calm) x.respawned = false;
			for (const TeamOrder& x : PlanStickyOrders(m, calm, 1, now + 5, TeamEvent::None, o, cfg, none))
				if (std::strcmp(x.reason, "spread") && std::strcmp(x.reason, "prototype") && std::strcmp(x.reason, "stalled")) CHECK(Same(&x, Of(o, x.bot)));
			prev = o;
		}
	}
	// 8b. The energy link (wb_bot_ps_tactank): the missing half comes first, and only with the flag.
	{
		TeamPlanConfig cfg; const TeamPathCost none;
		const auto pairsOn = [](const Orders& o, int id) { std::set<int> p; for (const TeamOrder& x : o) if (x.target == id && !x.hold) p.insert(x.pair); return int(p.size()); };
		auto m = Map(); At(m, 64).owner = 1;
		CHECK(pairsOn(PlanStickyOrders(m, Bots(8), 1, 100, TeamEvent::None, {}, cfg, none), 344) == 1);
		cfg.tankLink = true;
		const Orders two = PlanStickyOrders(m, Bots(8), 1, 100, TeamEvent::None, {}, cfg, none);
		CHECK(pairsOn(two, 344) == 2);
		CHECK(pairsOn(PlanStickyOrders(m, Bots(8), 1, 200, TeamEvent::None, two, cfg, none), 344) == 2);   // not spread again
		CHECK(pairsOn(PlanStickyOrders(m, Bots(4), 1, 100, TeamEvent::None, {}, cfg, none), 344) == 1);
		At(m, 64).owner = 0;
		CHECK(pairsOn(PlanStickyOrders(m, Bots(8), 1, 100, TeamEvent::None, {}, cfg, none), 344) == 1);
		At(m, 344).owner = 1; At(m, 344).quiet = 100;
		cfg.tankLink = false;
		const Orders old = PlanStickyOrders(m, Bots(3), 1, 100, TeamEvent::None, {}, cfg, none);
		CHECK(On(old, 64, false) + On(old, 316, false) == 0);   // the nearest bunker used to win
		cfg.tankLink = true;
		CHECK(On(PlanStickyOrders(m, Bots(3), 1, 100, TeamEvent::None, {}, cfg, none), 64, false) + On(PlanStickyOrders(m, Bots(3), 1, 100, TeamEvent::None, {}, cfg, none), 316, false) > 0);
		const Orders moved = PlanStickyOrders(m, Bots(3), 1, 130, TeamEvent::None, old, cfg, none);
		CHECK(On(moved, 64, false) + On(moved, 316, false) > 0);
	}
	// 9. Toy matches: most orders are carried through. The removed list-index planner took 979 points on the same seeds
	//    and dropped 5719 of its 8374 orders.
	Score sum;
	for (unsigned seed = 1; seed <= 40; ++seed)
	{
		const Score s = Play(seed);
		sum.captures += s.captures; sum.given += s.given; sum.cancelled += s.cancelled; sum.wasted += s.wasted; sum.power += s.power;
	}
	std::printf("toy match x40: captures %d, orders %d, cancelled %d, %.0f km wasted\n", sum.captures, sum.given, sum.cancelled, sum.wasted / 1000);
	Score tank;
	for (unsigned seed = 1; seed <= 40; ++seed) { const Score s = Play(seed, true); tank.captures += s.captures; tank.power += s.power; }
	std::printf("energy link: %.0f against %.0f, captures %d\n", tank.power, sum.power, tank.captures);
	CHECK(tank.power > sum.power);
	CHECK(sum.cancelled * 3 < sum.given);
	CHECK(sum.captures >= 979);
	std::printf(failures ? "BotStickyOrdersTests FAIL %d\n" : "BotStickyOrdersTests PASS\n", failures);
	return failures ? 1 : 0;
}
