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
assert team["present"] is None and r["owner_changes"] is None


def area(t, shape, inside, teams=3):
    return f"{t} {W}PS AREA actor=1 target=7 role=capture shape={shape} inside={inside} owner=0 teams={teams}"


attempt = trace[:2] + [order(50, 1, 7, "start"), move(51, 1, 70), area(51, 1, 0), area(51, 2, 0),
                      area(52, 1, 1), area(53, 1, 0), area(53, 2, 1), area(54, 2, 0),
                      f"55 {W}#1 death observed EntityId=1 health=0",
                      f"56 {W}PS OWNER target=7 previous=0 owner=1",
                      order(57, 1, 7, "respawn"), area(58, 1, 1), area(65, 1, 0)]
r = analyze(parse(attempt, 645), 41)
first, second = r["attempts"]
assert first["approach_30m"] == 51 and first["entries"] == [52] and first["presence"] == [52, 53]
assert first["contested_exits"] == [54] and first["outcome"] == "death"
assert second["entries"] == [] and second["presence"] == [58] and not second["contested_exits"]
assert second["life"] != first["life"] and r["teams"][1]["entered"] == 1 and r["teams"][1]["present"] == 2
assert r["owner_changes"] == [dict(t=56, target=7, previous=0, owner=1)]
assert analyze(parse(attempt[:6], 645), 41)["teams"][1]["present"] == 0
assert analyze(parse(trace[:3] + [area(51, 1, -1)], 645), 41)["teams"][1]["present"] is None
print("PASS order report")
