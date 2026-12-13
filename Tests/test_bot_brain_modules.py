"""Validate the build, caller-test and INTENT WHY views of the brain."""
import re
import sys
from pathlib import Path
from brain_sources import MODULES

root = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(root / "Tools/PlaytestReport"))
from playtest_report import source_functions

bots = root / "Code/CryGame/Bots"
units = sorted(bots.glob("BotBrain*.cpp"))
cmake = (root / "CMakeLists.txt").read_text(encoding="utf-8")
assert {p.name for p in units} == {"BotBrain.cpp", *MODULES}
lookup = source_functions(bots / "BotBrain.cpp")
offsets = set()
writes = 0
for unit in units:
    assert cmake.count("Code/CryGame/Bots/" + unit.name) == 1, unit
    text = unit.read_text(encoding="utf-8")
    offset = int(re.search(r"#define WB_BRAIN_BASE (\d+)", text)[1])
    assert offset % 3000 == 0 and offset not in offsets, unit
    offsets.add(offset)
    method = None
    for i, line in enumerate(text.splitlines(), 1):
        assert i < 3000 and offset + i <= 32767, unit
        match = re.match(r"^\S.*?BotBrain::(\w+)\(", line)
        if match:
            method = match[1]
        if re.search(r"\b(WBI(?:_MOVETO)?\(|WB_BRAIN_LINE\b)", line):
            assert method and lookup(offset+i) == method, (unit, i, method)
            writes += 1
assert writes
print(f"Verified {len(units)} brain units and {writes} intent source lines")
