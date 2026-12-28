"""order_report.py on a hand-made trace: one bot per outcome."""
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "Tools/OfflineCheck"))
from order_report import analyze, parse

W = "[WarsBots] "


def move(t, actor, x, health=100):
    return f"{t:.2f} {W}MOVE TRACE actor={actor} kind=bot pos=({x:.1f},0.0,0.0) health={health}"


def order(t, bot, target, reason, role="capture"):
    return f"{t:.2f} {W}PS ORDER team=1 bot={bot} target={target} kind=bunker role={role} pair=1 reason={reason} t={t:.1f}."


trace = [f"0.25 {W}PS CAPTURE dest id=7 area=1 pos=(100.0,0.0,0.0) reach=bases",
         f"0.25 {W}PS CAPTURE dest id=8 area=1 pos=(900.0,0.0,0.0) reach=bases"]
trace += [order(50, 1, 7, "start"), order(50, 2, 8, "start"), order(50, 3, 8, "start"), order(50, 4, 8, "start")]
for t in range(50, 60):
    trace += [move(t, 1, (t - 50) * 10), move(t, 2, (t - 50) * 10), move(t, 3, 0), move(t, 4, 0)]
trace += [f"60.00 {W}TACTIC actor=3 skill=elite style=x action=withdraw health=20 energy=0.0 distance=9.0",
          order(60, 2, 7, "rebalance"), order(60, 2, 7, "respawn"), f"61.00 {W}#3 death observed EntityId=3 health=0",
          order(62, 4, 8, "roster"), "70.00 end", "5.00 next level", order(6, 1, 8, "start")]

r = analyze(parse(trace, 645), 41)
team = r["teams"][1]
assert team["outcomes"] == {"open": 3, "arrived": 1, "switch:rebalance": 1, "death": 1}, team
assert team["orders"] == 3 and team["cancelled_metres"] == 90, team
assert r["withdraw"] == dict(count=1, dead_2_5s=1, no_energy=1), r["withdraw"]
assert r["window"] == [41, 70.0], r["window"]
print("PASS order report")
