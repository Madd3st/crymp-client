"""Do bots finish what they were told to do? Read-only report over Power Struggle traces (*.bots.log), any map.

python Tools/OfflineCheck/order_report.py <archive-or-log> [...] [--start 41] [--end 645] [--json out.json]

Order outcomes (role=capture): arrived  - within 30 m of the target before the order ended
                               death    - the bot died first
                               switch:R - the commander gave another target first (R = reason of the new order)
                               open     - still running at the end of the window (left out of the percentages)
Native entry requires an outside-to-inside edge. Presence may already be true at order start.
PS OWNER changes belong to the team only. Missing native samples are unknown.
Withdrawals: share dead within 2.5 s, and whether the suit energy was already gone.
Only the first level of a trace is read. Numbers describe one match: compare several runs per variant.
"""
import argparse
import json
import math
import re
import statistics
import sys
from itertools import groupby

import shore_episodes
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
    """Reuse the episode reader's life boundaries, native areas and actual order stream."""
    goals, withdraws, changes = {}, [], []
    deaths = defaultdict(list)
    peak = 0.0

    def trace():
        nonlocal peak
        for line in lines:
            stamp, _, msg = line.partition(" ")
            try:
                t = float(stamp)
            except ValueError:
                yield line
                continue
            if t > end or t < peak - 60:
                break
            peak = max(peak, t)
            if "PS CAPTURE dest " in msg:
                f = fields(msg)
                goals[int(f["id"])] = vector(f["pos"])
            elif "death observed" in msg:
                deaths[int(fields(msg)["EntityId"])].append(t)
            elif "TACTIC " in msg and "action=withdraw " in msg:
                f = fields(msg)
                withdraws.append((t, int(f["actor"]), float(f["energy"])))
            elif "PS OWNER " in msg:
                f = fields(msg)
                changes.append(dict(t=t, target=int(f["target"]), previous=int(f["previous"]), owner=int(f["owner"])))
            # Old order-only fixtures have no speed. Never use them for a motion verdict.
            if "MOVE TRACE " in msg and " speed=" not in msg:
                line = line.rstrip() + " speed=nan\n"
            yield line

    rows, events, _, numbers = shore_episodes.parse(trace())
    return rows, events, numbers, deaths, goals, withdraws, changes, peak


def next_death(deaths, actor, t):
    times = deaths.get(actor, [])
    i = bisect_left(times, t - 0.05)
    return times[i] if i < len(times) else math.inf


def area_history(samples):
    """Combine overlapping shapes before counting transitions. Never infer occupancy over a trace gap."""
    shapes = {}
    previous = None
    entries = []
    presence = []
    contested_exits = []
    for t, group in groupby(samples, key=lambda e: e["t"]):
        for row in group:
            shapes[row["shape"]] = row
        fresh = [x for x in shapes.values() if t-x["t"] <= 6]
        if any(x["inside"] == 1 for x in fresh):
            inside = True
        elif len(fresh) == len(shapes) and all(x["inside"] == 0 for x in fresh):
            inside = False
        else:
            inside = None
        if previous and t - previous[0] <= 6:
            if previous[1] is False and inside is True:
                entries.append(t)
            if previous[1] and previous[2] == 3 and inside is False:
                contested_exits.append(t)
        if inside:
            presence.append(t)
        previous = t, inside, row["teams"]
    return dict(observed=any(e["inside"] >= 0 for e in samples), entries=entries, presence=presence,
                contested_exits=contested_exits)


def analyze(data, start):
    rows, events, numbers, deaths, goals, withdraws, changes, peak = data
    attempts = shore_episodes.assignments(events, start, peak)["attempts"]
    teams, details = {}, []
    for team in (1, 2):
        out, lost, arrive = Counter(), [], []
        for a in attempts:
            if a["team"] != team or a["carried_in"] or a["role"] != "capture":
                continue
            actor, target = a["actor"], a["target"]
            stop = a["end_line"] or math.inf
            goal = goals.get(target)
            previous = near = None
            walked = 0.0
            for sample in rows[actor]:
                if sample.line >= stop:
                    break
                if sample.life != a["life"] or sample.line <= a["line"]:
                    continue
                if previous:
                    walked += math.dist(previous[:2], sample.pos[:2])
                previous = sample.pos
                if goal and math.dist(previous, goal) <= ARRIVE:
                    near = sample.t
                    break
            result = a["outcome"]
            if near is not None:
                result = "arrived"
                arrive.append(near - a["start"])
            elif result in ("reassigned", "withdrawn"):
                # No evidence between two assignments stamped on the same respawn tick.
                result = "open" if a["end_reason"] == "respawn" and a["end"] == a["start"] else "switch:" + a["end_reason"]
                if a["end_reason"] not in ("captured", "respawn"):
                    lost.append(walked)
            out[result] += 1
            details.append(dict(actor=actor, bot=numbers.get(actor), life=a["life"], start=a["start"], end=a["end"],
                                team=team, target=target, approach_30m=near, outcome=a["outcome"],
                                **area_history(a["area_samples"])))
        done = sum(n for k, n in out.items() if k not in ("open", "unknown", "removed"))
        own = [a for a in details if a["team"] == team]
        valid = [a for a in own if a["observed"]]
        teams[team] = dict(orders=done, outcomes=dict(out.most_common()),
                           arrived_pct=round(100 * out["arrived"] / done, 1) if done else None,
                           cancelled_pct=round(100 * len(lost) / done, 1) if done else None,
                           cancelled_metres=round(sum(lost)),
                           arrive_seconds=[round(x) for x in statistics.quantiles(arrive, n=10)][4::4]
                           if len(arrive) > 9 else None,
                           issued=len(own), area_observed=len(valid),
                           approached=sum(a["approach_30m"] is not None for a in own),
                           entered=sum(bool(a["entries"]) for a in valid) if valid else None,
                           present=sum(bool(a["presence"]) for a in valid) if valid else None,
                           contested_exits=sum(len(a["contested_exits"]) for a in valid) if valid else None)
    backs = [(next_death(deaths, a, t) - t, e) for t, a, e in withdraws if t >= start]
    return dict(window=[start, round(peak, 1)], teams=teams, attempts=details,
                owner_changes=[e for e in changes if e["t"] >= start and e["previous"] >= 0] if changes else None,
                deaths=sum(t >= start for ts in deaths.values() for t in ts),
                withdraw=dict(count=len(backs), dead_2_5s=sum(math.isfinite(d) and d <= 2.5 for d, _ in backs),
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
                print(f"  team {team}: orders {x['orders']}  within 30m {x['arrived_pct']}% entered {x['entered']} present {x['present']}  cancelled {x['cancelled_pct']}% "
                      f"({x['cancelled_metres']} m walked for nothing)  arrival p50/p90 s {x['arrive_seconds']}  {x['outcomes']}")
    if a.json:
        a.json.write_text(json.dumps(reports, indent=2) + "\n", encoding="utf-8")
    return 0


if __name__ == "__main__":
    sys.exit(main())
