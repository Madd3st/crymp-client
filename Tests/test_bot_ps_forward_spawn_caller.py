"""PSForwardSpawn from BotPSCapture.cpp: the base or the own bunker nearest to the order target. Engine boundaries are mocked."""
from pathlib import Path
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
from test_bot_shore_ladder_queue_caller import method  # noqa: E402

PRE = r'''
#include <cstdio>
#include <map>
#include <set>
#include <string>
#include <vector>
#include "CryGame/Bots/BotStickyOrders.h"
using namespace WarsBots;
using EntityId = unsigned;
struct PsCapturePoint { int id = 0, kind = 0; bool hasDestination = true; };
struct CGameRules { std::map<unsigned, int> team; std::set<unsigned> groups;
    int GetTeam(EntityId id) const { auto i = team.find(id); return i == team.end() ? 0 : i->second; }
    bool IsSpawnGroup(EntityId id) const { return groups.count(id) != 0; }
    EntityId GetTeamDefaultSpawnGroup(int t) { return t == 1 ? 120 : 537; } };
struct TeamRuntime { std::vector<TeamOrder> orders; };
struct Commander { std::vector<PsCapturePoint> points; std::map<int, float> fromBase[3]; std::map<std::pair<int, int>, float> between; TeamRuntime teams[3]; };
Commander& Cmd() { static Commander c; return c; }
'''

MAIN = r'''
int main() {
    int fails = 0;
    auto check = [&](unsigned got, unsigned want, const char* m) { if (got != want) { std::printf("FAIL: %s, got %u\n", m, got); ++fails; } };
    CGameRules rules; Commander& c = Cmd();
    auto point = [&](int id, PsKind k) { PsCapturePoint p; p.id = id; p.kind = int(k); c.points.push_back(p); };
    point(344, PsKind::Prototype); point(689, PsKind::Bunker); point(243, PsKind::Bunker); point(654, PsKind::Energy);
    rules.groups = {120, 537, 689, 243};
    TeamOrder o; o.bot = 7; o.target = 344; c.teams[2].orders.push_back(o);
    c.fromBase[2] = {{344, 450.f}, {689, 400.f}};
    c.between = {{{689, 344}, 200.f}, {{243, 344}, 180.f}, {{654, 344}, 10.f}};
    check(PSForwardSpawn(7, 2, rules), 537, "no own bunker: base");
    rules.team = {{689, 2}, {243, 1}, {654, 2}};
    check(PSForwardSpawn(7, 2, rules), 689, "own bunker nearer than the base; enemy bunker and energy point are no spawn");
    rules.team[243] = 2;
    check(PSForwardSpawn(7, 2, rules), 243, "nearest own bunker");
    rules.team[243] = 0; rules.team[689] = 1;
    check(PSForwardSpawn(7, 2, rules), 537, "both bunkers lost: back to the base");
    rules.team[689] = 2; c.fromBase[2][344] = 150.f;
    check(PSForwardSpawn(7, 2, rules), 537, "base nearer");
    c.teams[2].orders[0].target = 689;
    check(PSForwardSpawn(7, 2, rules), 689, "the target is the own bunker itself");
    rules.groups.erase(689);
    check(PSForwardSpawn(7, 2, rules), 537, "a bunker without a spawn group");
    check(PSForwardSpawn(8, 2, rules), 537, "no order: base");
    check(PSForwardSpawn(7, 0, rules), 0, "no team");
    if (fails) return 1;
    std::printf("PS forward spawn PASS\n");
    return 0;
}
'''


def main() -> int:
    repo = Path(__file__).resolve().parents[1]
    out = repo / 'units' / 'ps-forward-spawn'
    out.mkdir(parents=True, exist_ok=True)
    cap = (repo / 'Code/CryGame/Bots/BotPSCapture.cpp').read_text(encoding='utf-8-sig')
    unit, exe = out / 'test.cpp', out / 'test.exe'
    unit.write_text(PRE + method(cap, 'unsigned PSForwardSpawn(unsigned actor, int team, CGameRules& rules)') + MAIN, encoding='utf-8')
    comp = subprocess.run(['cl', '/nologo', '/std:c++17', '/EHsc', '/I', str(repo / 'Code'), str(unit), '/Fo:' + str(out) + '\\', '/Fe:' + str(exe)], capture_output=True)
    if comp.returncode:
        sys.stdout.buffer.write(comp.stdout + comp.stderr)
        return 2
    return subprocess.run([str(exe)]).returncode


if __name__ == '__main__':
    raise SystemExit(main())
