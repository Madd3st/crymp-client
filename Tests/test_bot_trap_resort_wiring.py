"""D-064 wiring guard (pure Python, reads the real sources; not a game test). TRAP4 (package adb16bb8: self-kills at
t990.03, t1097.40 right after LINK keep only_exit, t2969.20) runs a series of jumps and navmesh steps before the
native self-kill. Pins: level 4 starts the series instead of killing, the kill lives only behind TrapResortAction::Kill,
steps are checked on the navmesh, nothing teleports or pushes the bot, every action logs TRAP4 with a position, and
every watchdog reset also resets the series. The series logic itself: Tests/BotTrapWatchdogTests.cpp.
"""
from brain_sources import local_brain
from pathlib import Path
import re
import sys

ROOT = Path(__file__).resolve().parents[1]
BOTS = ROOT / 'Code/CryGame/Bots'
fails = []


def check(cond, what):
    print(('PASS ' if cond else 'FAIL ') + what)
    if not cond:
        fails.append(what)


def code(text):
    return re.sub(r'//[^\n]*', '', text)


def body(text, signature):
    start = text.index(signature)
    left = text.index('{', start)
    depth = 0
    for i in range(left, len(text)):
        depth += text[i] == '{'
        depth -= text[i] == '}'
        if not depth:
            return text[start:i + 1]
    raise ValueError(signature)


brain = local_brain(BOTS / 'BotBrain.cpp')
header = (BOTS / 'BotBrain.h').read_text(encoding='utf-8', errors='replace')
trap = code(body(brain, 'bool BotBrain::RecoverTrap('))
resort = code(body(brain, 'bool BotBrain::RunTrapResort('))

check('KillPlayer' not in trap, 'RecoverTrap itself never kills: level 4 starts the series')
check('m_trapResort.Begin(p.x,p.y,m_now);' in trap and 'return RunTrapResort(actor,p);' in trap, 'level 4 begins the series and runs it')
check(trap.index('if (m_trapResort.Active())') < trap.index('m_trap.Update('), 'a running series is not fed to the watchdog (a jump would reset it)')
check(resort.count('KillPlayer') == 1, 'one self-kill call')
kill_at = resort.index('KillPlayer')
check(resort.rfind('if (act==TrapResortAction::Kill)', 0, kill_at) != -1, 'the self-kill only on TrapResortAction::Kill')
check('nativeSelfKill=%d' in resort, 'the old nativeSelfKill line stays (audit metrics)')
for tag in ('TRAP4 jump', 'TRAP4 step', 'TRAP4 kill', 'TRAP4 freed'):
    line = next((l for l in resort.splitlines() if tag in l), '')
    check('pos=(%.2f,%.2f,%.2f)' in line, f'{tag} is logged with the position')
check('if (!mesh->PolyAt(q))' in resort and 'if (!mesh->RayClear(a,q))' in resort, 'a step goes only to a navmesh point with a clear straight walk')
for bad in ('SetPos', 'SetWorldTM', 'AddImpulse', 'pe_action_impulse', 'SetPosRotScale'):
    check(bad not in resort, f'no {bad} in the series (movement requests only)')
check('WBI(jump,BotJump::Normal)' in resort and 'm_blackboard.grounded' in resort, 'a series jump is a normal jump request, grounded only')
check(brain.count('m_trap.Reset(); m_trapStepUntil=0;') == 0, 'every watchdog reset also resets the series')
check(brain.count('m_trap.Reset(); m_trapResort.Reset();') >= 7, 'resets: init, death, level change, ladder queue, disable, freed, series abort')
check('TrapLastResort m_trapResort;' in header and 'bool RunTrapResort(CPlayer& actor, const Vec3& p);' in header, 'members declared')

# Compile the actual caller against deterministic player and mesh boundaries.
import subprocess
unstick = code(body(brain, 'void BotBrain::UpdateUnstick('))
check(re.search(r'if\s*\(m_trapResort.Active\(\) \|\|[^{}]+\)\s*\{[^}]*m_unstickSteps.Reset\(\);[^}]*m_unstickSensor.Reset\(\);[^}]*return;', unstick),
      'active recovery clears competing unstick chain before dispatch')
preamble=r'''
#include "CryGame/Bots/BotTrapWatchdog.h"
#include <vector>
#include <cmath>
#include <cstdio>
using namespace WarsBots;
struct Vec3 { float x,y,z; Vec3(float a=0,float b=0,float c=0):x(a),y(b),z(c){} Vec3 operator+(Vec3 o)const{return {x+o.x,y+o.y,z+o.z};} Vec3 operator-(Vec3 o)const{return {x-o.x,y-o.y,z-o.z};} Vec3 operator-()const{return {-x,-y,-z};} Vec3 operator*(float v)const{return {x*v,y*v,z*v};} float GetLength2D()const{return std::sqrt(x*x+y*y);} void NormalizeSafe(Vec3 f){float d=GetLength2D();*this=d>0?*this*(1/d):f;} };
enum class BotJump {None,Normal,Strength}; enum class BotGait {Run,Walk,Sprint}; enum class BotCombatIntent {None};
enum { NANOMODE_DEFENSE=0,NANOMODE_STRENGTH=1,NANOMODE_SPEED=2 };
struct Entity {void* GetScriptTable(){return nullptr;}};
struct CPlayer {Entity e; Entity* GetEntity(){return &e;} unsigned GetEntityId(){return 42;} int GetHealth(){return 100;} CPlayer GetBaseQuat(){return *this;} Vec3 GetColumn1(){return {1,0,0};}};
int kills=0; struct CGameRules {Entity e;Entity* GetEntity(){return &e;}}; struct Game {CGameRules r; CGameRules* GetGameRules(){return &r;}} game;Game* g_pGame=&game;
namespace Script {bool CallMethod(void*,const char*,void*){++kills;return true;}}
#ifdef SHORE_MESH
#include "CryGame/Bots/BotNavMeshCore.h"
NavMeshCore mesh;
#else
bool allow=false; int navCalls=0;struct NavMeshCore {bool Project(const float*,float*,float,float,float,bool water=false){return !water;} unsigned PolyAt(const float*){++navCalls;return allow;} bool RayClear(const float*,const float*){++navCalls;return allow;}} mesh;
#endif
NavMeshCore* CurrentNavMesh(){return &mesh;}
bool physicalEntry=false;
struct BotMovement {bool MeshEntryClear(CPlayer&,const Vec3&,const char*&){return physicalEntry;}};
struct Intent {Vec3 destination,aim;BotJump jump=BotJump::None;BotGait gait=BotGait::Run;int suitMode=0;BotCombatIntent combat=BotCombatIntent::None;TrapLeg trapLeg=TrapLeg::None;bool strafe=false,unstickClimb=false,unstickStrength=false;float arrive=0.8f;};
struct BB {bool canMove=true,waterMovement=false,grounded=true;int mode=0;float nextJump=0,energy=200;};
struct Resettable {void Reset(){} };struct Combat {void StopFire(){}};struct Loco {void Stop(CPlayer&){}};
#define WB_LOG(...) ((void)0)
#define WBI(f,v) (m_intent.f=(v))
#define WBI_MOVETO(d,a) do{m_intent.destination=(d);m_intent.aim=(a);}while(0)
struct BotBrain { BB m_blackboard; Intent m_intent; BotTrapWatchdog m_trap;TrapLastResort m_trapResort;float m_now=0,m_trapStepUntil=0,m_nextRepath=0,m_minRepath=0;bool m_trapResortJump=false,m_cornerSlow=false,m_unstickJumped=false;Vec3 m_trapStepGoal,m_trapDirection,m_unstickBack{0,-5,0},m_unstickWait{0,4,0};std::vector<Vec3> m_path;std::vector<int> m_pathLinks;size_t m_pathIndex=0,m_cornerFor=0;Resettable m_link;Combat m_combat;Loco m_locomotion;
 bool RunTrapResort(CPlayer&,const Vec3&);
};
'''
main=r'''
#include <cassert>
int main() {
    BotBrain b; CPlayer actor; Vec3 p;
    b.m_intent.destination={10,0,0};
    b.m_trapResort.Begin(0,0,0);
    b.RunTrapResort(actor,p);
    assert(b.m_intent.jump==BotJump::Normal);
    b.m_now=.1f;
    b.RunTrapResort(actor,p);
    assert(b.m_intent.jump==BotJump::None && b.m_intent.destination.GetLength2D()==0 && navCalls==0);
    b.m_now=2;
    b.RunTrapResort(actor,p);
    assert(navCalls>0 && b.m_intent.destination.GetLength2D()==0);
    assert(b.m_trapResort.rejectedSlots==1 && !b.m_trapResort.stepsRequested);
    allow=true;
    b.m_now=4; b.RunTrapResort(actor,p);
    b.m_now=6; b.RunTrapResort(actor,p);
    Vec3 goal=b.m_intent.destination;
    assert(goal.GetLength2D()==3);
    b.m_now=6.1f; b.RunTrapResort(actor,goal*.2f);
    assert((goal-b.m_intent.destination).GetLength2D()==0);
    b.m_blackboard.waterMovement=true;
    b.m_now=12; b.RunTrapResort(actor,p);
    assert(!b.m_trapResort.Active() && !kills);
    assert(!b.m_trapResort.stepsRequested && !b.m_trapResort.rejectedSlots);
    b.m_blackboard.waterMovement=false;
    allow=false;
    b.m_trapResort.Begin(0,0,20);
    for(int i=0;i<6;++i) { b.m_now=20+2*i; b.RunTrapResort(actor,p); }
    assert(!kills && b.m_trapResort.rejectedSlots==3 && !b.m_trapResort.stepsRequested);
    assert(b.m_trapResort.jumpsRequested==3);
    b.m_now=32; b.RunTrapResort(actor,p);
    assert(kills==1 && !b.m_trapResort.Active());
}
'''
out=ROOT/'units'/'trap-caller'
out.mkdir(parents=True,exist_ok=True)
(out/'caller.cpp').write_text(preamble+resort+main,encoding='utf-8')
subprocess.run(['cl','/nologo','/std:c++17','/EHsc','/I',str(ROOT/'Code'),'caller.cpp'],cwd=out,check=True)
subprocess.run([str(out/'caller.exe')],cwd=out,check=True)
# Replay all retreat slots using the shipping Detour queries. The last logged
# capture step (trafficEB, 97.91) is one input, not a reconstruction of actor yaw.
shore = r'''
#include <cassert>
int main(int argc,char** argv) {
    std::string err;
    if (argc!=2 || !mesh.LoadFile(argv[1],&err)) return 2;
    CPlayer actor;
    // At the #14 start a wider projection by itself is insufficient. Only
    // a supported dry approach permits a short leg. Entry is not release.
    for (bool grounded : {false,true}) {
        Vec3 p(2116.25f,1882.14f,89.575f);
        BotBrain b; b.m_blackboard.grounded=grounded;
        b.m_trapResort.Begin(p.x,p.y,0);
        physicalEntry=true;
        b.RunTrapResort(actor,p);
        b.m_now=2.f; b.RunTrapResort(actor,p);
        if (!grounded) {
            if (b.m_trapResort.stepsRequested || b.m_trapResort.rejectedSlots!=1) return 20;
            continue;
        }
        Vec3 q=b.m_intent.destination;
        if (b.m_intent.trapLeg!=TrapLeg::MeshEntry || q.y>1880.55f || q.y<1880.45f || q.z<90.f) return 21;
        b.m_now=2.2f; b.RunTrapResort(actor,q);
        if (!b.m_trapResort.Active() || b.m_trapResort.Freed()) return 22;
    }
    physicalEntry=false;
    for (Vec3 p : {Vec3(2115.93f,1879.69f,90.12f), Vec3(2116.212f,1879.691f,90.125f),
                   Vec3(2116.25f,1882.14f,89.57f)})
    for (Vec3 target : {p+Vec3(1,0,0), Vec3(2115.34f,1879.85f,90.16f)}) {
        BotBrain b;
        b.m_trapResort.Begin(p.x,p.y,0);
        // boatturn7c #2: right was open for 3 m, left for a shorter retreat.
        // Staying physically pinned must not repeat the very same command.
        Vec3 previous;
        for (int i=0; i<6; ++i) {
            b.m_now=2.f*i;
            b.m_intent.destination=target;
            b.RunTrapResort(actor,p);
            if (!b.m_trapResort.Active() || kills) return 5;
            if (i%2==0) continue;
            auto goal=b.m_intent.destination;
            const float d=(goal-p).GetLength2D();
            printf("Shore TRAP4 start=(%.2f,%.2f) slot=%d step=%.2f\n",p.x,p.y,i+1,d);
            if (p.z<90) {
                if (d!=0 || b.m_trapResort.rejectedSlots!=(i+1)/2 || b.m_trapResort.stepsRequested) return 4;
                continue;
            }
            float a[]={p.x,p.y,p.z}, q[]={goal.x,goal.y,goal.z};
            if (d<2 || !mesh.PolyAt(q) || !mesh.RayClear(a,q)) return 3;
            if (b.m_intent.trapLeg!=TrapLeg::Step || d-b.m_intent.arrive < b.m_trapResort.freedDist) return 9;
            if (i>1 && (previous-p).x*(goal-p).x>=0.f) return 8;
            previous=goal;
            if (b.m_trapResort.stepsRequested!=(i+1)/2 || b.m_trapResort.rejectedSlots) return 7;
            BotBrain moved=b;
            moved.m_now+=0.1f;
            moved.RunTrapResort(actor,goal);
            if (moved.m_trapResort.Active() || kills) return 6;
        }
    }
}
'''
(out/'shore.cpp').write_text(preamble+resort+shore,encoding='utf-8')
detour=ROOT/'ThirdParty/recastnavigation/Detour'
subprocess.run(['cl','/nologo','/std:c++17','/EHsc','/DSHORE_MESH','/DDT_VIRTUAL_QUERYFILTER',
                '/I',str(ROOT/'Code'),'/I',str(detour/'Include'),'shore.cpp',str(BOTS/'BotNavMeshCore.cpp'),
                *map(str,sorted((detour/'Source').glob('*.cpp')))],cwd=out,check=True)
subprocess.run([str(out/'shore.exe'),str(ROOT/'Tools/RecastBake/meshes/Shore.navmesh')],cwd=out,check=True)
sys.exit(1 if fails else 0)
