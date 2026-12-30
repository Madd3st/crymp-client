"""Run the real PS commander and planner against a wave between roster polls."""
from pathlib import Path
import subprocess

ROOT = Path(__file__).resolve().parents[1]
src = (ROOT / 'Code/CryGame/Bots/BotPSCapture.cpp').read_text(encoding='utf-8-sig')
types = src[src.index('struct TeamRuntime'):src.index('void BuildCache(')]
inside = src[src.index('bool PSInsideCapture('):src.index('void PSCaptureSnapshot(')]
commander = src[src.index('TeamPlanConfig PlanConfig('):src.index('bool PSReserveBase(')]

mock = r"""
#include "CryGame/Bots/BotTeamOrders.h"
#include "CryGame/Bots/BotStickyOrders.h"
#include "CryGame/Bots/BotPSCapture.h"
#include <cstdio>
#include <map>
#include <set>
#include <string>
#define WB_LOG(...) ((void)0)
namespace WarsBots {
namespace {
struct Vec3 { unsigned id = 0; Vec3(unsigned i = 0) : id(i) {} Vec3(float, float, float) {}
    Vec3 operator-(const Vec3&) const { return {}; } float GetLength() const { return 0; } };
using EntityId = unsigned;
unsigned insideMask = 0;
bool handover = false;
bool contest = false;
unsigned areaId = 330;
struct IEntityAreaProxy { bool IsPointWithin(Vec3 p) const { return (insideMask & (1u << p.id)) != 0; } } proxy;
enum { ENTITY_PROXY_AREA };
struct IEntity { IEntityAreaProxy* GetProxy(int) { return &proxy; } } area;
struct EntitySystem {
    IEntity* GetEntity(EntityId id) { return id == 330 ? &area : nullptr; }
} entities;
struct NavMeshCore {
    bool ready = true;
    bool Ready() const { return ready; }
    unsigned TopologyVersion() const { return 0; }
} mesh;
NavMeshCore* CurrentNavMesh() { return &mesh; }
struct CActor {
    unsigned id;
    int health = 100;
    unsigned GetEntityId() const { return id; }
    int GetHealth() const { return health; }
    CActor* GetEntity() { return this; }
    void* GetLinkedVehicle() { return nullptr; }
    Vec3 GetWorldPos() const { return {id}; }
};
struct BotInstance {
    CActor* actor;
    int skill = 1;
    CActor* GetActor() const { return actor; }
    bool AIEnabled() const { return true; }
    const BotInstance& Profile() const { return *this; }
};
using TSynchedKey = unsigned short;
enum class SynchedValueType { Int, Float };
struct CGameRules {
    int GetTeam(unsigned id) const { return id == 4 ? 2 : 1; }
    SynchedValueType GetSynchedGlobalValueType(TSynchedKey) const { return SynchedValueType::Float; }
    template<class T> void GetSynchedGlobalValue(TSynchedKey, T& v) const { v = 0; }
} rules;
CActor actors[] = {{1}, {2}, {3}, {4}, {5}};
struct ILevel {
    ILevel* GetIGameFramework() { return this; }
    ILevel* GetILevelSystem() { return this; }
    ILevel* GetCurrentLevel() { return this; }
    ILevel* GetLevelInfo() { return this; }
    const char* GetName() { return "shore"; }
    struct Tank { bool fallback=false; unsigned factory=0,crew=0,cover[2]={}; int Guard(unsigned) const { return 0; } };
    const Tank* TankPlan(int) { return nullptr; }
    ILevel& GetBotManager() { return *this; }
    template<class F> void ForEachBot(F f) { for (auto& a : actors) if (a.id != 5 || handover) f(BotInstance{&a}); }
} game, *g_pGame = &game;
struct Clock {
    Clock* pTimer = this;
    EntitySystem* pEntitySystem = &entities;
    float now = 296.20f;
    float GetCurrTime() const { return now; }
} timer, *gEnv = &timer;
struct BotConfig { int psHold = 1, psVehicles = 1, pathTrace = 1, tankAlarm = 0; static BotConfig Get() { return {}; } };
int snapshots;
void PSCaptureSnapshot(std::vector<PsCapturePoint>& out, CGameRules&, void*) {
    ++snapshots;
    PsCapturePoint p; p.id = 579; p.hasDestination = true;
    out.push_back(p);
    if (handover) {
        p.id = 344; p.areaId = areaId; p.ownerTeam = contest ? 2 : 1; p.kind = int(PsKind::Prototype);
        out.push_back(p);
        if (contest) {
            p.id = 689; p.areaId = 0; p.ownerTeam = 0; p.kind = int(PsKind::Bunker);
            out.push_back(p);
        }
    }
}
"""
stubs = r"""
void BuildCache(Commander& c, NavMeshCore&, const std::vector<PsCapturePoint>&, CGameRules&) {
    c.cacheBuilt = true;
    c.fromBase[1][579] = 100.f;
    if (contest) c.fromBase[1][344] = c.fromBase[1][689] = 150.f;
}
void HoldScan(Commander&, CGameRules&, float) {}
void D059Scan(Commander&, CGameRules&, const std::vector<PsCapturePoint>&, float) {}
"""
test = r"""
void seed(float lastTick) {
    auto& c = Cmd();
    c = Commander{};
    c.level = "shore"; c.mesh = &mesh; c.lastTick = lastTick;
    c.teams[2].nextCheck = 296.40f;
    auto& tr = c.teams[1];
    tr.nextCheck = 296.31f; tr.nextPlan = 300.f;
    for (unsigned id : {1u, 2u, 3u}) {
        tr.roster.insert(id);
        tr.alive[id] = id == 3;
        TeamOrder o;
        o.bot = id; o.target = id == 3 ? 579 : 344; o.since = 285.f; o.kind = PsKind::Factory;
        tr.orders.push_back(o);
    }
    snapshots = 0;
}
#define CHECK(x) if (!(x)) { std::printf("FAIL line %d: %s\n", __LINE__, #x); return 1; }
int run() {
    // Only the second bound shape is live. A destination on the first shape
    // must not prevent handover from the second. An unrelated area never counts.
    {
        PsCapturePoint p; p.id=344; p.areaId=323; p.boundAreas={323,330}; p.ownerTeam=1;
        TeamOrder prev; prev.bot=1; prev.target=344; prev.kind=PsKind::Prototype;
        insideMask=1u<<1;
        if (!InsideOrderedArea(Vec3(1),1,&prev,{p},false)) return 81;
        if (InsideOrderedArea(Vec3(2),1,&prev,{p},false)) return 82;
        p.boundAreas={323};
        if (InsideOrderedArea(Vec3(1),1,&prev,{p},false)) return 83;
        insideMask=0;
    }
    for (float last : {296.10f, 295.90f}) { // global throttle and team throttle alone
        seed(last);
        auto o = PSTeamOrder(1, 1, rules);
        CHECK(o && o->target == 579 && std::string(o->reason) == "respawn");
        o = PSTeamOrder(2, 1, rules);
        CHECK(o && o->target == 579 && o->since == timer.now);
        o = PSTeamOrder(3, 1, rules);
        CHECK(o && o->since == 285.f);
        CHECK(snapshots == 1 && Cmd().teams[2].nextCheck == 296.40f);
    }
    seed(296.10f);
    CHECK(PSTeamOrder(3, 1, rules) && snapshots == 0);
    mesh.ready = false;
    CHECK(!PSTeamOrder(1, 1, rules));
    mesh.ready = true;
    auto fresh = PSTeamOrder(1, 1, rules);
    CHECK(fresh && fresh->target == 579);

    // Death and the next wave can both happen between two roster samples.
    seed(296.10f);
    auto& tr = Cmd().teams[1];
    tr.alive[1] = true;
    tr.holdPos[1] = {};
    PSOrderDeath(1, 1);
    CHECK(!tr.alive[1] && !tr.holdPos.count(1) && tr.roster.size() == 3);
    CHECK(tr.orders[0].target == 344);
    fresh = PSTeamOrder(1, 1, rules);
    CHECK(fresh && fresh->target == 579 && fresh->since == timer.now);
    PSOrderDeath(5, 1);
    CHECK(!tr.alive.count(5));

    seed(296.10f);
    actors[0].health = 0;
    CHECK(!PSTeamOrder(1, 1, rules));
    CHECK(!tr.alive[1] && tr.roster.count(1));
    actors[0].health = 100;
    Cmd().level = "previous";
    fresh = PSTeamOrder(1, 1, rules);
    CHECK(fresh && fresh->target == 579 && std::string(fresh->reason) == "start");
    // f0bf219c: two live attackers on 344. Only the second is in the native area.
    handover = true;
    const unsigned first = 1u<<1, second = 1u<<2, bystander = 1u<<3;
    struct Case { unsigned mask, expected; bool missing=false, dead=false, existing=false; };
    const Case cases[] = {
        {second,2}, {first,1}, {0,1}, {bystander,1}, {first|second,1},
        {second,1,true}, {second,1,false,true}, {second,1,false,false,true}
    };
    for (const auto& c : cases) {
        seed(295.f);
        insideMask = c.mask;
        areaId = c.missing ? 999 : 330;
        actors[1].health = c.dead ? 0 : 100;
        Cmd().owner[344] = 0;
        tr.roster.insert(5);
        tr.alive[1] = tr.alive[2] = tr.alive[5] = true;
        tr.orders[0].kind = tr.orders[1].kind = PsKind::Prototype;
        tr.orders[0].hold = c.existing; // an existing live guard stays on duty
        const unsigned expected = c.expected;
        auto guard = PSTeamOrder(expected, 1, rules);
        CHECK(guard && guard->hold && guard->target == 344);
        auto partner = PSTeamOrder(3-expected, 1, rules);
        CHECK(c.dead ? !partner : partner && !partner->hold && partner->target != 344);
    }
    // Shore: #4 entered 344 at 273.10, then the 240 s timeout pulled the pair off at 274.60.
    {
        contest = true;
        struct Contest { unsigned mask; bool stay, missing = false, dead = false; };
        const Contest scenarios[] = {
            {second, true}, {first, true}, {0, false}, {bystander, false},
            {second, false, true}, {second, false, false, true}
        };
        for (const auto& c : scenarios) {
            seed(295.f);
            insideMask = c.mask;
            areaId = c.missing ? 999 : 330;
            actors[1].health = c.dead ? 0 : 100;
            tr.nextCheck = tr.nextPlan = 0;
            tr.roster.insert(5);
            tr.alive[1] = tr.alive[2] = tr.alive[5] = true;
            tr.orders.push_back(tr.orders.back());
            tr.orders.back().bot = 5;
            for (auto& o : tr.orders) {
                o.pair = o.target == 344 ? 1 : 2;
                if (o.pair == 1) { o.kind = PsKind::Prototype; o.since = o.begun = 32.f; }
                else o.begun = o.since;
            }
            auto o = PSTeamOrder(1, 1, rules);
            CHECK(o && o->target == (c.stay ? 344 : 689));
            CHECK(c.stay ? o->since == 32.f : std::string(o->reason) == "stalled");
            auto partner = PSTeamOrder(2, 1, rules);
            CHECK(c.dead ? !partner : partner && partner->target == o->target);
            if (c.stay) {
                insideMask = 0;
                timer.now += 6.f;
                o = PSTeamOrder(1, 1, rules);
                CHECK(o && o->target == 689 && std::string(o->reason) == "stalled");
                timer.now -= 6.f;
            }
        }
    }
    return 0;
}
}
int main() { return WarsBots::run(); }
"""

out = ROOT / 'units'
out.mkdir(exist_ok=True)
cpp = out / 'BotPSRespawnCaller.cpp'
cpp.write_text(mock + inside + types + stubs + commander + test, encoding='utf-8')
subprocess.run(['cl.exe', '/nologo', '/std:c++17', '/EHsc', '/I', str(ROOT / 'Code'), cpp.name],
               cwd=out, check=True)
subprocess.run([str(cpp.with_suffix('.exe'))], cwd=out, check=True)
print('PS respawn caller passed')
