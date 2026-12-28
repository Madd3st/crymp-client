"""Do bots finish what they were told to do? Read-only report over Power Struggle traces (*.bots.log), any map.

python Tools/OfflineCheck/order_report.py <archive-or-log> [...] [--start 41] [--end 645] [--json out.json]

Order outcomes (role=capture): arrived  - within 30 m of the target before the order ended
                               death    - the bot died first
                               switch:R - the commander gave another target first (R = reason of the new order)
                               open     - still running at the end of the window (left out of the percentages)
Withdrawals: share dead within 2.5 s, and whether the suit energy was already gone.
Only the first level of a trace is read. Numbers describe one match: compare several runs per variant.
"""
import argparse
import json
import math
import re
import statistics
import sys
from bisect import bisect_left
from collections import Counter, defaultdict
from pathlib import Path

FIELD = re.compile(r"(\w+)=(\([^)]*\)|[^\s,]+)")
ARRIVE = 30.0


def fields(text):
    return {k: v.rstrip(".") for k, v in FIELD.findall(text)}


def vector(text):
    return tuple(map(float, text.strip("()").split(",")))


def parse(lines, end):
    moves, orders, deaths, goals, withdraws = defaultdict(list), defaultdict(list), defaultdict(list), {}, []
    peak = 0.0
    for line in lines:
        stamp, _, msg = line.partition(" ")
        try:
            t = float(stamp)
        except ValueError:
            continue
        if t > end or t < peak - 60:  # window over, or the clock restarted with the next level
            break
        peak = max(peak, t)
        if "MOVE TRACE " in msg:
            f = fields(msg)
            if f.get("kind") == "bot":
                moves[int(f["actor"])].append((t, vector(f["pos"]), float(f["health"])))
        elif "PS ORDER team=" in msg and " bot=" in msg:
            f = fields(msg)
            orders[int(f["bot"])].append(dict(t=t, team=int(f["team"]), target=int(f["target"]), kind=f["kind"],
                                              role=f["role"], reason=f["reason"]))
        elif "PS CAPTURE dest " in msg:
            f = fields(msg)
            goals[int(f["id"])] = vector(f["pos"])
        elif "death observed" in msg:
            deaths[int(fields(msg)["EntityId"])].append(t)
        elif "TACTIC " in msg and "action=withdraw " in msg:
            f = fields(msg)
            withdraws.append((t, int(f["actor"]), float(f["energy"])))
    return moves, orders, deaths, goals, withdraws, peak


def next_death(deaths, actor, t):
    times = deaths.get(actor, [])
    i = bisect_left(times, t - 0.05)
    return times[i] if i < len(times) else math.inf


def follow(order, later, track, death, goal):
    """Outcome, walked XY metres and seconds to arrival of one capture order.

    The commander may re-issue the same target (a respawn, a new pair): that is still the same task.
    """
    new = next((o for o in later if o["target"] != order["target"] or o["role"] != order["role"]), None)
    stop = min(new["t"] if new else math.inf, death)
    walked, last = 0.0, None
    for t, pos, health in track:
        if t < order["t"] or health <= 0:
            continue
        if t > stop:
            break
        if last:
            walked += math.dist(last[:2], pos[:2])
        last = pos
        if math.dist(pos, goal) <= ARRIVE:
            return "arrived", walked, t - order["t"]
    if death <= stop and death < math.inf:
        return "death", walked, None
    return ("switch:" + new["reason"] if new else "open"), walked, None


def analyze(data, start):
    moves, orders, deaths, goals, withdraws, peak = data
    teams = {}
    for team in (1, 2):
        out, lost, arrive = Counter(), [], []
        for actor, stream in orders.items():
            for i, o in enumerate(stream):
                if o["team"] != team or o["t"] < start or o["role"] != "capture" or o["target"] not in goals:
                    continue
                before = stream[i - 1] if i else None
                if before and before["target"] == o["target"] and before["role"] == o["role"] and o["reason"] != "respawn":
                    continue
                result, walked, took = follow(o, stream[i + 1:], moves[actor], next_death(deaths, actor, o["t"]),
                                              goals[o["target"]])
                out[result] += 1
                if result.startswith("switch:") and result != "switch:captured":
                    lost.append(walked)
                if took is not None:
                    arrive.append(took)
        done = sum(n for k, n in out.items() if k != "open")
        teams[team] = dict(orders=done, outcomes=dict(out.most_common()),
                           arrived_pct=round(100 * out["arrived"] / done, 1) if done else None,
                           cancelled_pct=round(100 * len(lost) / done, 1) if done else None,
                           cancelled_metres=round(sum(lost)),
                           arrive_seconds=[round(x) for x in statistics.quantiles(arrive, n=10)][4::4]
                           if len(arrive) > 9 else None)
    backs = [(next_death(deaths, a, t) - t, e) for t, a, e in withdraws if t >= start]
    return dict(window=[start, round(peak, 1)], teams=teams,
                deaths=sum(t >= start for ts in deaths.values() for t in ts),
                withdraw=dict(count=len(backs), dead_2_5s=sum(d <= 2.5 for d, _ in backs),
                              no_energy=sum(e < 5 for _, e in backs)))


def logs(path):
    if path.is_file():
        return [path]
    return sorted((path / "Logs").glob("*.bots.log")) or sorted(path.glob("*.bots.log"))


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("paths", type=Path, nargs="+")
    p.add_argument("--start", type=float, default=41)
    p.add_argument("--end", type=float, default=645)
    p.add_argument("--json", type=Path)
    a = p.parse_args()
    reports = []
    for path in a.paths:
        found = logs(path)
        if not found:
            print(f"no *.bots.log in {path}", file=sys.stderr)
            return 1
        for log in found:
            with log.open(encoding="utf-8", errors="replace") as stream:
                r = dict(log=str(log), **analyze(parse(stream, a.end), a.start))
            reports.append(r)
            print(log.parent.parent.name, log.name, r["window"], "deaths", r["deaths"], "withdraw", r["withdraw"])
            for team, x in r["teams"].items():
                print(f"  team {team}: orders {x['orders']}  arrived {x['arrived_pct']}%  cancelled {x['cancelled_pct']}% "
                      f"({x['cancelled_metres']} m walked for nothing)  arrival p50/p90 s {x['arrive_seconds']}  {x['outcomes']}")
    if a.json:
        a.json.write_text(json.dumps(reports, indent=2) + "\n", encoding="utf-8")
    return 0


if __name__ == "__main__":
    sys.exit(main())
