"""Offline Shore diagnostics: no engine, archive, or game assets required."""
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "Tools/OfflineCheck"))
from shore_episodes import Sample, analyze, circles, parse


def sample(t, x=0, life=0):
    return Sample(t, 1, life, (x, 0, 0), 0, {})


def move(t, hp=100):
    return f"{t:.2f} [WarsBots] MOVE TRACE actor=7 kind=bot health={hp} pos=(1,2,3) speed=0"


class Episodes(unittest.TestCase):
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
