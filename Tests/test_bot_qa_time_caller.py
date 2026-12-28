"""Compile the real QA gate, timer command, reset and physics entry with engine boundaries stubbed."""
from pathlib import Path
import subprocess

from test_bot_lan_gate_caller import block

ROOT = Path(__file__).resolve().parents[1]
CODE = ROOT / "Code"
manager = (CODE / "CryGame/Bots/BotManager.cpp").read_text(encoding="utf-8-sig")
world = (CODE / "CryPhysics/PhysicalWorld.cpp").read_text(encoding="utf-8-sig")
utils = (CODE / "CryPhysics/Utils.cpp").read_text(encoding="utf-8-sig")


def between(src, start, end):
    return src[src.index(start):src.index(end, src.index(start))]


# Omit queue processing and contact solving. Observe both intervals after the real clamp,
# quantization and fixed-step policy, just before the entity loops.
step = between(world, "void CPhysicalWorld::StepWorld(", "CPhysicalEntity *pent")
step += "int i;\n" + between(world, "if (time_interval < 0)", "SetPhysicsThreadId();")
step += between(world, "if (time_interval > m_vars.maxWorldStep)", "m_bUpdateOnlyFlagged = flags")
step += "samples.push_back({time_interval_org,time_interval,flags}); }\n"
assert 'ResetQATime("level_end")' in block(manager, "void BotManager::EndLevel()")
update = between(manager, "void BotManager::OnPostUpdate(", "m_moveTrace.Update(") + "}\n"

src = r"""
#include <algorithm>
#include <bit>
#include <cassert>
#include <cmath>
#include <cstring>
#include <cstdlib>
#include <cstdio>
#include <vector>
#include "CryCommon/WarsBotsQATime.h"
#define FUNCTION_PROFILER(...)
#define WB_LOG(...)
using std::max;
enum { ent_rigid=4, ent_living=8, ent_independent=16, ent_deleted=128, all=4|8|16|128 };
struct Sample { float living, other; int mask; };
struct CPhysicalWorld {
    struct Vars { float maxWorldStep=.2f,timeGranularity=.0001f,rtimeGranularity=0,fixedTimestep=0; } m_vars;
    int m_iTimePhysics=0; float m_timePhysics=0;
    std::vector<Sample> samples;
    void TimeStep(float,int);
    void StepWorld(float,int,bool);
} world, other;
struct ICVar { const char* text="1234567890123456"; const char* GetString(){return text;} } password;
struct Console { ICVar* GetCVar(const char*){return &password;} } con;
struct System { bool dedicated=true; bool IsDedicated(){return dedicated;} } sys;
struct Timer { float scale=1; void SetTimeScale(float s){scale=s;} float GetTimeScale(){return scale;} } timer;
struct Env { CPhysicalWorld* pPhysicalWorld=&world; Console* pConsole=&con; System* pSystem=&sys;
             Timer* pTimer=&timer; } env, *gEnv=&env;
struct CGameRules { using TPlayers=std::vector<int>; TPlayers people;
                   void GetPlayers(TPlayers& p){p=people;} } rules;
struct Game { CGameRules* GetGameRules(){return &rules;} } game,*g_pGame=&game;
struct IConsoleCmdArgs { const char* arg="8"; int GetArgCount(){return 2;} const char* GetArg(int){return arg;} } cmd;
namespace WarsBots {
struct BotManager {
    bool open=true;
    static BotManager* Self();
    bool CanRunLocalIA() const {return open;}
    bool CanAccelerate() const;
    static void QATimeScaleCommand(IConsoleCmdArgs*);
    void ResetQATime(const char*);
    void OnPostUpdate(float);
} bot;
BotManager* BotManager::Self(){return &bot;}
"""
for signature in ("bool ParseCoordinate(", "bool BotManager::CanAccelerate(",
                  "void BotManager::ResetQATime(", "void BotManager::QATimeScaleCommand("):
    src += block(manager, signature) + "\n"
src += update + "}\n" + block(utils, "int physics_float2int(") + "\n"
src += block(world, "void CPhysicalWorld::TimeStep(") + "\n" + step
src += r"""
using namespace WarsBots;
void check(float input, float expected, int count=1, int flags=all, CPhysicalWorld& w=world) {
    w.samples.clear();
    w.TimeStep(input,flags);
    assert(w.samples.size()==count);
    float living=0,other=0;
    for(auto s:w.samples){
        assert(s.mask==flags && s.living<=w.m_vars.maxWorldStep);
        living+=s.living; other+=s.other;
    }
    assert(std::abs(living-expected)<.00001f && std::abs(other-expected)<.00001f);
}
int main(){
    check(.004f,.004f);
    check(.24f,.2f);
    timer.scale=.5f; check(.004f,.004f); // unrelated bullet time
    bot.QATimeScaleCommand(&cmd);
    assert(timer.scale==8);
    bot.OnPostUpdate(.032f);
    check(.004f,.032f);
    check(.06f,.48f,3);
    check(.07f,.56f,3); // 5600 physics ticks do not divide evenly by three
    check(.004f,.004f,1,ent_deleted);
    check(.004f,.004f,1,all,other);
    check(0,0); check(-1,0,0);
    world.m_vars.fixedTimestep=.1f;
    check(.004f,.032f,1,ent_rigid|ent_independent);
    world.m_vars.fixedTimestep=0;
    rules.people={1}; bot.OnPostUpdate(0); check(.004f,.004f);
    assert(timer.scale==1);
    bot.QATimeScaleCommand(&cmd); assert(timer.scale==1);
    rules.people.clear(); sys.dedicated=false;
    bot.QATimeScaleCommand(&cmd); assert(timer.scale==1);
    sys.dedicated=true; bot.QATimeScaleCommand(&cmd);
    bot.open=false; bot.OnPostUpdate(0); check(.004f,.004f);
    bot.open=true; bot.QATimeScaleCommand(&cmd); assert(timer.scale==8);
    password.text="short"; bot.OnPostUpdate(0); check(.004f,.004f);
    bot.QATimeScaleCommand(&cmd); assert(timer.scale==1);
    password.text="1234567890123456";
    bot.QATimeScaleCommand(&cmd); bot.ResetQATime("level_end");
    check(.004f,.004f);
    bot.QATimeScaleCommand(&cmd); cmd.arg="1"; bot.QATimeScaleCommand(&cmd);
    check(.004f,.004f);
    puts("QA time caller PASS: 1x, 8x, split, fixed, maintenance, reset and gates");
}
"""

out = ROOT / "units/qa-time"
out.mkdir(parents=True, exist_ok=True)
(out / "caller.cpp").write_text(src, encoding="utf-8")
subprocess.run(["cl", "/nologo", "/std:c++20", "/EHsc", "/DWARSBOTS_EXPERIMENTAL_SPAWNER",
                "/I", str(CODE), "caller.cpp"], cwd=out, check=True)
subprocess.run([str(out / "caller.exe")], cwd=out, check=True)
