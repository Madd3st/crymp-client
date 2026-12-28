"""Reconstruct Shore circle10 episodes from the first level. Never execute archive code."""
import argparse
from collections import Counter, defaultdict
from dataclasses import dataclass
import json
import math
from pathlib import Path
import random
import re
import sys

EPS = 1e-6
UNKNOWN = "unknown"
SIGNALS = ("UNSTICK failed", "LADDER failed", "SHORE EXIT", "SWIM DETOUR", "ORDER RETRY", "ORDER CONFINED")
EVENTS = ("death observed ", "PS REVIVE SEEN ", "Match participant removed ", "PS ORDER team=", "PS HOLD ", "PS OWN ",
          "RIDE approach ", "RIDE rendezvous ", "RIDE cancel ", "RIDE driving ", "RIDE passenger ", "RIDE detached ",
          "PS AREA ", "POST SCAN ", "MOVE DECISION ", "INTENT WHY ", "PATHQUERY ", "TRAP4 ", "ACTION REFUSED: jump_") + SIGNALS
FIELD = re.compile(r"(\w+)=(\([^)]+\)|[^\s,]+)")
NUMBER = re.compile(r"#(\d+)\b")


def distance(a, b):
    return math.hypot(a[0] - b[0], a[1] - b[1])


def diameter(a, b):
    return ((a[0]+b[0])/2, (a[1]+b[1])/2, distance(a, b)/2)


def through(a, b, d):
    ax, ay = a[:2]
    bx, by = b[:2]
    dx, dy = d[:2]
    den = 2*(ax*(by-dy) + bx*(dy-ay) + dx*(ay-by))
    if abs(den) < 1e-10:
        return max((diameter(a, b), diameter(a, d), diameter(b, d)), key=lambda c: c[2])
    aa, bb, dd = ax*ax+ay*ay, bx*bx+by*by, dx*dx+dy*dy
    x = (aa*(by-dy) + bb*(dy-ay) + dd*(ay-by))/den
    y = (aa*(dx-bx) + bb*(ax-dx) + dd*(bx-ax))/den
    return (x, y, math.hypot(x-ax, y-ay))


def disk(rows, left, right):
    # Same incremental minimum enclosing XY disk and seed as Shore Reference/metrics.py.
    points = [r.pos for r in rows[left:right+1]]
    random.Random(42).shuffle(points)
    c = None
    for i, a in enumerate(points):
        if c and distance(c, a) <= c[2]+EPS:
            continue
        c = (a[0], a[1], 0)
        for j, b in enumerate(points[:i]):
            if distance(c, b) <= c[2]+EPS:
                continue
            c = diameter(a, b)
            for d in points[:j]:
                if distance(c, d) > c[2]+EPS:
                    c = through(a, b, d)
    return c


@dataclass
class Sample:
    t: float
    line: int
    life: int
    pos: tuple
    speed: float
    order: dict


def circles(rows):
    """Return merged index intervals with their longest single window, and actor maximum."""
    left, peak, c = 0, 0, None
    intervals = []
    for right, r in enumerate(rows):
        if right and (r.life != rows[right-1].life or r.t - rows[right-1].t > 1):
            left, c = right, None
        if not c or distance(c, r.pos) > c[2]+EPS:
            c = disk(rows, left, right)
        if c[2] > 10+EPS:
            # Feasibility is monotone as we remove samples from the left.
            lo, hi = left+1, right
            while lo < hi:
                mid = (lo+hi)//2
                if disk(rows, mid, right)[2] <= 10+EPS:
                    hi = mid
                else:
                    lo = mid+1
            left = lo
            c = disk(rows, left, right)
        span = r.t - rows[left].t
        peak = max(peak, span)
        if span > 60:
            if intervals and left <= intervals[-1][1]:
                start, _, best = intervals[-1]
                intervals[-1] = (start, right, max(best, span))
            else:
                intervals.append((left, right, span))
    return intervals, peak


def position(value):
    xyz = tuple(map(float, value.strip("()").split(",")))
    if len(xyz) != 3 or not all(map(math.isfinite, xyz)):
        raise ValueError(f"invalid position {value}")
    return xyz


def parse(lines):
    rows, events, ownership = defaultdict(list), defaultdict(list), defaultdict(list)
    lives, orders, numbers = Counter(), {}, {}
    jumps = {}
    dead = set()
    awaiting_wave = set()
    last_wave = {}

    def close_life(actor):
        if actor not in dead:
            lives[actor] += 1
            dead.add(actor)
            awaiting_wave.add(actor)
            orders.pop(actor, None)
            jumps.pop(actor, None)

    peak = 0
    for line, text in enumerate(lines, 1):
        stamp, _, msg = text.partition(" ")
        if not stamp.replace(".", "", 1).isdigit():
            continue
        t = float(stamp)
        if peak > 600 and t < peak-60:
            break
        peak = max(peak, t)
        if "MOVE TRACE " in msg:
            tag = "MOVE"
        else:
            tag = next((name.strip() for name in EVENTS if name in msg), None)
            if not tag:
                continue
        f = {k: v.rstrip(".") for k, v in FIELD.findall(msg)}
        if tag == "PS OWN":
            ownership[int(f["target"])].append(dict(line=line, t=t, target=int(f["target"]), team=int(f["team"]),
                owned_seconds=float(f["owned"]), lost=f.get("lost"), recaptured=f.get("recaptured")))
            continue
        if tag == "MOVE" and f.get("kind") != "bot":
            continue
        key = f.get("EntityId") if tag in ("death observed", "PS REVIVE SEEN", "Match participant removed") else f.get("actor", f.get("bot"))
        if key is None:
            if tag == "MOVE":
                raise ValueError(f"missing actor on line {line}")
            continue
        actor = int(key)
        number = NUMBER.search(msg)
        if number:
            numbers[actor] = int(number[1])
        if tag == "MOVE":
            if float(f["health"]) <= 0:
                if actor not in dead:
                    events[actor].append(dict(line=line, t=t, life=lives[actor], tag="trace death"))
                    close_life(actor)
                continue
            dead.discard(actor)
            if rows[actor] and t < rows[actor][-1].t:
                break
            rows[actor].append(Sample(t, line, lives[actor], position(f["pos"]),
                                      float(f["speed"]), orders.get(actor, {})))
            continue
        if tag == "PS REVIVE SEEN":
            if actor not in awaiting_wave and last_wave.get(actor) == t:
                continue
            if actor not in awaiting_wave:
                # Missing death marker. PostUpdate may have already sampled the new
                # actor and the commander may have issued its order in this frame.
                new = orders.get(actor)
                close_life(actor)
                if new and new["t"] == t and new["reason"] == "respawn":
                    new["life"] = lives[actor]
                    orders[actor] = new
                if rows[actor] and rows[actor][-1].t == t:
                    rows[actor][-1].life = lives[actor]
                    rows[actor][-1].order = orders.get(actor, {})
            awaiting_wave.discard(actor)
            dead.discard(actor)
            last_wave[actor] = t
        event = dict(line=line, t=t, life=lives[actor], tag=tag, reason=f.get("reason", UNKNOWN))
        if tag == "Match participant removed":
            # The warm-up roster is removed at game reset, before the scoring window.
            close_life(actor)
            awaiting_wave.discard(actor)
            event["life"] = lives[actor]-1
        elif tag == "death observed":
            # A wave can happen entirely between two positive-health samples.
            close_life(actor)
            event["life"] = lives[actor]-1
        elif tag.startswith("RIDE "):
            event.update(target=int(f.get("target", 0)), vehicle=int(f.get("vehicle", 0)),
                         type={"0": "car", "1": "boat"}.get(f.get("boat"), UNKNOWN),
                         gap=float(f["gap"]) if "gap" in f else None,
                         delivered=f.get("arrived") == f.get("requested") == "1")
        elif tag == "PS AREA":
            event.update(target=int(f["target"]), role=f["role"], shape=int(f["shape"]), inside=int(f["inside"]),
                         owner=int(f["owner"]), teams=int(f["teams"]))
        elif tag == "POST SCAN":
            event.update(target=int(f["target"]), candidates=int(f.get("candidates", -1)),
                         approach=int(f.get("selectedApproach", -1)), center=int(f.get("selectedCenter", -1)),
                         baseline_approach=int(f.get("baselineApproach", -1)), baseline_center=int(f.get("baselineCenter", -1)),
                         clear_approach=int(f.get("clearApproach", -1)), clear_center=int(f.get("clearCenter", -1)))
        elif tag == "TRAP4":
            action = msg.partition("TRAP4 ")[2].split()[0]
            # Legacy step logs also record blocked probes as zero-distance steps.
            if action == "step" and "dist" in f and float(f["dist"]) == 0:
                action = "zero_step"
            event.update(action=action, fields=f)
            if action == "jump":
                jumps[actor] = event
        elif tag == "ACTION REFUSED: jump_":
            # Refusals are rate limited. A missing line never confirms takeoff.
            jump = jumps.pop(actor, None)
            if jump and jump["t"] == t and jump["life"] == lives[actor]:
                reason = msg.partition("ACTION REFUSED: ")[2].split()[0]
                jump["jump_refusal"] = dict(reason=reason, line=line)
            continue
        elif tag == "PS ORDER team=":
            event.update(target=int(f["target"]), role=f["role"], team=int(f["team"]), pair=f.get("pair"))
            orders[actor] = event
        elif tag == "PS HOLD":
            event.update(target=int(f["target"]), pos=position(f["pos"]) if f.get("pos", "none") != "none" else None)
        elif tag == "SHORE EXIT" and all(k in f for k in ("target", "pos", "step")):
            event.update(target=int(f["target"]), pos=position(f["pos"]), step=position(f["step"]))
        elif tag == "SWIM DETOUR":
            event.update(pos=f.get("pos"), leg=f.get("leg"), found=f.get("found"),
                         via=f.get("via") if f.get("found") == "1" else None)
        elif tag == "PATHQUERY":
            event.update(result=f.get("result", UNKNOWN), goal=f.get("goal"), start=f.get("start"),
                         trigger=f.get("trigger"), target=f.get("ps"), shore_retry=f.get("shoreRetry"))
        elif tag == "MOVE DECISION":
            event.update(move=f["move"], requested=f["requested"], writer=int(f["writer"]),
                         owner=int(f["owner"]), target=int(f["target"]),
                         goal=position(f["goal"]), step=position(f["step"]))
        elif tag == "INTENT WHY":
            event.update(move=f.get("move", UNKNOWN), state=f.get("state", UNKNOWN))
        events[actor].append(event)
    return rows, events, ownership, numbers


def shore_returns(samples, events):
    """Same-life retries near the previous origin after getting near the waypoint in XY."""
    result = []
    prev = None
    for e in events:
        if e["tag"] == "PS ORDER team=" and prev and e["target"] != prev["target"]:
            prev = None
        if e["tag"] != "SHORE EXIT":
            continue
        if "step" not in e:
            prev = None
            continue
        if prev and prev["target"] == e["target"] and distance(prev["pos"], e["pos"]) <= 3:
            # Steering ends at 4 s. The trace can still show arrival during the
            # rest of the 6 s probe cooldown. Keep those observations distinct.
            near = next((r for r in samples if prev["line"] < r.line < e["line"]
                         and r.t < prev["t"] + 6 and distance(r.pos, prev["step"]) <= 1), None)
            if near:
                result.append(dict(line=prev["line"], near_line=near.line, retry_line=e["line"],
                                   after_steering=near.t >= prev["t"] + 4,
                                   target=e["target"], elapsed=round(e["t"]-prev["t"], 2),
                                   retry_distance_xy=round(distance(prev["pos"], e["pos"]), 2)))
        prev = e
    return result


def evidence(rows, interval, events, ownership):
    lo, hi, best = interval
    samples = rows[lo:hi+1]
    first, last = samples[0], samples[-1]
    selected = [e for e in events if e["life"] == first.life and first.t <= e["t"] <= last.t]
    orders = {r.order["line"]: r.order for r in samples if r.order}
    orders.update((e["line"], e) for e in selected if e["tag"] == "PS ORDER team=")
    # A hold order reflects the planner's view only when issued. PS OWN is cumulative.
    holds = [dict(team=o["team"], target=o["target"], line=o["line"], t=o["t"])
             for o in orders.values() if o["role"] == "hold" and o["target"]]
    goals = {o["target"] for o in orders.values()}
    posts, paths, signals, intents = [], [], [], []
    for e in selected:
        if e["tag"] == "PS HOLD":
            post = dict(e)
            if e["pos"] and e["reason"] in ("start", "rotate"):
                t, p = e["t"], e["pos"]
                before = next((r for r in reversed(samples) if r.t <= t), None)
                post["from_over_2m"] = (distance(before.pos, p) > 2
                                       if before and t-before.t < .5 else UNKNOWN)
                hit = next((r for r in samples if t <= r.t <= t+10 and
                            r.order.get("role") == "hold" and r.order.get("target") == e["target"]
                            and distance(p, r.pos) <= 1.2 and abs(p[2]-r.pos[2]) <= 1), None)
                post["arrival"] = dict(t=hit.t, line=hit.line) if hit else None
            posts.append(post)
        elif e["tag"] == "PATHQUERY":
            paths.append(e)
        elif e["tag"] in SIGNALS:
            signals.append(e)
        elif e["tag"] == "INTENT WHY":
            intents.append(e)
    contest = [p["line"] for p in posts if p["reason"] == "capture"]
    counters = [o for target in sorted(goals) for o in ownership[target] if first.t <= o["t"] <= last.t]
    decisions = [e for e in selected if e["tag"] == "MOVE DECISION"]
    stopped = [e for e in selected if e["tag"] in ("INTENT WHY", "MOVE DECISION")
               and e["move"].split("@")[0] == "0"]
    reasons = [dict(reason=e["reason"], line=e["line"]) for e in stopped if e["reason"] != UNKNOWN]
    xy_travel = sum(distance(a.pos, b.pos) for a, b in zip(samples, samples[1:]))
    return dict(life=first.life, start=first.t, end=last.t, longest=round(best, 3),
                start_pos=first.pos, end_pos=last.pos, travel_xy=round(xy_travel, 2),
                displacement_xy=round(distance(first.pos, last.pos), 2),
                lines=[first.line, last.line], samples=len(samples),
                roles=Counter(r.order.get("role", UNKNOWN) for r in samples),
                moving_samples=sum(r.speed >= .2 for r in samples),
                orders=sorted(orders.values(), key=lambda o: o["line"]),
                owner_at_hold_order=holds or UNKNOWN, ownership_counters=counters,
                contested_lines=contest or UNKNOWN, posts=posts, signals=signals,
                shore_returns=shore_returns(samples, selected),
                path_results=Counter(p["result"] for p in paths), paths=paths,
                decisions=decisions, intents=intents, stop_command_lines=[e["line"] for e in stopped] or UNKNOWN,
                stop_cause=reasons or UNKNOWN)


def wave_orders(events, numbers, low, high):
    """Match by actor and life. The wave marker can follow a decision in the same frame."""
    waves = []
    for actor, stream in events.items():
        previous = cycle = None
        for e in stream:
            tag = e["tag"]
            if tag == "Match participant removed":
                previous = cycle = None
            elif tag in ("death observed", "trace death"):
                cycle = dict(death_line=e["line"], old_target=previous and previous["target"], old_path_lines=[])
                previous = None
            elif tag == "PS ORDER team=":
                previous = e
                if cycle is not None:
                    cycle.setdefault("order", e)
            elif tag == "MOVE DECISION" and cycle is not None:
                cycle.setdefault("decision", e)
            elif tag == "PATHQUERY" and cycle is not None and "order" not in cycle:
                if cycle["old_target"] and e.get("target") == str(cycle["old_target"]):
                    cycle["old_path_lines"].append(e["line"])
            elif tag == "PS REVIVE SEEN":
                if cycle is None or "revive_line" in cycle:
                    cycle = dict(death_line=None, old_target=None, old_path_lines=[])
                cycle.update(actor=actor, bot=numbers.get(actor), t=e["t"], revive_line=e["line"])
                if low <= e["t"] <= high:
                    # Keep collecting this life's first order and decision until the next death.
                    waves.append(cycle)

    for w in waves:
        order, move = w.pop("order", None), w.pop("decision", None)
        paired = bool(w["death_line"] and order and order["reason"] == "respawn")
        before = bool(paired and move and move["line"] < order["line"])
        w.update(order_line=order and order["line"], new_target=order and order["target"],
                 decision_line=move and move["line"], decision_target=move and move["target"],
                 paired=paired, before_order=before,
                 stale=before and move["move"] == "1" and move["target"] == w["old_target"] != order["target"])
    return dict(total=len(waves), unpaired=sum(not w["paired"] for w in waves),
                assessable=sum(w["paired"] and w["old_target"] is not None and w["decision_line"] is not None
                               for w in waves),
                no_previous=sum(w["old_target"] is None for w in waves),
                no_decision=sum(not w["decision_line"] for w in waves),
                before_order=sum(w["before_order"] for w in waves),
                stale=sum(w["stale"] for w in waves), waves=sorted(waves, key=lambda w: w["revive_line"]))


def observe_defense(a, e):
    """Keep probes, arrival decisions and commands distinct from actual field of view and movement."""
    posts, incursions = a["posts"], a["incursions"]
    tag = e["tag"]
    if tag == "POST SCAN":
        post = {k: e[k] for k in ("line", "t", "candidates", "approach", "center", "clear_approach", "clear_center",
                                  "baseline_approach", "baseline_center")}
        posts.append(dict(post, pos=None, arrived_line=None))
    elif tag == "PS HOLD" and posts and posts[-1]["t"] == e["t"] and e["reason"] != "capture":
        posts[-1].update(pos=e["pos"], reason=e["reason"])
    elif tag == "PS AREA" and e["role"] == "hold" and e["inside"] >= 0:
        # Multiple shapes report the same combined team mask at a poll.
        active = incursions and incursions[-1]["end_line"] is None
        enemy = a["team"] in (1, 2) and e["teams"] & (1 << (2-a["team"]))
        if e["owner"] == a["team"] and enemy:
            if not active:
                incursions.append(dict(line=e["line"], t=e["t"], request_line=None, command_line=None,
                                       delay_s=None, end_line=None))
        elif active:
            incursions[-1]["end_line"] = e["line"]
    elif tag == "MOVE DECISION":
        if e["reason"] == "post_arrived" and posts:
            p = posts[-1]
            if p["pos"] and not p["arrived_line"] and math.dist(p["pos"], e["goal"]) < .1:
                p["arrived_line"] = e["line"]
        if e["requested"] == "contested_return" and incursions:
            alert = incursions[-1]
            if not alert["end_line"] and not alert["command_line"]:
                alert["request_line"] = alert["request_line"] or e["line"]
                if e["reason"] == "contested_return" and e["move"] == "1":
                    alert.update(command_line=e["line"], delay_s=round(e["t"]-alert["t"], 3))


def observe_boarding(active, e):
    """Include trips that never started. Enter() alone does not confirm a seat."""
    rows = active["boarding"]
    tag = e["tag"]
    if tag in ("RIDE approach", "RIDE rendezvous"):
        if e["target"] == active["target"] and e["vehicle"]:
            rows.append(dict(t=e["t"], line=e["line"], vehicle=e["vehicle"], type=e["type"],
                             role="driver" if tag == "RIDE approach" else "passenger", wait_s=None,
                             cancel_line=None, seated_line=None, delivery_line=None, zone_line=None,
                             reason=UNKNOWN, gap=None))
        return
    if not rows:
        return
    row = rows[-1]
    if row["delivery_line"]:
        if (tag == "PS AREA" and e["target"] == active["target"] and e["role"] == active["role"]
                and e["inside"] == 1 and not row["zone_line"]):
            row["zone_line"] = e["line"]
        return
    if row["cancel_line"] or e.get("vehicle") != row["vehicle"]:
        return
    if tag == "RIDE detached":
        if e["delivered"] and e["target"] == active["target"] and row["seated_line"]:
            row["delivery_line"] = e["line"]
    elif not row["seated_line"]:
        if tag == "RIDE cancel":
            row.update(cancel_line=e["line"], reason=e["reason"], gap=e["gap"])
        elif tag == ("RIDE driving" if row["role"] == "driver" else "RIDE passenger"):
            row.update(seated_line=e["line"], type=e["type"])
        else:
            return
        row["wait_s"] = round(e["t"]-row["t"], 3)


def assignments(events, low, high):
    """Diagnostic timeline. A native entry or a dismount is not a capture credit."""
    attempts = []
    for actor, stream in events.items():
        active = None
        for e in stream:
            if e["t"] > high:
                break
            tag = e["tag"]
            order = tag == "PS ORDER team="
            if active:
                end = None
                if e["life"] != active["life"]:
                    end = UNKNOWN
                elif tag in ("death observed", "trace death"):
                    end = "death"
                elif tag == "Match participant removed":
                    end = "removed"
                elif order:
                    if (e["target"], e["role"]) == (active["target"], active["role"]) and e["reason"] != "respawn":
                        continue
                    end = "reassigned" if e["target"] else "withdrawn"
                if end:
                    active.update(outcome=end, end_line=e["line"], end=e["t"], end_reason=e.get("reason", UNKNOWN))
                    active = None
                elif tag.startswith("RIDE ") or tag == "PS AREA":
                    observe_boarding(active, e)
                if active and e.get("target") == active["target"]:
                    if active["role"] == "hold":
                        observe_defense(active, e)
                    if tag == "RIDE detached" and e["delivered"] and not active["delivery_line"]:
                        active["delivery_line"] = e["line"]
                    if tag == "PS AREA" and e["role"] == active["role"]:
                        active["area_samples"].append({k: e[k] for k in ("line", "t", "shape", "inside", "owner", "teams")})
                        if e["inside"] == 1 and not active["native_inside_line"]:
                            active["native_inside_line"] = e["line"]
                    if (tag == "MOVE DECISION" and e["requested"] in ("capture_inside", "contested_advance", "hold_inside")
                            and not active["inside_line"]):
                        active["inside_line"] = e["line"]
            if order and e["target"] and e["role"] in ("capture", "hold"):
                active = dict(actor=actor, life=e["life"], target=e["target"], role=e["role"], team=e["team"],
                              line=e["line"], start=e["t"], carried_in=e["t"] < low, outcome="open",
                              delivery_line=None, inside_line=None, native_inside_line=None, area_samples=[],
                              boarding=[], posts=[], incursions=[], end_line=None, end=None)
                attempts.append(active)
    attempts = [a for a in attempts if a["end"] is None or a["end"] >= low]
    return dict(attempts=attempts, outcomes=Counter(a["outcome"] for a in attempts))


def analyze(data, window):
    rows, events, ownership, numbers = data
    low, high = window["window"]
    actual, peaks, episodes = {}, {}, []
    for actor, full in sorted(rows.items()):
        samples = [r for r in full if low <= r.t <= high]
        if not samples:
            continue
        intervals, peak = circles(samples)
        peaks[actor] = round(peak, 3)
        if intervals:
            actual[actor] = peak
        for interval in intervals:
            detail = evidence(samples, interval, events[actor], ownership)
            episodes.append(dict(actor=actor, bot=numbers.get(actor), **detail))
    # TRAP4 can end in 12 s, independently of any circle10 episode.
    traps = sorted((dict(actor=a, bot=numbers.get(a), **e) for a, entries in events.items()
                    for e in entries if e["tag"] == "TRAP4" and low <= e["t"] <= high),
                   key=lambda e: e["line"])
    expected = matches = None
    if "circle10" in window:
        expected = {e["actor"]: e["circle10_longest"] for e in window["circle10"]}
        matches = bool(peaks) and actual.keys() == expected.keys() and all(
            abs(actual[a]-duration) < .01 for a, duration in expected.items())
    elif not peaks:
        raise ValueError("No live bot MOVE TRACE samples in this interval")
    return dict(window=[low, high], matches_reference=matches, expected=expected, trap4=traps,
                respawns=wave_orders(events, numbers, low, high), assignments=assignments(events, low, high),
                peaks=peaks, flagged=len(actual), episodes=episodes)


def report(folder):
    summary = json.loads((folder/"Metrics/Shore-01-summary.json").read_bytes())
    if any("circle10" not in w for w in summary["windows"]):
        raise ValueError(f"Missing reference circle10 in {folder}")
    trace = folder/"Logs/Shore-01-server.bots.log"
    with trace.open(encoding="utf-8", errors="replace") as stream:
        data = parse(stream)
    windows = [analyze(data, w) for w in summary["windows"]]
    if not windows:
        raise ValueError(f"No windows in {folder}")
    return dict(source=summary.get("source"), trace=str(trace), windows=windows)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archives", type=Path, nargs="+")
    parser.add_argument("--window", nargs=2, type=float, metavar=("START", "END"),
                        help="read raw server.bots.log files instead of archives, diagnostic only")
    parser.add_argument("-o", "--output", type=Path)
    args = parser.parse_args()
    if args.window and not (0 <= args.window[0] < args.window[1] < math.inf):
        parser.error("expected a nonnegative start and a later finite end")
    reports = []
    for path in args.archives:
        if args.window:
            with path.open(encoding="utf-8-sig", errors="replace") as stream:
                window = analyze(parse(stream), dict(window=args.window))
            item = dict(trace=str(path), windows=[window])
        else:
            item = report(path)
        reports.append(item)
        for w in item["windows"]:
            print(path, w["window"], "diagnostic only" if args.window else
                  f"reference match: {w['matches_reference']}", "TRAP4:", dict(Counter(e["action"] for e in w["trap4"])),
                  "jump refusals:", sum("jump_refusal" in e for e in w["trap4"]),
                  "flagged:", w["flagged"], "episodes:", len(w["episodes"]),
                  "assignments:", dict(w["assignments"]["outcomes"]),
                  "respawns:", {k: v for k, v in w["respawns"].items() if k != "waves"}, file=sys.stderr)
    output = json.dumps(reports, indent=2)
    if args.output:
        args.output.write_text(output + "\n", encoding="utf-8")
    else:
        print(output)
    return 0 if args.window or all(w["matches_reference"] for r in reports for w in r["windows"]) else 1


if __name__ == "__main__":
    sys.exit(main())
