"""Offline Shore diagnostics: no engine, archive, or game assets required."""
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "Tools/OfflineCheck"))
from shore_episodes import Sample, analyze, circles, parse, wave_orders


def sample(t, x=0, life=0):
    return Sample(t, 1, life, (x, 0, 0), 0, {})


def move(t, hp=100):
    return f"{t:.2f} [WarsBots] MOVE TRACE actor=7 kind=bot health={hp} pos=(1,2,3) speed=0"


class Episodes(unittest.TestCase):
    def test_wave_between_live_samples_breaks_circle_and_clears_order(self):
        order = "1 PS ORDER team=2 bot=7 target=344 role=capture"
        lines = [order] + [move(i) for i in range(1, 36)]
        lines += ["35.14 death observed EntityId=7 health=-10",
                  "35.18 PS REVIVE SEEN EntityId=7 health=100", move(35.25)]
        lines += [move(i) for i in range(36, 67)]
        rows, events, _, _ = parse(lines)
        self.assertEqual(circles(rows[7])[0], [])
        self.assertEqual([e["life"] for e in events[7]], [0, 0, 1])
        self.assertEqual(rows[7][35].life, 1)
        self.assertEqual(rows[7][35].order, {})

    def test_death_zero_hp_and_late_wave_are_one_transition(self):
        death = "1 death observed EntityId=7 health=-1"
        wave = "2 PS REVIVE SEEN EntityId=7 health=100"
        order = "2 PS ORDER team=2 bot=7 target=96 role=capture reason=respawn"
        for signals in [[death], [death, move(1, 0)], [move(1, 0), death], [move(1, 0)]]:
            for tick in [[order, move(2), wave], [wave, order, move(2)]]:
                rows, events, _, _ = parse([move(0)] + signals + tick + [wave, move(2.25)])
                self.assertEqual([r.life for r in rows[7]], [0, 1, 1])
                self.assertEqual(rows[7][-1].order["target"], 96)
                self.assertEqual([e["life"] for e in events[7] if e["tag"] == "death observed"],
                                 [0] if death in signals else [])
                self.assertEqual([e["life"] for e in events[7] if e["tag"] == "PS REVIVE SEEN"], [1])

    def test_revive_without_death_and_same_frame_respawn_order(self):
        lines = [move(0), "0.2 PS ORDER team=1 bot=7 target=96 role=capture reason=respawn",
                 move(.2), "0.2 PS REVIVE SEEN EntityId=7 health=100", move(.5)]
        rows = parse(lines)[0][7]
        self.assertEqual([r.life for r in rows], [0, 1, 1])
        self.assertEqual(rows[-1].order["life"], 1)

    def test_reset_does_not_carry_warmup_orders_into_match(self):
        lines = ["1 PS ORDER team=2 bot=8 target=344 role=capture reason=start",
                 "2 Match participant removed EntityId=8 (scores cleared, no channel removed).",
                 "3 PS ORDER team=2 bot=7 target=344 role=capture reason=start",
                 "4 RIDE detached actor=7 arrived=1 requested=1", move(5)]
        result = analyze(parse(lines), dict(window=[4, 6]))["assignments"]
        self.assertEqual(result["outcomes"], {"open": 1})
        self.assertEqual(result["attempts"][0]["actor"], 7)
        self.assertIsNone(result["attempts"][0]["delivery_line"])

    def test_native_shapes_are_distinct_from_intent_and_other_orders(self):
        lines = ["1 PS ORDER team=2 bot=7 target=344 role=hold reason=start", move(1),
                 "2 PS AREA actor=7 target=344 role=capture shape=330 inside=1 owner=2 teams=3",
                 "3 PS AREA actor=7 target=344 role=hold shape=330 inside=-1 owner=2 teams=3",
                 "3 PS AREA actor=7 target=344 role=hold shape=323 inside=1 owner=2 teams=3",
                 "4 PS ORDER team=2 bot=7 target=0 role=none reason=lost", move(5)]
        a, = analyze(parse(lines), dict(window=[1, 5]))["assignments"]["attempts"]
        self.assertEqual(a["outcome"], "withdrawn")
        self.assertIsNone(a["inside_line"])
        self.assertEqual(a["native_inside_line"], 5)
        self.assertEqual([(r["shape"], r["inside"]) for r in a["area_samples"]], [(330, -1), (323, 1)])

    def test_assignment_outcomes_include_prior_context_and_separate_delivery(self):
        lines = ["1 PS ORDER team=2 bot=7 target=344 role=capture reason=start",
                 "3 RIDE detached actor=7 target=344 vehicle=1 arrived=1 requested=1",
                 move(3), "4 death observed EntityId=7",
                 "5 PS REVIVE SEEN EntityId=7",
                 "5 PS ORDER team=2 bot=7 target=344 role=capture reason=respawn",
                 "6 MOVE DECISION actor=7 move=0 reason=capture_inside requested=capture_inside "
                 "writer=1 target=344 owner=1 goal=(1,2,3) step=(0,0,0)",
                 "7 PS ORDER team=2 bot=7 target=344 role=hold reason=captured",
                 "8 PS ORDER team=2 bot=7 target=96 role=capture reason=guard", move(9)]
        result = analyze(parse(lines), dict(window=[2, 8]))["assignments"]
        self.assertEqual(result["outcomes"], {"death": 1, "reassigned": 2, "open": 1})
        a, b, c, d = result["attempts"]
        self.assertTrue(a["carried_in"])
        self.assertEqual(a["delivery_line"], 2)
        self.assertIsNone(a["inside_line"])
        self.assertEqual(b["inside_line"], 7)
        self.assertIsNone(b["delivery_line"])
        self.assertEqual((a["life"], b["life"]), (0, 1))
        self.assertEqual(c["role"], "hold")
        self.assertIsNone(d["end_line"])

    def test_trap_events_do_not_require_a_minute_in_a_circle(self):
        lines = [move(0), "0.1 #12 INTENT WHY actor=7 move=1",
                 "1 TRAP4 jump actor=7 attempt=1 phase=scheduled.",
                 "1.1 TRAP4 jump_request actor=7 slot=1",
                 "3 TRAP4 step actor=7 attempt=2 dist=0.0 pos=(1,2,3).",
                 "5 TRAP4 rejected actor=7 slot=4 reason=off_mesh",
                 "7 TRAP4 step actor=7 attempt=6 dist=3.0 polyReject=4 rayReject=2",
                 "8 TRAP4 freed actor=7 attempts=6 moved=2.1",
                 "9 TRAP4 kill actor=8 attempts=6 moved=0.0", move(10)]
        result = analyze(parse(lines), dict(window=[0, 8]))
        self.assertIsNone(result["matches_reference"])
        self.assertEqual(result["flagged"], 0)
        events = result["trap4"]
        self.assertEqual([e["action"] for e in events],
                         ["jump", "jump_request", "zero_step", "rejected", "step", "freed"])
        self.assertEqual(events[2]["bot"], 12)
        self.assertEqual(events[3]["reason"], "off_mesh")
        self.assertEqual(events[4]["fields"]["rayReject"], "2")
        self.assertEqual(events[5]["fields"]["moved"], "2.1")
        self.assertEqual(events[5]["line"], 8)

    def test_only_same_actor_same_tick_refusal_is_evidence(self):
        lines = [move(0), "1 TRAP4 jump actor=7 attempt=1",
                 "1 ACTION REFUSED: jump_clearance_or_landing actor=8.",
                 "1.5 ACTION REFUSED: jump_cooldown actor=7.",
                 "5 TRAP4 jump actor=7 attempt=3", "5 TRAP4 jump_request actor=7 slot=3",
                 "5 ACTION REFUSED: jump_clearance_or_landing actor=7.", move(6)]
        events = analyze(parse(lines), dict(window=[0, 6]))["trap4"]
        self.assertNotIn("jump_refusal", events[0])
        self.assertEqual(events[1]["jump_refusal"], dict(reason="jump_clearance_or_landing", line=7))
        self.assertNotIn("jump_refusal", events[2])

    def test_no_trace_cannot_pass_reference(self):
        with self.assertRaises(ValueError):
            analyze(parse(["0 TRAP4 kill actor=7"]), dict(window=[0, 5]))

    def test_wave_line_order_and_missing_evidence(self):
        order = "PS ORDER team=1 bot=7 target=344 role=hold"
        new = "PS ORDER team=1 bot=7 target=579 role=capture reason=respawn"
        death = "#13 death observed EntityId=7 health=0"
        wave = "PS REVIVE SEEN EntityId=7 health=100 source=wave"
        move = ("MOVE DECISION actor=7 move=1 reason=capture requested=capture "
                "writer=1 target=344 owner=0 goal=(1,2,3) step=(1,2,3)")
        # The brain can run before the transition logger, even at the same timestamp.
        def check(sequence):
            _, events, _, numbers = parse(["1 " + order, "2 " + death] +
                ["3 " + s for s in sequence])
            return wave_orders(events, numbers, 3, 4)
        query = "PATHQUERY actor=7 ps=344 result=ok"
        result = check([move, wave, new, query])
        self.assertEqual(result["waves"][0]["old_path_lines"], [])
        self.assertEqual(check([wave, query, move, new])["waves"][0]["old_path_lines"], [4])
        self.assertEqual(result["stale"], 1)
        self.assertEqual(result["waves"][0]["decision_line"], 3)
        self.assertEqual(result["waves"][0]["bot"], 13)
        self.assertEqual(check([new, wave, move])["before_order"], 0)
        self.assertEqual(check([wave, move, new.replace("579", "344")])["stale"], 0)
        self.assertEqual(check([wave, move.replace("move=1", "move=0"), new])["stale"], 0)
        self.assertEqual(check([wave, move, death, new])["unpaired"], 1)
        self.assertEqual(check([wave, move, new.replace("bot=7", "bot=8")])["unpaired"], 1)
        self.assertEqual(check([wave, move, new.replace("respawn", "start")])["unpaired"], 1)
        self.assertEqual(check([wave, new])["no_decision"], 1)
        self.assertEqual(check([wave, new])["assessable"], 0)
        two = check([wave, new, death, wave, move, new])
        self.assertEqual(two["total"], 2)
        self.assertEqual(two["no_decision"], 1)
        self.assertEqual(two["waves"][1]["old_target"], 579)
        _, events, _, numbers = parse(["3 " + wave, "3 " + move, "3 " + new])
        self.assertEqual(wave_orders(events, numbers, 3, 4)["unpaired"], 1)

    def test_six_hold_samples_must_not_split_one_episode(self):
        lines = []
        for i in range(281):
            t = i*.25
            if i in (0, 137, 143):
                role = "hold" if i == 137 else "capture"
                lines.append(f"{t} [WarsBots] PS ORDER team=1 bot=7 target=344 role={role}")
            lines.append(move(t))
        data = parse(lines)
        raw = data[0][7]
        self.assertEqual(circles([r for r in raw if r.order["role"] != "hold"])[0], [])
        ref = dict(window=[0, 70], circle10=[dict(actor=7, circle10_longest=70)])
        result = analyze(data, ref)
        self.assertTrue(result["matches_reference"])
        self.assertEqual(result["episodes"][0]["roles"], {"hold": 6, "capture": 275})
        self.assertFalse(analyze(data, dict(window=[0, 70], circle10=[]))["matches_reference"])

    def test_death_gap_and_boundary(self):
        raw = [sample(i) for i in range(61)]
        self.assertEqual(circles(raw), ([], 60))
        self.assertEqual(circles(raw+[sample(61, life=1)])[0], [])
        self.assertEqual(circles(raw+[sample(61.01)])[0], [])
        self.assertEqual(circles(raw+[sample(61, x=20)])[1], 61)
        self.assertEqual(circles(raw+[sample(61, x=20.1)])[0], [])
        lines = [move(i) for i in range(71)]
        lines.insert(35, move(34.5, 0))
        self.assertEqual(circles(parse(lines)[0][7])[0], [])

    def test_actual_stop_is_distinct_from_an_overridden_hold(self):
        lines = ["0.0 MOVE DECISION actor=7 move=1 reason=override requested=post_arrived writer=12120 target=344 owner=2 goal=(1,2,3) step=(3,2,1)",
                 move(0),
                 "0.5 MOVE DECISION actor=7 move=0 reason=post_arrived requested=post_arrived writer=6436 target=344 owner=2 goal=(1,2,3) step=(0,0,0)"]
        result = analyze(parse(lines+[move(i) for i in range(1,63)]),
                         dict(window=[0, 62], circle10=[]))
        e = result["episodes"][0]
        self.assertEqual(e["stop_command_lines"], [3])
        self.assertEqual(e["stop_cause"], [{"reason": "post_arrived", "line": 3}])
        self.assertEqual(e["decisions"][0]["reason"], "override")
        self.assertEqual(e["decisions"][1]["owner"], 2)

    def test_shore_exit_needs_physical_approach_then_same_target_retry(self):
        def step(t, x, target=344):
            return f"{t} SHORE EXIT actor=7 target={target} pos=({x},0,0) step=(5,0,0)"
        def trace(t, x):
            return move(t).replace("(1,2,3)", f"({x},0,0)")
        lines = [step(0, 0), trace(0, 0), trace(1, 4.9), trace(2, 0),
                 step(3, 0.1), trace(3, 0), trace(4, 4.9), step(5, 0, 211)]
        lines.extend(trace(t, 0) for t in range(5, 65))
        def returns():
            return analyze(parse(lines), dict(window=[0, 64], circle10=[]))["episodes"][0]["shore_returns"]
        found = returns()
        self.assertEqual(len(found), 1)
        self.assertEqual((found[0]["line"], found[0]["near_line"], found[0]["retry_line"]), (1, 3, 5))
        lines[2] = trace(1, 1)
        self.assertEqual(returns(), [])
        lines[2] = trace(1, 4.9)
        lines[4] = step(3, 4)
        self.assertEqual(returns(), [])

    def test_shore_return_observed_after_control_ends(self):
        lines = ["0 SHORE EXIT actor=7 target=344 pos=(0,0,0) step=(5,0,0)"]
        lines.extend(move(t).replace("(1,2,3)", "(0,0,0)") for t in range(9))
        lines.append("8.2 SHORE EXIT actor=7 target=344 pos=(1,0,0) step=(5,0,0)")
        lines.extend(move(t).replace("(1,2,3)", "(0,0,0)") for t in range(9, 65))
        for t in (5, 6):
            lines[t+1] = move(t).replace("(1,2,3)", "(5,0,0)")
            found = analyze(parse(lines), dict(window=[0, 64], circle10=[]))["episodes"][0]["shore_returns"]
            self.assertEqual([x["after_steering"] for x in found], [True] if t == 5 else [])
            lines[t+1] = move(t).replace("(1,2,3)", "(0,0,0)")

    def test_merged_duration_is_not_peak(self):
        rows = [sample(i, i/4) for i in range(101)]
        self.assertEqual(circles(rows), ([(0, 100, 80)], 80))

    def test_evidence_has_lines_and_does_not_infer_ownership_from_seconds(self):
        lines = ["0.0 PS ORDER team=1 bot=7 target=344 role=hold",
                 "0.0 #13 PS HOLD bot=7 target=344 pos=(1,2,3) reason=start",
                 "0.0 PS OWN team=1 target=344 owned=1",
                 "0.0 PS HOLD bot=7 target=344 pos=(1,2,3) reason=capture",
                 "0.0 PATHQUERY actor=7 result=partial",
                 "0.0 UNSTICK failed actor=7.",
                 "0.0 SWIM DETOUR actor=7 found=1 pos=(1,2,3) leg=14.0 via=(15,2,3)"]
        result = analyze(parse(lines+[move(i) for i in range(62)]),
                         dict(window=[0, 61], circle10=[]))
        e = result["episodes"][0]
        self.assertEqual(e["posts"][0]["arrival"]["line"], 8)
        self.assertEqual(e["contested_lines"], [4])
        self.assertEqual(e["path_results"], {"partial": 1})
        self.assertEqual(e["signals"][0]["line"], 6)
        self.assertEqual(e["signals"][1]["via"], "(15,2,3)")
        self.assertEqual(e["owner_at_hold_order"][0]["line"], 1)
        self.assertEqual(e["ownership_counters"][0]["owned_seconds"], 1)
        self.assertEqual(e["stop_cause"], "unknown")


if __name__ == "__main__":
    unittest.main()
