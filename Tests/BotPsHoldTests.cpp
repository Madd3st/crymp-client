// SPEC-005b (wb_bot_ps_hold): defender position choice, engine-free. Rays and navmesh are mocked as candidate fields.
#include "CryGame/Bots/BotPsHold.h"
#include <cmath>
#include <cstdio>
#include <string>

using namespace WarsBots;

static int failures = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); ++failures; } } while (0)

static HoldCandidate C(float x, float y, float z, bool cover, bool sees, float path = 18.f)
{ HoldCandidate c; c.x = x; c.y = y; c.z = z; c.onMesh = true; c.path = path; c.cover = cover; c.seesCenter = sees; return c; }

int main()
{
    // Shore-03 at t=400. Two attackers at opposite entrances, one actor inside.
    CHECK(CaptureAdvance(true, -8.764f, 4.161f, .032f));
    CHECK(CaptureAdvance(true, 9.171f, -.268f, .036f));
    CHECK(!CaptureAdvance(true, .147f, -.98f, .033f));
    CHECK(!CaptureAdvance(false, -8.764f, 4.161f, .032f));
    // Shore #11 returned to capture after ~3 s even though the last contact was still across the room.
    CHECK(SearchLastContact(true,3.1f,8.6f*8.6f));
    CHECK(!SearchLastContact(false,3.1f,8.6f*8.6f));
    CHECK(!SearchLastContact(true,3.1f,1.f));
    CHECK(!SearchLastContact(true,3.1f,30.f*30.f));
    CHECK(!SearchLastContact(true,5.1f,64.f));
    CHECK(SearchLastContact(false,2.f,64.f));
	const HoldConfig cfg;
	const HoldApproach east = MakeApproach(0, 0, 200, 0);   // enemy to +x
	CHECK(east.valid && std::fabs(east.x - 1.f) < 1e-5f);
	CHECK(!MakeApproach(5, 5, 5.1f, 5).valid);

	// e57447ac #14: the only two accepted posts on successive scans
	// were on the same bearing and just 2.5 m apart.
	{
		const HoldApproach south = MakeApproach(0,0,20,-200);
		const auto probes=RotationProbes(south,cfg,-5.74f,-13.81f);
		CHECK(probes.size()==2);
		for(float angle:probes)
		{
			const float x=cfg.ringMax*std::cos(angle), y=cfg.ringMax*std::sin(angle);
			CHECK(InSector(0,0,south,x,y,cfg.sectorDeg));
			CHECK(std::hypot(x+5.74f,y+13.81f)>=cfg.spacing);
			for(float a:SectorDirections(south,cfg.sectorDeg))
				CHECK(std::cos(angle-a)<.999f);
		}
		CHECK(RotationProbes(HoldApproach(),cfg,0,0).empty());
		CHECK(RotationProbes(east,cfg,15,0).empty());
	}

	// sector +-45 deg
	CHECK(InSector(0, 0, east, 17, 0, 45));
	CHECK(InSector(0, 0, east, 12, 12, 45));        // exactly 45 deg
	CHECK(!InSector(0, 0, east, 10, 14, 45));       // ~54 deg
	CHECK(!InSector(0, 0, east, -17, 0, 45));       // behind the centre
	CHECK(InSector(0, 0, HoldApproach(), -17, 0, 45)); // no approach known: any direction
	// 16 directions: 0, +-22.5, +-45 pass
	CHECK(SectorDirections(east, 45).size() == 5);
	CHECK(SectorDirections(HoldApproach(), 45).size() == 16);

	// score: cover +3, up +1/m to +5, sees centre +2
	CHECK(HoldScore(C(17, 0, 0, true, true), 0) == 5);
	CHECK(HoldScore(C(17, 0, 3.4f, false, false), 0) == 3);
	CHECK(HoldScore(C(17, 0, 9, true, true), 0) == 10);
	CHECK(HoldScore(C(17, 0, -2, false, true), 0) == 2);

	const std::vector<HoldPos> nobody;
	// best score in the sector and on the ring wins; outside ring / sector / path / mesh are never picked
	{
		std::vector<HoldCandidate> c = {
			C(17, 0, 0, false, true),          // 2
			C(16, 4, 0, true, true),           // 5  <- best
			C(-17, 0, 6, true, true),          // behind: excluded despite 10
			C(8, 0, 0, true, true),            // inside the ring (8 m)
			C(30, 0, 0, true, true),           // outside the ring
			C(17, -3, 0, true, true, 60.f),    // path 60 m > 35
		};
		HoldCandidate off = C(18, 1, 0, true, true); off.onMesh = false; c.push_back(off);
		CHECK(PickHold(c, 0, 0, 0, east, false, nobody, cfg) == 1);
		// nothing valid -> -1 (the caller falls back to standing inside the zone)
		std::vector<HoldCandidate> bad = {C(-17, 0, 0, true, true), C(5, 0, 0, true, true)};
		CHECK(PickHold(bad, 0, 0, 0, east, false, nobody, cfg) == -1);
		CHECK(PickHold({}, 0, 0, 0, east, false, nobody, cfg) == -1);
	}
	// Shore 31249f5a, west sector, relative to the prototype centre.
	{
		const HoldApproach west = MakeApproach(0,0,-200,0);
		const HoldPos a{-13.8f,-5.7f,-.9f}, b{-13.8f,5.8f,-.7f};
		std::vector<HoldCandidate> posts = {C(a.x,a.y,a.z,false,false),
			C(b.x,b.y,b.z,false,false), C(-14,14,-1,false,false)};
		HoldHistory history;
		CHECK(PickHold(posts,0,0,0,west,false,nobody,cfg,&b)==0);
		history.Leave(a,posts[1],cfg.spacing);
		history.Leave(b,posts[1],cfg.spacing);
		CHECK(PickHold(posts,0,0,0,west,false,nobody,cfg,&b,&history)==2);
		posts[0].cover=true;
		CHECK(PickHold(posts,0,0,0,west,false,nobody,cfg,&b,&history)==0);
		posts[0].cover=false;
		posts[2].onMesh=false;
		CHECK(PickHold(posts,0,0,0,west,false,nobody,cfg,&b,&history)==0);
	}
    // trafficEB #8: A-B-A on two posts 6.5 m apart used to suppress
    // both edge probes, even though neither post saw the centre.
    {
        HoldHistory history;
        HoldPos a{-6.6f,-16.2f,-1.f}, b{-13.f,-15.1f,-1.f};
        auto first=C(a.x,a.y,a.z,false,false), second=C(b.x,b.y,b.z,false,false);
        CHECK(!history.NeedsAlternate(b,first,cfg.spacing));
        history.Leave(a,second,cfg.spacing);
        CHECK(history.NeedsAlternate(b,first,cfg.spacing));
        CHECK(history.NeedsAlternate(b,second,cfg.spacing));
        CHECK(!history.NeedsAlternate(b,C(2.f,-18.f,0.f,false,false),cfg.spacing));
    }
	// 4b90fef3 #13 rotated A-B-C-A at 344. Offer a fourth equivalent post.
	{
		const HoldApproach west = MakeApproach(0,0,-200,0);
		const HoldPos a{-15,0,-.2f}, b{-18.5f,-7.6f,-1}, c{-12.4f,12.4f,-1};
		HoldHistory history;
		history.Leave(a,C(b.x,b.y,b.z,false,false),cfg.spacing);
		history.Leave(b,C(c.x,c.y,c.z,false,false),cfg.spacing);
		std::vector<HoldCandidate> posts = {
			C(a.x,a.y,a.z,false,false), C(-19,5,-1,false,false)};
		CHECK(PickHold(posts,0,0,0,west,false,nobody,cfg,&c,&history)==1);
		posts[0].seesApproach=true;
		CHECK(PickHold(posts,0,0,0,west,false,nobody,cfg,&c,&history)==0);
		posts[0].seesApproach=false;
		posts[1].onMesh=false;
		CHECK(PickHold(posts,0,0,0,west,false,nobody,cfg,&c,&history)==0);
	}
	// 32193a86: #13 covered adjacent bearings even with the opposite
	// flank available. Both posts are valid and have the same utility.
	{
		const HoldApproach west = MakeApproach(0,0,-200,0);
		const HoldPos current{-13.8f,5.8f,-.7f};
		std::vector<HoldCandidate> options = {
			C(-13.8f,-5.7f,-.9f,false,false), C(-14.f,-14.f,-1.f,false,false)};
		CHECK(PickHold(options,0,0,0,west,false,nobody,cfg,&current)==1);
		CHECK(PickHold(options,0,0,0,west,false,nobody,cfg)==0);
		HoldHistory history;
		history.Leave({-14.f,-14.f,-1.f},options[0],cfg.spacing);
		CHECK(PickHold(options,0,0,0,west,false,nobody,cfg,&current,&history)==0);
		options[0].cover=true;
		CHECK(PickHold(options,0,0,0,west,false,nobody,cfg,&current)==0);
	}
	// Equally useful posts: prefer a clear approach to staring at a wall.
	{
		std::vector<HoldCandidate> options = {C(15,0,0,false,false), C(16,7,0,false,false)};
		options[1].seesApproach=true;
		CHECK(PickHold(options,0,0,0,east,false,nobody,cfg)==1);
		options[0].seesCenter=true;
		CHECK(PickHold(options,0,0,0,east,false,nobody,cfg)==0);
		options[0].seesCenter=false;
		options[1].onMesh=false;
		CHECK(PickHold(options,0,0,0,east,false,nobody,cfg)==0);
	}
	// Both alternatives leave the current post. Returning to the earlier flank
	// preserves a clear approach. A never-used post has no sight line.
	{
		const HoldPos old{15,0,0};
		std::vector<HoldCandidate> c = {C(16,7,0,false,false), C(16,-7,0,false,false)};
		c[0].seesApproach=true;
		HoldHistory h;
		h.Leave({16,7,0},C(15,0,0,false,false),cfg.spacing);
		HoldConfig patrol=cfg;
		patrol.approachBeforeHistory=true;
		CHECK(PickHold(c,0,0,0,east,false,nobody,cfg,&old,&h)==1);
		CHECK(PickHold(c,0,0,0,east,false,nobody,patrol,&old,&h)==0);
		c[1].seesApproach=true;
		CHECK(PickHold(c,0,0,0,east,false,nobody,patrol,&old,&h)==1);
		c[1].seesApproach=false;
		c[1].seesCenter=true;
		CHECK(PickHold(c,0,0,0,east,false,nobody,patrol,&old,&h)==1);
		c[1].seesCenter=false;
		c[0].path=50;
		CHECK(PickHold(c,0,0,0,east,false,nobody,patrol,&old,&h)==1);
	}
	// Rotation breaks ties without sacrificing cover or inventing a position.
	{
		const HoldPos old{15,0,0};
		std::vector<HoldCandidate> c = {C(15,0,0,false,false), C(16,7,0,false,false)};
		CHECK(PickHold(c,0,0,0,east,false,nobody,cfg,&old)==1);
		c[0].cover=true;
		CHECK(PickHold(c,0,0,0,east,false,nobody,cfg,&old)==0);
		c.resize(1);
		CHECK(PickHold(c,0,0,0,east,false,nobody,cfg,&old)==0);
	}
	// tie: closer to the centre
	{
		std::vector<HoldCandidate> c = {C(19.5f, 0, 0, true, true), C(15.5f, 1, 0, true, true)};
		CHECK(PickHold(c, 0, 0, 0, east, false, nobody, cfg) == 1);
	}
	// p. 4 energy: a >= 2 m higher candidate wins over a better-scored low one; without energy the score wins
	{
		std::vector<HoldCandidate> c = {C(17, 0, 0, true, true) /*5*/, C(16, 3, 2.5f, false, false) /*2*/};
		CHECK(PickHold(c, 0, 0, 0, east, true, nobody, cfg) == 1);
		CHECK(PickHold(c, 0, 0, 0, east, false, nobody, cfg) == 0);
		std::vector<HoldCandidate> low = {C(17, 0, 0, true, true), C(16, 3, 1.5f, false, false)};   // 1.5 m: not "high"
		CHECK(PickHold(low, 0, 0, 0, east, true, nobody, cfg) == 0);
		// among high ones the score decides
		std::vector<HoldCandidate> hi = {C(17, 0, 2.2f, false, false), C(16, 3, 4.f, true, true)};
		CHECK(PickHold(hi, 0, 0, 0, east, true, nobody, cfg) == 1);
	}
	// p. 3 spacing: not within 6 m of another defender
	{
		std::vector<HoldCandidate> c = {C(16, 4, 0, true, true), C(17, -5, 0, false, true)};
		const std::vector<HoldPos> other = {HoldPos{15.f, 6.f, 0.f}};
		CHECK(PickHold(c, 0, 0, 0, east, false, other, cfg) == 1);
	}
	// p. 5 timing: period 20..40 s, a hit re-picks at once, no ping-pong without a hit
	{
		CHECK(std::fabs(HoldPeriod(0.f) - 20.f) < 1e-4f && std::fabs(HoldPeriod(1.f) - 40.f) < 1e-4f);
		CHECK(std::fabs(HoldPeriod(-3.f) - 20.f) < 1e-4f && std::fabs(HoldPeriod(7.f) - 40.f) < 1e-4f);
		HoldTimer t;
		CHECK(t.Due(0.f, -1e9f) == HoldReason::Start);
		t.Assign(10.f, HoldPeriod(0.5f));   // 30 s
		int changes = 0;
		for (float now = 10.f; now < 39.9f; now += 0.25f) if (t.Due(now, -1e9f) != HoldReason::None) ++changes;
		CHECK(changes == 0);
		CHECK(t.Due(40.f, -1e9f) == HoldReason::Rotate);
		t.Assign(40.f, 20.f);
		CHECK(t.Due(41.f, 41.f) == HoldReason::Hit);
		t.Assign(41.f, 20.f);
		CHECK(t.Due(42.f, 41.f) == HoldReason::None);   // the same hit does not re-pick twice
		CHECK(t.Due(45.f, 44.f) == HoldReason::Hit);
		CHECK(t.Due(45.5f, 44.f) == HoldReason::None);
		t.Reset(); CHECK(t.Due(50.f, 44.f) == HoldReason::Start);
		// property: over 600 s without hits at most one change per 20 s
		HoldTimer p; float last = -100.f; unsigned seed = 7u; int bad = 0;
		for (float now = 0.f; now < 600.f; now += 0.1f)
		{
			const HoldReason r = p.Due(now, -1e9f);
			if (r == HoldReason::None) continue;
			if (r != HoldReason::Start && now - last < 20.f - 1e-3f) ++bad;
			seed = seed * 1103515245u + 12345u; p.Assign(now, HoldPeriod(float((seed >> 16) & 0x7fff) / 32767.f)); last = now;
		}
		CHECK(bad == 0);
	}
	CHECK(std::string(HoldReasonName(HoldReason::Capture)) == "capture");
	// Codex #44: arrival is 3D - same XY 3 m below/above is not on the position; one floor with a snap offset is
	{
		CHECK(!HoldArrived(0.f, 0.f, 3.f));
		CHECK(!HoldArrived(0.f, 0.f, -3.f));
		CHECK(!HoldArrived(1.3f, 0.f, 0.f));
		CHECK(HoldArrived(0.5f, 0.6f, 0.4f));
		CHECK(HoldArrived(0.f, 0.f, -0.9f));
	}
	std::printf(failures ? "BotPsHoldTests FAIL %d\n" : "BotPsHoldTests PASS\n", failures);
	return failures ? 1 : 0;
}
