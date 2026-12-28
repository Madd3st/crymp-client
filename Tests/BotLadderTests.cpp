#include "CryGame/Bots/BotLadder.h"
#include <cassert>
#include <cstdio>
using namespace WarsBots;

static LadderInput At(float t, float x, float y, float z, bool grounded = true, bool onLadder = false,
	bool exiting = false, bool canGrab = false)
{
	LadderInput in; in.now = t; in.feet = { x, y, z }; in.grounded = grounded; in.onLadder = onLadder;
	in.exiting = exiting; in.canGrab = canGrab;
	return in;
}

int main()
{
	const LVec a{ 0, 0, 10 }, b{ 1, 0, 20 };
	const LVec bottom{ 0.2f, 0.1f, 10.4f }, top{ 0.2f, 0.1f, 20.3f }, orientation{ 0, 1, 0 };
	{
		BotLadder L; L.Start(0,a,b,true);
		assert(L.SetNative(bottom,top,orientation));
		auto in=At(1,0,0,10.4f,true,true);
		in.ahead={7,2.7f,true,false};
		assert(L.Update(in).waiting && L.Leader()==7);
		in.now=28;
		assert(L.Update(in).waiting);
		in.now=51;
		assert(L.Update(in).fail==LadderFail::Timeout);
		L.Start(52,a,b,true);
		assert(!L.Waited() && !L.Leader());
		assert(L.SetNative(bottom,top,orientation));
		in.now=53; assert(L.Update(in).waiting);
		in.onLadder=false; in.now=54;
		assert(L.Update(in).fail==LadderFail::Lost); // a wait never masks our own fall
	}

	{
		BotLadder L; L.Start(0,a,b);
		L.Update(At(0,-.28f,.09f,10));
		assert(L.Update(At(2.1f,-.28f,.09f,10,false)).arrive==.5f);
		assert(L.Update(At(2.2f,.28f,.09f,10)).arrive==.5f);
		assert(L.Update(At(2.3f,-.28f,.09f,10)).arrive<.28f);
		assert(L.Update(At(3.2f,-.28f,.09f,10)).fail==LadderFail::NoGrab);
	}

	// 1. Native frame validation: a short/wrong ladder is rejected; the real UP edge is accepted.
	{
		BotLadder L; L.Start(0, a, b);
		assert(!L.SetNative(LVec{ 0, 0, 10 }, LVec{ 0, 0, 12 }, orientation)); // short segment
		assert(!L.SetNative(LVec{ 30, 0, 10 }, LVec{ 30, 0, 20 }, orientation)); // wrong floor
		assert(L.SetNative(bottom, top, orientation));
	}
	// 2. Approach -> Grab; no mat_ladder match never requests a grab and fails after the window.
	{
		BotLadder L; L.Start(0, a, b);
		LadderOutput o = L.Update(At(0, 0, 3, 10)); assert(o.phase == LadderPhase::Approach && o.moveTo.z == 10.f);
		o = L.Update(At(0.2f, 0, 0.5f, 10)); assert(o.phase == LadderPhase::Grab && !o.grab);
		o = L.Update(At(3.4f, 0, 0.5f, 10)); assert(o.fail == LadderFail::NoGrab && !L.Active());
	}
	// From just beyond a base the old aim points backwards. Reorient once,
	// with no forced attachment or synthetic success. Rotate the test frame too.
	for (const LVec& dest : {b, LVec{0, -1, 20}})
	{
		BotLadder L; L.Start(0, a, dest);
		const LVec feet{0.35f*dest.x, 0.35f*dest.y, 10};
		L.Update(At(0,feet.x,feet.y,feet.z));
		assert(L.GrabLook(feet,.9f).x==0 && L.GrabLook(feet,.9f).y==0);
		const LVec aim=L.GrabLook(feet,1.1f);
		assert((aim.x-feet.x)*dest.x+(aim.y-feet.y)*dest.y>1.f);
		assert(!L.Update(At(1.1f,feet.x,feet.y,feet.z)).grab);
		assert(L.Update(At(3.2f,feet.x,feet.y,feet.z)).fail==LadderFail::NoGrab);
	}
	{
		BotLadder L; L.Start(0,a,{0,0,20});
		L.Update(At(0,.35f,0,10));
		assert(L.GrabLook({.35f,0,10},2).x==0);
	}
	// motion15 #14 crossed the base on the final approach step. The first
	// retry looked back and got a native grab at the same position.
	{
		const LVec base{2116.125f,1880.625f,90.16f}, end{2117.5f,1880.6f,99.76f};
		const LVec before{2115.915f,1880.697f,90.125f}, past{2116.345f,1880.883f,90.125f};
		BotLadder L;
		L.Start(258.82f,base,end);
		L.Update(At(258.82f,before.x,before.y,before.z));
		assert(L.GrabLook(before,260.25f).x > before.x);
		assert(L.Update(At(261.02f,before.x,before.y,before.z)).arrive==.15f);
		const LVec look=L.GrabLook(past,261.51f);
		assert(look.x==base.x && look.y==base.y);
		const auto pending=L.Update(At(261.51f,past.x,past.y,past.z));
		assert(!pending.grab && pending.phase==LadderPhase::Grab && pending.arrive==.5f);
		assert(L.Update(At(262.02f,past.x,past.y,past.z)).fail==LadderFail::NoGrab);
		// Starting beyond the base still tries the baked direction.
		L.Start(263.f,base,end);
		L.Update(At(263.f,past.x,past.y,past.z));
		assert(L.GrabLook(past,265.5f).x > past.x);
	}
	// 3. Grab -> Climb; the bot keeps forward into the ladder, no sideways steer, no exit request.
	{
		BotLadder L; L.Start(0, a, b); assert(L.SetNative(bottom, top, orientation));
		L.Update(At(0, 0, 0.5f, 10));
		LadderOutput o = L.Update(At(0.2f, 0, 0.5f, 10, true, false, false, true));
		assert(o.phase == LadderPhase::Grab && o.grab);
		o = L.Update(At(0.3f, 0, 0.5f, 10, true, true));
		assert(o.phase == LadderPhase::Climb && o.climbing);
		assert(o.moveTo.y < -1.f && o.moveTo.z == 10.f);
	}
	// 4. Native top check starts eLAT_ExitTop: WaitExit stops steering, pending is not success.
	{
		BotLadder L; L.Start(0, a, b); assert(L.SetNative(bottom, top, orientation));
		L.Update(At(0, 0, 0.5f, 10)); L.Update(At(0.1f, 0, 0.5f, 10, true, true));
		LadderOutput o = L.Update(At(8.0f, 0, 0.5f, 19.5f, true, true, true));
		assert(o.phase == LadderPhase::WaitExit && !o.climbing && o.moveTo.z == 19.5f);
		o = L.Update(At(8.2f, 0, 0.5f, 19.5f, true, true, true));
		assert(o.phase == LadderPhase::WaitExit && L.Active());
	}
	// 5. Native completion: not grounded -> Settle (safe movement); grounded near the landing floor -> Done.
	{
		BotLadder L; L.Start(0, a, b); assert(L.SetNative(bottom, top, orientation));
		L.Update(At(0, 0, 0.5f, 10)); L.Update(At(0.1f, 0, 0.5f, 10, true, true));
		L.Update(At(8.0f, 0, 0.5f, 19.5f, true, true, true));
		LadderOutput o = L.Update(At(8.2f, 0.2f, 0.1f, 19.5f, false, false, false));
		assert(o.phase == LadderPhase::Settle && o.settling && o.moveTo.x == b.x);
		o = L.Update(At(8.4f, 0.5f, 0.1f, 19.5f, true, false, false));
		assert(o.phase == LadderPhase::Done && !L.Active());
	}
	// deckBrake run-03 #12. Still crossing the top at the exit deadline.
	{
		const LVec base{2116.125f,1880.625f,90.16f}, landing{2117.5f,1880.6f,99.76f};
		BotLadder L;
		auto exitAt = [](float t,float x) { return At(t,x,1880.61f,99.9f,true,true,true); };
		auto climb = [&] {
			L.Start(60.93f,base,landing);
			assert(L.SetNative(base,{base.x,base.y,100.f},orientation));
			L.Update(At(61.f,base.x,base.y,base.z,true,true));
			L.Update(At(72.59f,base.x,base.y,97.984f,true,true,true));
		};
		climb();
		L.Update(exitAt(74.98f,2116.71f));
		L.Update(exitAt(75.24f,2116.979f));
		assert(L.Update(exitAt(75.71f,2117.038f)).phase==LadderPhase::WaitExit);
		assert(L.Update(exitAt(76.f,2117.46f)).phase==LadderPhase::WaitExit);
		assert(L.Update(At(76.2f,2117.49f,1880.61f,99.75f,false)).phase==LadderPhase::Settle);
		assert(L.Update(At(76.3f,2117.49f,1880.61f,99.75f,true)).phase==LadderPhase::Done);
		climb();
		L.Update(exitAt(74.f,2117.038f));
		assert(L.Update(exitAt(75.71f,2117.039f)).fail==LadderFail::BlockedTop);
		climb();
		L.Update(exitAt(75.5f,2117.038f));
		assert(L.Update(exitAt(76.1f,2117.27f)).phase==LadderPhase::WaitExit);
		assert(L.Update(exitAt(76.61f,2117.43f)).fail==LadderFail::BlockedTop);
	}
	// 6. Blocked top: native exiting never completes -> BlockedTop (no fake ReachedEnd).
	{
		BotLadder L; L.Start(0, a, b); assert(L.SetNative(bottom, top, orientation));
		L.Update(At(0, 0, 0.5f, 10)); L.Update(At(0.1f, 0, 0.5f, 10, true, true));
		L.Update(At(8.0f, 0, 0.5f, 19.5f, true, true, true));
		LadderOutput o = L.Update(At(10.1f, 0, 0.5f, 19.5f, true, true, true));
		assert(o.phase == LadderPhase::WaitExit); // observed native exit needs ~2 s plus handoff/frame headroom
		o = L.Update(At(11.1f, 0, 0.5f, 19.5f, true, true, true));
		assert(o.fail == LadderFail::BlockedTop);

		// Native top band reached but the native ray/animation never starts the exit: real blocked top, not height success.
		BotLadder A; A.Start(0, a, b); assert(A.SetNative(bottom, top, orientation));
		A.Update(At(0, 0, 0.5f, 10)); A.Update(At(0.1f, 0, 0.5f, 10, true, true));
		LadderInput top = At(8.0f, 0, 0.5f, 19.5f, true, true, false); top.atTop = true;
		o = A.Update(top); assert(o.phase == LadderPhase::Climb);
		top.now = 10.1f; o = A.Update(top); assert(o.fail == LadderFail::BlockedTop);
	}
	// 7. Wrong floor: detached away from the landing floor -> WrongFloor; premature detach -> Lost.
	{
		BotLadder L; L.Start(0, a, b); assert(L.SetNative(bottom, top, orientation));
		L.Update(At(0, 0, 0.5f, 10)); L.Update(At(0.1f, 0, 0.5f, 10, true, true));
		L.Update(At(8.0f, 0, 0.5f, 19.5f, true, true, true));
		L.Update(At(8.2f, 5, 5, 5, false, false, false));
		LadderOutput o = L.Update(At(12.3f, 5, 5, 5, false, false, false));
		assert(o.fail == LadderFail::WrongFloor);

		BotLadder M; M.Start(0, a, b); assert(M.SetNative(bottom, top, orientation));
		M.Update(At(0, 0, 0.5f, 10)); M.Update(At(0.1f, 0, 0.5f, 10, true, true));
		o = M.Update(At(0.2f, 0, 0.5f, 10, true, false, false)); assert(o.fail == LadderFail::Lost);
	}
	// 8. Wrong native ladder -> WrongLadder; reset/cancel clears an active climb; total timeout fails.
	{
		BotLadder L; L.Start(0, a, b); L.RejectNative();
		LadderOutput o = L.Update(At(0, 0, 0.5f, 10)); assert(o.fail == LadderFail::WrongLadder);

		BotLadder M; M.Start(0, a, b); assert(M.SetNative(bottom, top, orientation));
		M.Update(At(0, 0, 0.5f, 10)); M.Update(At(0.1f, 0, 0.5f, 10, true, true));
		M.Reset(); assert(!M.Active() && M.Phase() == LadderPhase::Idle);

		BotLadder N; N.Start(0, a, b); o = N.Update(At(25.1f, 0, 3, 10)); assert(o.fail == LadderFail::Timeout);
	}
	// 9. A roof above the requested floor, a reattachment, or an unvalidated native frame cannot finish the route.
	for (int mode=0;mode<2;++mode)
	{
		BotLadder L;L.Start(0,a,b);assert(L.SetNative(bottom,top,orientation));
		L.Update(At(0,0,0.5f,10));L.Update(At(.1f,0,0.5f,10,true,true));
		L.Update(At(8,0,0.5f,19.5f,true,true,true));
		L.Update(At(8.2f,1,0,20,false,false,false));
		const auto o=L.Update(mode==0?At(8.3f,1,0,30,true):At(8.3f,1,0,20,true,true));
		assert(o.phase!=LadderPhase::Done);
	}
	{
		BotLadder L;L.Start(0,a,b);
		const auto o=L.Update(At(0,0,0,10,true,false,false,true));assert(!o.grab);
		assert(L.Update(At(.1f,0,0,10,true,true)).fail==LadderFail::WrongLadder);
	}
	// 10. An early/absent graph completion must not detach a bot still in the shaft; actual lateral egress can finish.
	assert(!NativeLadderExitPhysicalReady(LVec{0,0,17.6f},LVec{0,0,10},LVec{0,0,20}));
	assert(!NativeLadderExitPhysicalReady(LVec{0,0,19.3f},LVec{0,0,10},LVec{0,0,20}));
	assert(NativeLadderExitPhysicalReady(LVec{0,-.9f,19.3f},LVec{0,0,10},LVec{0,0,20}));

	// 11. Shore US ship lower-bay multi-bot rush & bilge-fall regression:
	//  - Single-bot ladder serialization: yield while another bot is climbing the same ref, or waiting closer to the base
	//    (tie-broken by bot number), never when on a different ref or when this bot is closer.
	assert(ShouldYieldLadderStart(4693115ull, 0.8f, 6, 4693115ull, true, false, 0.f, 2));
	assert(!ShouldYieldLadderStart(4693115ull, 0.8f, 6, 9999999ull, true, false, 0.f, 2));
	assert(ShouldYieldLadderStart(4693115ull, 3.2f, 4, 4693115ull, false, true, 1.5f, 12));
	assert(!ShouldYieldLadderStart(4693115ull, 1.5f, 12, 4693115ull, false, true, 3.2f, 4));
	assert(ShouldYieldLadderStart(4693115ull, 2.0f, 6, 4693115ull, false, true, 2.0f, 4));
	assert(!ShouldYieldLadderStart(4693115ull, 2.0f, 4, 4693115ull, false, true, 2.0f, 6));
	//  - Unattached approach/grab into bilge water or >2 m below base.z aborts as movement_state (no 25 s timeout ban).
	assert(LadderApproachInvalid(LadderPhase::Approach, false, false, true, 87.84f, 90.16f));
	assert(LadderApproachInvalid(LadderPhase::Approach, false, false, false, 87.84f, 90.16f));
	assert(LadderApproachInvalid(LadderPhase::Grab, false, false, false, 87.84f, 90.16f));
	assert(!LadderApproachInvalid(LadderPhase::Approach, false, false, false, 89.57f, 90.16f));
	assert(!LadderApproachInvalid(LadderPhase::Climb, true, false, false, 95.00f, 90.16f));
	assert(!LadderApproachInvalid(LadderPhase::Settle, false, false, false, 99.76f, 90.16f));

	// SPEC-006a: slow ladder (Shore submarine 9.5 m, 11.7 s) vs short links; link-start radius; queue slots; timeout.
	{
		const float a[3] = {2116.1f, 1880.6f, 90.25f}, b[3] = {2117.5f, 1880.6f, 99.77f}, hop[3] = {2116.1f, 1880.6f, 91.5f};
		assert(SlowLadderLink(true, a, b));
		assert(!SlowLadderLink(false, a, b));          // jumps/strength links never
		assert(!SlowLadderLink(true, a, hop));         // 1.25 m: under 2 s
		const float corner[3] = {2116.5f, 1879.7f, 90.2f}, far[3] = {2110.0f, 1880.6f, 90.2f}, deck[3] = {2116.5f, 1879.7f, 99.8f};
		assert(NearLinkStart(corner, a));             // the 07.11 memory record "to=(2116.5,1879.7,90.2)"
		assert(!NearLinkStart(far, a));
		assert(!NearLinkStart(deck, a));              // the deck above is another floor
		assert(LadderQueueOffset(1) == 2.5f && LadderQueueOffset(2) == 4.f && LadderQueueOffset(3) == 5.5f && LadderQueueOffset(7) == 5.5f);
		assert(!LadderQueueTimedOut(10.f, 34.9f) && LadderQueueTimedOut(10.f, 35.f));
	}

	std::printf("BotLadder native-frame, exit and settle tests PASS\n");
	return 0;
}
