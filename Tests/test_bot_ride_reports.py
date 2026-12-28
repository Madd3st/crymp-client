"""Replay small traces through the driving range and normal match graders."""
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "Tools/OfflineCheck"))
from drive96 import grade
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
