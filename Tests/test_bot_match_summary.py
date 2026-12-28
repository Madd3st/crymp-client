"""Only an actual PS game end can win or draw, even when the process produces logs."""
import json
from pathlib import Path
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "Tools/OfflineCheck"))
from match_summary import main, result, compare, UNKNOWN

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
assert compare(dict(state="win", speed=8, circles=2), dict(circles=4)) == UNKNOWN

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
    (run / "execution.json").write_text(json.dumps(dict(problem="server exited with 1")))
    assert main(root) == 1
    assert "сбой сервера" in (root / "Match.md").read_text(encoding="utf-8")
print("match summary passed")
