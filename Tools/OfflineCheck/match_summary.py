"""One local page per run-set. The server owns the game result; traces explain decisions only."""
import argparse
import json
from pathlib import Path
import re

import order_report
import shore_episodes

UNKNOWN = "неизвестно"
NATIVE = re.compile(r"\[WarsBots\] PS RESULT winner=([012]) reason=([12]) hq1=(\S+) hq2=(\S+)")


def read(path):
    return json.loads(path.read_text(encoding="utf-8-sig"))


def result(execution, full):
    if execution.get("problem"):
        return "error", "сбой сервера или прогона", None
    match = NATIVE.fullmatch(execution.get("native") or "")
    if not match:
        return ("incomplete", UNKNOWN, None) if full else ("window", "контрольное окно", None)
    winner, reason, left, right = match.groups()
    if winner == "0" and reason != "2":
        return "incomplete", UNKNOWN, None
    hp = [float(x) if re.fullmatch(r"\d+(?:\.\d+)?", x) else None for x in (left, right)]
    cause = "разрушение штаба" if reason == "1" else "время"
    text = "ничья" if winner == "0" else "победа команды " + winner
    return ("draw" if winner == "0" else "win"), text + " · " + cause, hp


def inspect(root, run, cfg):
    ex = read(run / "execution.json") if (run / "execution.json").exists() else {}
    state, label, hp = result(ex, cfg.get("full"))
    if not ex:
        state, label = "incomplete", UNKNOWN
    record = dict(map=cfg["map"], run=run.name, state=state, label=label, hp=hp, seconds=ex.get("elapsed"),
                  speed=cfg.get("speed", 1), measured_speed=ex.get("measured_speed"), parallel=cfg.get("parallel", 1),
                  error=ex.get("problem"), sha=(cfg.get("ci") or {}).get("sha"), episodes=[],
                  profile=[cfg["map"], cfg.get("bots"), cfg.get("seconds"), cfg.get("full"),
                           {k:v for k,v in cfg["settings"].items() if k != "sv_port"}])
    trace = run / "Logs/server.bots.log"
    if not trace.exists() or state in ("error", "incomplete"):
        return record
    high = ex["elapsed"]
    with trace.open(encoding="utf-8", errors="replace") as stream:
        parsed = shore_episodes.parse(stream)
    samples, _, _, numbers = parsed
    if not any(r.t >= 41 for rows in samples.values() for r in rows):
        return record
    report = shore_episodes.analyze(parsed, {"window": [41, high]})
    for e in report["episodes"]:
        roles = e["roles"]
        cause = "в круге 10 м"
        if roles.get("hold") == e["samples"]:
            cause += ", приказ обороны"
        elif e["moving_samples"] > e["samples"] / 2:
            cause += ", двигался"
        else:
            cause += ", мало движения"
        record["episodes"].append(dict(t=e["start"], bot=e["bot"] or e["actor"],
                                       duration=e["longest"], cause=cause))
    record["circles"] = len(record["episodes"])
    if cfg["map"].startswith("PS/"):
        with trace.open(encoding="utf-8", errors="replace") as stream:
            orders = order_report.analyze(order_report.parse(stream, high), 41)
        sides = list(orders["teams"].values())
        record["issued"] = sum(x["issued"] for x in sides)
        record["observed"] = sum(x["area_observed"] for x in sides)
        record["approach"] = sum(x["approached"] for x in sides)
        if record["observed"]:
            for k in ("entered", "present", "contested_exits"):
                record[k] = sum(x[k] or 0 for x in sides)
        owners = orders["owner_changes"]
        if owners is not None:
            record["captures"] = sum(e["owner"] > 0 for e in owners)
        for a in orders["attempts"]:
            for t in a["contested_exits"]:
                record["episodes"].append(dict(t=t, bot=numbers.get(a["actor"], a["actor"]), duration=0,
                    cause=f"выход после спора за №{a['target']}, причина {UNKNOWN}"))
    return record


def same_profile(a, b):
    return a.get("speed", 1) == b.get("speed", 1) and a["profile"] == b["profile"]


def compare(row, previous):
    if (previous is None or row["state"] in ("error", "incomplete")
            or row.get("speed", 1) != previous.get("speed", 1)):
        return UNKNOWN
    fields = [("circles", "эпизоды в круге", -1), ("captures", "захваты", 1),
              ("contested_exits", "выходы после спора", -1)]
    changes = []
    for key, name, sign in fields:
        if row.get(key) is None or previous.get(key) is None:
            continue
        diff = row[key] - previous[key]
        if diff:
            changes.append(f"{'лучше' if diff * sign > 0 else 'хуже'} · {name} {diff:+}")
    return ", ".join(changes) if changes else ("без изменений" if "circles" in row and "circles" in previous else UNKNOWN)


def render(records, history, issues):
    lines = ["# Итог матчей", "", "Человеком не проверено. Качество анимации и впечатление от игры по журналу не оцениваются.", "",
             "| Карта, прогон | Исход | HP команд 1 / 2 | Подходы / входы / присутствие | Захваты | Сдвиг к прошлому прогону |",
             "|---|---|---|---|---|---|"]
    episodes = []
    for r in records:
        previous = next((p for p in reversed(history) if same_profile(p, r)
                         and p["state"] not in ("error", "incomplete")), None)
        delta = compare(r, previous)
        hp = " / ".join(UNKNOWN if v is None else f"{v:g}" for v in r["hp"]) if r["hp"] else UNKNOWN
        areas = " / ".join(str(r.get(k, UNKNOWN)) for k in ("approach", "entered", "present")) if "issued" in r else "—"
        title = f"{r['map']} {r['run']} · {r.get('speed', 1)}x"
        if r.get("measured_speed") is not None:
            title += f" (замер {r['measured_speed']:.2f}x)"
        lines.append(f"| {title} | {r['label']} | {hp} | {areas} | {r.get('captures', UNKNOWN)} | {delta} |")
        for e in r["episodes"]:
            episodes.append((e["duration"], title, e))
        history.append(r)
    lines += ["", "## До пяти эпизодов для разбора", ""]
    for duration, title, e in sorted(episodes, key=lambda x: -x[0])[:5]:
        span = f" ({duration:.1f} с)" if duration else ""
        lines.append(f"- {title} · {e['t']:.1f} с · бот {e['bot']} · {e['cause']}{span}")
    if not episodes:
        lines.append("Нет отмеченных эпизодов." if records and all("circles" in r for r in records) else UNKNOWN)
    if issues or any(r["error"] for r in records):
        lines += ["", "## Ошибки", ""] + ["- " + s[:200] for s in issues + [r["error"] for r in records if r["error"]]]
    lines += ["", "Подход означает ≤30 м. Вход требует перехода снаружи внутрь. Присутствие учитывает и старт внутри. "
              "Захваты посчитаны по смене владельца для обеих команд. Сравнение одинаковых профилей описывает тенденцию. "
              "Эпизод в круге может быть обороной. Это не вердикт D-061/D-064."]
    return "\n".join(lines) + "\n"


def main(root):
    records, history = [], []
    issues = (root / "issues.txt").read_text(encoding="utf-8-sig").splitlines() if (root / "issues.txt").exists() else []
    if (root / "match.json").exists():
        cfg = read(root / "match.json")
        for run in sorted(root.glob("run-*")):
            records.append(inspect(root, run, cfg))
    else:
        for folder in sorted(root.glob("*/summary.json")):
            records.extend(read(folder))
    missing = {r["map"] for r in records}
    for path in sorted(root.parent.glob("*/summary.json"), key=lambda f: f.stat().st_mtime, reverse=True):
        if not missing:
            break
        if path.parent == root or path.stat().st_mtime > root.stat().st_ctime:
            continue
        for row in reversed(read(path)):
            if (row["map"] in missing and row["state"] not in ("error", "incomplete") and
                    any(same_profile(row, r) for r in records)):
                history.append(row)
                missing.remove(row["map"])
    (root / "summary.json").write_text(json.dumps(records, ensure_ascii=False, indent=2), encoding="utf-8")
    (root / "Match.md").write_text(render(records, history, issues), encoding="utf-8")
    print(root / "Match.md")
    return int(not records or bool(issues) or any(r["state"] in ("incomplete", "error") for r in records))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root", type=Path)
    raise SystemExit(main(parser.parse_args().root))
