"""Replay small traces through the driving range and normal match graders."""
import json
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "Tools/OfflineCheck"))
from drive96 import grade
import ride_report
from ride_report import report


TRACE = """52.0 [WarsBots] RANGE pedestrian actor=8 hp=100
52.1 [WarsBots] RANGE start actor=1 mode=3
53.0 [WarsBots] RIDE driving actor=1 vehicle=10 boat=0 remaining=180
53.1 [WarsBots] RANGE sample vehicle=10 pos=(1975,1523,101)
53.2 [WarsBots] RIDE passenger actor=2 vehicle=10 driver=1 boat=0 remaining=180
67.5 [WarsBots] RIDE brake vehicle=10 pedestrian=8 speed=8
69.7 [WarsBots] RANGE clear actor=8 vehicle=10 hp=100 gap=14.1
86.1 [WarsBots] RIDE stop vehicle=10 target=96 reason=arrived left=5.8
86.2 [WarsBots] RIDE detached actor=2 vehicle=10 target=96 arrived=1 requested=1
86.3 [WarsBots] RIDE detached actor=1 vehicle=10 target=96 arrived=1 requested=1"""


class RideReports(unittest.TestCase):
    def test_prefight_trips_are_separate_only_for_full_ps(self):
        initial = """21.72 [WarsBots] RIDE driving actor=7 vehicle=10 boat=1 remaining=63
23.00 [WarsBots] RIDE brake vehicle=10 pedestrian=8 speed=6
24.00 [WarsBots] RIDE passenger actor=8 vehicle=10 driver=7 boat=1 remaining=60
31.72 [WarsBots] Game reset: restored 14/14 bots.
"""
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            run = root / "run-01"
            (run / "Logs").mkdir(parents=True)
            log = run / "Logs/server.bots.log"
            log.write_text(initial + TRACE, encoding="utf-8")
            self.assertEqual(len(ride_report.report_run(run)["trips"]), 4)
            for full, game_map in [(False, "PS/Shore"), (True, "IA/Steelmill"), (True, "PS/Shore")]:
                (root / "match.json").write_text(json.dumps(dict(full=full, map=game_map)), encoding="utf-8-sig")
                stats = ride_report.report_run(run)
                if not (full and game_map == "PS/Shore"):
                    self.assertEqual(len(stats["trips"]), 4)
            self.assertEqual(stats["outcomes"]["boat"], {})
            self.assertEqual(stats["outcomes"]["passenger"], {"arrived": 1})
            self.assertEqual(stats["brakes"], 1)
            self.assertEqual([x["actor"] for x in stats["warmup"]["trips"]], ["7", "8"])
            self.assertEqual(stats["warmup"]["until"], 31.72)
            # No reset evidence, or only a later restart, must not truncate a real match.
            for keep in (initial.split("31.72")[0], initial.replace("31.72", "301.72")):
                log.write_text(keep + TRACE, encoding="utf-8")
                self.assertEqual(len(ride_report.report_run(run)["trips"]), 4)

    def test_restore_retries_are_not_new_rounds(self):
        log = "31.6 [WarsBots] Game reset: restored 12/14 bots, retrying the rest.\n" + TRACE
        log = log.replace("67.5 [WarsBots]", "54.7 [WarsBots] Game reset: restored 2/2 bots.\n67.5 [WarsBots]")
        stats = report(log.splitlines(), full_ps=True)
        self.assertEqual(stats["warmup"]["until"], 31.6)
        self.assertEqual(stats["outcomes"]["car"], {"arrived": 1})
        self.assertEqual(stats["outcomes"]["passenger"], {"arrived": 1})

    def test_a_later_life_cannot_complete_an_old_trip(self):
        for boundary in ("#1 death observed EntityId=1 health=0", "PS REVIVE SEEN EntityId=1 health=100",
                         "Match participant removed EntityId=1", "Game reset: restored 2/2 bots."):
            with self.subTest(boundary=boundary):
                log = TRACE.replace("67.5 [WarsBots]", "62 [WarsBots] " + boundary + "\n67.5 [WarsBots]")
                stats = report(log.splitlines())
                self.assertEqual(stats["outcomes"]["car"], {"incomplete": 1})
                self.assertEqual(stats["brakes"], 0)
                if not boundary.startswith("Game reset"):
                    self.assertEqual(stats["outcomes"]["passenger"], {"arrived": 1})
                else:
                    self.assertEqual(stats["outcomes"]["passenger"], {"incomplete": 1})

    def test_a_second_boarding_cannot_reuse_the_first_vehicle(self):
        log = TRACE.replace("67.5 [WarsBots]", "60 [WarsBots] RIDE driving actor=1 vehicle=11 boat=1 remaining=60\n67.5 [WarsBots]")
        stats = report(log.splitlines())
        self.assertEqual(stats["outcomes"]["car"], {"incomplete": 1})
        self.assertEqual(stats["outcomes"]["boat"], {"incomplete": 1})
        self.assertEqual(stats["brakes"], 0)

    def test_old_driver_cannot_claim_a_reassigned_car(self):
        log = TRACE.replace("67.5 [WarsBots]", "60 [WarsBots] RIDE driving actor=3 vehicle=10 boat=0 remaining=60\n67.5 [WarsBots]")
        stats = report(log.splitlines())
        self.assertEqual(stats["outcomes"]["car"], {"incomplete": 2})
        self.assertEqual(stats["outcomes"]["passenger"], {"arrived": 1})
        self.assertEqual([t['brakes'] for t in stats['trips']], [0, 0, 1])

    def test_boat_requires_real_travel_and_own_exit(self):
        boat = """52.1 [WarsBots] RANGE start actor=1 mode=5
53.0 [WarsBots] RIDE driving actor=1 vehicle=10 boat=1 remaining=80
53.1 [WarsBots] RANGE sample vehicle=10 pos=(2081,1872,100)
58.0 [WarsBots] RIDE launch_turn vehicle=10 target=243 initial=-0.53 alignment=0.76
67.4 [WarsBots] RANGE sample vehicle=10 pos=(2120,1809,100)
68.2 [WarsBots] RIDE stop vehicle=10 target=243 reason=arrived left=5.8
68.5 [WarsBots] RIDE detached actor=1 vehicle=10 target=243 arrived=1 requested=1"""
        self.assertEqual(grade(boat.splitlines(), 5)["status"], "pass")
        for old, new in (("actor=1 vehicle=10 target", "actor=2 vehicle=10 target"),
                         ("2120,1809", "2080,1868"), ("boat=1", "boat=0"),
                         ("target=243", "target=96"), ("arrived=1", "arrived=0"),
                         ("requested=1", "requested=0"), ("reason=arrived", "reason=stalled")):
            self.assertNotEqual(grade(boat.replace(old, new).splitlines(), 5)["status"], "pass")

    def test_driver_and_passenger(self):
        stats = report((TRACE + "\n90.0 [WarsBots] RIDE driving actor=3 vehicle=10 boat=0 remaining=80").splitlines())
        self.assertEqual(stats["outcomes"]["car"], {"arrived": 1, "incomplete": 1})
        self.assertEqual(stats["outcomes"]["passenger"], {"arrived": 1})
        self.assertEqual(stats["brakes"], 1)

    def test_yield(self):
        self.assertEqual(grade(TRACE.splitlines(), 3)["status"], "pass")
        for field, replacement in (("hp=100 gap", "hp=80 gap"), ("pedestrian=8", "pedestrian=9"),
                                   ("detached actor=1", "detached actor=5"), ("gap=14.1", "gap=1.2")):
            bad = TRACE.replace(field, replacement)
            self.assertNotEqual(grade(bad.splitlines(), 3)["status"], "pass")

    def test_orders_belong_to_driver(self):
        order = "86.1 [WarsBots] PS ORDER team=1 bot=1 target=689 role=hold reason=guard"
        lines = TRACE.replace("86.1 [WarsBots]", order + "\n86.1 [WarsBots]").replace("reason=arrived", "reason=invalid")
        self.assertEqual(report(lines.splitlines())["trips"][0]["order_at_stop"]["reason"], "guard")
        self.assertNotIn("order_at_stop", report(lines.replace("bot=1", "bot=2").splitlines())["trips"][0])

    def test_parked(self):
        parked = TRACE.replace("mode=3", "mode=4").replace("pedestrian actor=8 hp=100", "parked obstacle=1245")
        parked = parked.replace("86.1 [WarsBots]", """70.1 [WarsBots] RANGE sample vehicle=10 pos=(1976,1445,100)
70.1 [WarsBots] RANGE obstacle vehicle=10 pos=(1971,1445,100) gap=5
72.1 [WarsBots] RANGE sample vehicle=10 pos=(1976,1436,100)
72.1 [WarsBots] RANGE obstacle vehicle=10 pos=(1971,1445,100) gap=10
86.1 [WarsBots]""")
        self.assertEqual(grade(parked.splitlines(), 4)["status"], "pass")
        self.assertNotEqual(grade(parked.replace("1971,1445", "1971,1440").splitlines(), 4)["status"], "pass")


if __name__ == "__main__":
    unittest.main()
