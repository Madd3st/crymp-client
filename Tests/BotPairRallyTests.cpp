#include "CryGame/Bots/BotPairRally.h"
#include <cassert>
#include <cstdio>
using namespace WarsBots;

static RallyView View(float mine, float mates, float gap) { RallyView v; v.target = 7; v.enemyPoint = v.mate = true; v.mine = mine; v.mates = mates; v.gap = gap; return v; }

int main()
{
	{ // the partner comes: wait until it is here, once per target
		BotPairRally r; float gap = 120, t = 10;
		assert(r.Update(t, View(70, 190, gap)));
		while (gap > 25) { t += .5f; gap -= 4; assert(r.Update(t, View(70, 70 + gap, gap))); }
		assert(!r.Update(t + .5f, View(70, 88, 18)) && r.End() == RallyEnd::Joined && !r.Waiting());
		assert(!r.Update(t + 1, View(70, 190, 120)) && r.End() == RallyEnd::None);
		RallyView other = View(70, 190, 120); other.target = 8;
		assert(r.Update(t + 2, other));
		r.Reset(); assert(r.Update(t + 3, other));
	}
	{ // the partner stands or walks away: go alone
		BotPairRally r; assert(r.Update(0, View(60, 130, 70)));
		float t = 0; while (r.Update(t += .5f, View(60, 130, 70))) assert(t < 5);
		assert(r.End() == RallyEnd::Stopped && t > 4);
	}
	{ // dead or reassigned partner, or the point changed hands
		BotPairRally r; RallyView v = View(60, 130, 70);
		assert(r.Update(0, v)); v.mate = false; assert(!r.Update(.5f, v) && r.End() == RallyEnd::Gone);
		r.Reset(); v.mate = true; assert(r.Update(1, v)); v.enemyPoint = false; assert(!r.Update(1.5f, v) && r.End() == RallyEnd::Gone);
	}
	{ // a fight interrupts the wait: the pause is not counted as a partner standing still
		BotPairRally r; assert(r.Update(0, View(60, 130, 70)) && r.Update(20, View(60, 130, 70)) && r.Update(20.5f, View(60, 125, 64)));
	}
	// no wait: neutral point, no partner, partner in front, near or too far, too close to the point, still far from it
	RallyView n = View(60, 130, 70); n.enemyPoint = false; assert(!BotPairRally().Update(0, n));
	n = View(60, 130, 70); n.mate = false; assert(!BotPairRally().Update(0, n));
	assert(!BotPairRally().Update(0, View(60, 50, 70)) && !BotPairRally().Update(0, View(60, 85, 28)) && !BotPairRally().Update(0, View(60, 230, 180)));
	assert(!BotPairRally().Update(0, View(40, 130, 90)) && !BotPairRally().Update(0, View(100, 200, 100)));
	std::puts("BotPairRallyTests PASS");
}
