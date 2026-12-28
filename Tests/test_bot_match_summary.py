"""Only an actual PS game end can win or draw, even when the process produces logs."""
import json
from pathlib import Path
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "Tools/OfflineCheck"))
from match_summary import main, result, compare, strikes, UNKNOWN

def native(w, reason, hp):
    return {"native": f"[WarsBots] PS RESULT winner={w} reason={reason} hq1={hp} hq2=0"}

assert result(native(1, 1, 4200), True) == ("win", "победа команды 1 · разрушение штаба", [4200, 0])
assert result(native(0, 2, "unknown"), True)[0] == "draw"
assert result(native(0, 1, 0), True)[0] == "incomplete"
assert result(native(2, 2, "unknown"), True)[2] == [None, 0]
assert result({}, True)[0] == "incomplete"
assert result({}, False)[0] == "window"
assert result(dict(native(1, 1, 25), problem="no bots"), True)[0] == "error"
assert "лучше" in compare(dict(state="win", circles=2), dict(circles=4))

with tempfile.TemporaryDirectory() as temp:
    root = Path(temp)
    run = root / "run-01"
    (run / "Logs").mkdir(parents=True)
    (root / "match.json").write_text(json.dumps(dict(map="PS/Shore", settings={}, full=True)))
    (run / "execution.json").write_text(json.dumps(dict(native(1, 1, 4000), elapsed=130)))
    (run / "Logs/server.bots.log").write_text("".join(
        f"{i}.0 [WarsBots] MOVE TRACE actor=7 kind=bot health=100 pos=(1,2,3) speed=0\n" for i in range(42, 128)))
    assert main(root) == 0
    page = (root / "Match.md").read_text(encoding="utf-8")
    assert "разрушение штаба" in page and "бот 7" in page and UNKNOWN in page
    trace, server = run / "Logs/server.bots.log", run / "Logs/server.log"
    assert strikes(trace, server, {}) == (None, [])
    with trace.open("a", encoding="utf-8") as out:
        out.write("""128.00 [WarsBots] HQ PROBE bought actor=7 team=1 weapon=55 hq=521 hp=5000.0
128.01 [WarsBots] HQ PROBE route actor=7 hq=521
128.10 [WarsBots] #1 GameRules::KillPlayer target=7 killer=489 name=multiplayer/autoturrets.US_GroundTurret_long2;
128.11 [WarsBots] #1 death observed EntityId=7
128.12 [WarsBots] HQ PROBE bought actor=7 team=1
128.20 [WarsBots] HQ PROBE trigger actor=7 team=1
128.23 [WarsBots] #1 death observed EntityId=7
128.30 [WarsBots] HQ PROBE bought actor=8 team=1
128.40 [WarsBots] HQ PROBE stop actor=8 reason=no_firing_route
128.50 [WarsBots] HQ PROBE bought actor=9 team=1
129.00 [WarsBots] HQ PROBE bought actor=7 team=1
129.80 [WarsBots] #1 GameRules::KillPlayer target=7 killer=489 name=multiplayer/autoturrets.US_GroundTurret_long2;
""")
    strike, failed = strikes(trace, server, {7: 1})
    assert strike == dict(bought=5, triggers=1, hits=None, pending=1,
                          losses={"турель №489": 2, "нет пути к позиции": 1})
    assert len(failed) == 2 and failed[0]["bot"] == 1 and failed[0]["t"] == 129.80
    server.write_text("[WarsBots] PS RESULT winner=1 reason=1 hq1=4000 hq2=0\n")
    assert strikes(trace, server, {})[0]["hits"] == 0
    server.write_text("[WarsBots] PS EVENT hq_hit entity=521 damage=2000 hp_after=3000\n")
    (root / "match.json").write_text(json.dumps(dict(map="PS/Shore", settings={"wb_qa_hq":"1"}, full=True)))
    assert main(root) == 0
    page = (root / "Match.md").read_text(encoding="utf-8")
    assert "событий урона штабу 1" in page and "турель №489 × 2" in page
    (run / "execution.json").write_text(json.dumps(dict(problem="server exited with 1")))
    assert main(root) == 1
    assert "сбой сервера" in (root / "Match.md").read_text(encoding="utf-8")
print("match summary passed")
