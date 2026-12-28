"""Compile the real PS squad and chase branches. Engine, geometry and route queries are fixtures."""
from pathlib import Path
import argparse
import subprocess

root = Path(__file__).resolve().parents[1]
parser = argparse.ArgumentParser()
parser.add_argument("--repo", type=Path, default=root)
parser.add_argument("--out", type=Path, default=root / "units")
args = parser.parse_args()
src = args.repo.resolve() / "Code/CryGame/Bots"
ps = (src / "BotBrainPowerStruggle.cpp").read_text(encoding="utf-8-sig")
squad = ps[ps.index("bool BotBrain::UpdatePSSquad("):ps.index("void BotBrain::ResetPSHold(")]
combat = (src / "BotBrainCombat.cpp").read_text(encoding="utf-8-sig")
chase = combat[combat.index("void BotBrain::UpdateChasing("):combat.index("void BotBrain::UpdateCombatPost(")]
capture = (src / "BotPSCapture.cpp").read_text(encoding="utf-8-sig")
guard = ""
if "const PsCapturePoint* PSContestedOrder(" in capture:
    begin = capture.index("const PsCapturePoint* PSContestedOrder(")
    guard = capture[begin:capture.index("\n}", begin) + 2]

stub = r"""
#include <cstdio>
#include <cstring>
#include "CryGame/Bots/BotTeamOrders.h"
#include "CryGame/Bots/BotPSCapture.h"
#include "CryGame/Bots/BotPsHold.h"
using namespace WarsBots;
#define WB_LOG(...) ((void)0)
#define WBI(field, value) m_intent.field=(value)
#define WBI_MOVETO(d, a) do { m_intent.move=true; m_intent.destination=(d); m_intent.aim=(a); } while (0)
struct Vec3 {
    float x=0, y=0, z=0;
    Vec3(float a=0,float b=0,float c=0): x(a),y(b),z(c) {}
    Vec3 operator+(Vec3 b) const {return {x+b.x,y+b.y,z+b.z};}
    Vec3 operator-(Vec3 b) const {return {x-b.x,y-b.y,z-b.z};}
    Vec3 operator*(float k) const {return {x*k,y*k,z*k};}
    float GetLength() const {return sqrtf(x*x+y*y+z*z);}
};
struct CPlayer {
    unsigned GetEntityId(){return 7;}
    CPlayer* GetEntity(){return this;}
    Vec3 feet;
    Vec3 GetWorldPos(){return feet;}
};
struct CGameRules {int GetTeam(unsigned){return 1;}};
struct Game {
    CGameRules rules;
    CGameRules* GetGameRules(){return &rules;}
    Game& GetBotManager(){return *this;}
    Game& Nav(){return *this;}
    void ReportStuck(Vec3,unsigned){}
} game, *g_pGame=&game;
struct BotConfig {
    int psHold=1, psCapture=1, psSquads=1, psVehicles=0, unstick=0, subExit=0, pathTrace=1;
    static BotConfig& Get(){static BotConfig config;return config;}
};
namespace BotMatch {
    struct ModeInfo {bool captureGoals=true; ModeInfo Policy(){return *this;}};
    ModeInfo Mode(CGameRules&){return {};}
}
TeamOrder order;
bool assigned=true, contested=false;
const TeamOrder* PSTeamOrder(unsigned actor,int team,CGameRules&){return actor==7 && team==1 && assigned? &order:nullptr;}
struct Commander {std::vector<PsCapturePoint> points;} commander;
Commander& Cmd(){return commander;}
bool PSInsideCapture(const PsCapturePoint& p,Vec3 v){return p.id==63 && fabsf(v.x)<=6 && fabsf(v.y)<=5 && fabsf(v.z)<2;}
bool PSBothTeamsInside(int target){return target==63 && contested;}
bool PSReserveBase(int,float*){return false;}
struct NavQueryBounds {};
struct NavMeshCore {bool Reachable(const float*,const float*,float,NavQueryBounds*){return false;}};
NavMeshCore* CurrentNavMesh(){return nullptr;}
enum class BotGait {Run,Sprint};
enum class BotCombatIntent {None,Fire,Aim};
enum class State {SEARCHING_ENEMY,CHASING_ENEMY};
const int NANOMODE_SPEED=1;
struct BotBrain {
    std::vector<PsCapturePoint> m_psPoints;
    struct {bool move=false, meshPath=false, strafe=false; Vec3 aim,destination,psGoal; int psOwner=0,suitMode=0;
        const char* psAction=""; BotGait gait=BotGait::Run; BotCombatIntent combat=BotCombatIntent::None;} m_intent;
    struct {bool Active(){return false;}} m_link,m_ladder,m_trapResort;
    struct {bool boarded=false;} m_ride;
    struct {struct Step {const float* point=nullptr;bool attempted=false,found=false;};
        void CancelShore(){} void CancelApproach(){} void ObserveOrder(int,bool){}
        Step Shore(NavMeshCore&,float,int,const float*,float,const float*,bool){return {};}
        Step Approach(int,float,const float*,NavMeshCore*,const float*){return {};}
    } m_travel;
    struct {float LastSeen(){return 0;} float SelectedAt(){return 1;} int Target(){return 0;}
        void Reset(){} void StopFire(){}} m_combat;
    struct {float fireRange=90,reaction=.2f,sprintChaseRange=25,blockedChasePatience=2; bool useSpeed=false;} m_profile;
    struct Board {float damagedUntil=0,waterZ=0,energy=0;bool swimming=false,waterValid=false,waterAllowed=false,blocked=false; int mode=0;} m_blackboard;
    bool WaterStartBounds(Board&,float,NavQueryBounds&){return false;}
    int m_number=1,m_actorId=7,m_psHoldTarget=0,m_psTarget=0,m_psOrderKind=-1,executions=0;
    bool m_psFight=false,m_psHoldBack=false,m_subSwim=false,m_meshPathActive=false,m_verbose=false,m_detour=false;
    float m_now=10,m_nextRepath=0,m_psSeenMark=0,m_chaseBlockedSince=0,m_patrolUntil=0,m_stateTime=0;
    bool detour=false;
    void ResetPSHold(int){m_psHoldTarget=0;}
    void Change(State){} void TravelGait(float){} bool BotPaceEnabled(){return false;}
    bool TryRide(CPlayer&,CGameRules&,const PsCapturePoint&,float){return false;}
    bool UpdatePSHold(CPlayer&,const PsCapturePoint&,int,Vec3){return false;}
    void ExecuteIntent(CPlayer&,float){++executions;}
    Vec3 Steer(Vec3,Vec3 to,int=0){return detour?Vec3(10,0,0):to;}
    bool UpdatePSSquad(CPlayer&,float,CGameRules&,int,const Vec3&);
    void UpdateChasing(CPlayer&,const Vec3&,const Vec3&,float,bool);
};
"""
cases = r"""
#define CHECK(x) if(!(x)){printf("FAIL line %d: %s\n",__LINE__,#x);return 1;}
int main(){
    CPlayer actor; BotBrain b;
    PsCapturePoint point; point.id=63; point.hasDestination=true; point.x=4;
    b.m_psPoints={point}; Cmd().points={point}; order.target=63; order.kind=PsKind::Factory;
    auto squad=[&](float x){b.m_intent={}; actor.feet=Vec3(x); return b.UpdatePSSquad(actor,.1f,game.rules,1,actor.feet);};
    CHECK(squad(-12) && b.executions==1 && b.m_intent.move && b.m_intent.destination.x==4);
    CHECK(squad(0) && !b.m_intent.move && !strcmp(b.m_intent.psAction,"capture_inside"));
    contested=true;
    CHECK(squad(0) && b.m_intent.move && !strcmp(b.m_intent.psAction,"contested_advance"));
    assigned=false; CHECK(!squad(0)); assigned=true;
    b.m_psPoints[0].hasDestination=false; CHECK(!squad(0));
    auto chase=[&](Vec3 target,bool visible=true){
        b.m_intent={}; b.UpdateChasing(actor,target,Vec3(13,1,1),20,visible);
        return b.m_intent.move;
    };
    CHECK(!chase(Vec3(13)) && b.m_intent.combat==BotCombatIntent::Fire && b.m_intent.aim.y==1);
    CHECK(!chase(Vec3(0,0,4),false) && b.m_intent.combat==BotCombatIntent::None);
    CHECK(chase(Vec3(4)));
    b.detour=true; CHECK(!chase(Vec3(4))); b.detour=false;
    order.hold=true; CHECK(!chase(Vec3(13))); order.hold=false;
    actor.feet=Vec3(-10); CHECK(chase(Vec3(13))); actor.feet=Vec3();
    assigned=false; CHECK(chase(Vec3(13))); assigned=true;
    order.target=99; CHECK(chase(Vec3(13))); order.target=63;
    contested=false; CHECK(chase(Vec3(13))); contested=true;
    BotConfig::Get().psSquads=0; CHECK(chase(Vec3(13)));
    puts("PASS actual UpdatePSSquad and UpdateChasing");
}
"""
out = args.out.resolve()
out.mkdir(parents=True, exist_ok=True)
cpp = out / "PsSquadCaller.cpp"
cpp.write_text(stub + guard + squad + chase + cases, encoding="utf-8")
subprocess.run(["cl.exe", "/nologo", "/std:c++17", "/EHsc", "/I", str(src.parents[1]), cpp.name],
               cwd=out, check=True)
raise SystemExit(subprocess.run([str(cpp.with_suffix(".exe"))], cwd=out).returncode)
