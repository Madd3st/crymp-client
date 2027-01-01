"""Compile the real tank search, lane and release decision with engine boundaries stubbed."""
from pathlib import Path
import subprocess

root = Path(__file__).resolve().parents[1]
bots = root / "Code/CryGame/Bots"
source = (bots / "BotBrainHqTank.cpp").read_text(encoding="utf-8-sig")
brain = (bots / "BotBrain.cpp").read_text(encoding="utf-8-sig")
header = (bots / "BotBrain.h").read_text(encoding="utf-8-sig")
recovery = (bots / "BotBrainRecovery.cpp").read_text(encoding="utf-8-sig")


def part(text, first, last):
    i = text.index(first)
    return text[i:text.index(last, i)]


code = r"""
#include "CryGame/Bots/BotHqTank.h"
#include "CryGame/Bots/BotUnstick.h"
#include "CryGame/Bots/BotConfig.h"
#include "CryGame/Bots/BotPSBuy.h"
#include "CryGame/Bots/BotStickyOrders.h"
#include <cassert>
#include <cstdio>
#include <cstring>
using namespace WarsBots;
bool narrow=false,tilt=false,post=false;
NavMeshCore::NavMeshCore()=default;
NavMeshCore::~NavMeshCore()=default;
bool NavMeshCore::Project(const float* p,float* q,float,float,float,bool) const {
    std::copy(p,p+3,q);
    if (tilt) q[2]=10+0.3f*p[1];
    if (post && fabs(p[0]-2)<0.6f && fabs(p[1]-1)<0.6f) return false;
    return p[0]>=-3 && p[0]<42 && fabs(p[1])<(narrow?1.5:3.0);
}
bool ledge=false; // the pad x<6 is a separate mesh island
bool NavMeshCore::RayClear(const float* a,const float* b,const NavQueryBounds*) const {return !ledge || (a[0]<6)==(b[0]<6);}
struct Vec3 {
    float x,y,z;
    Vec3(float a=0,float b=0,float c=0):x(a),y(b),z(c){}
    Vec3 operator+(Vec3 b)const{return {x+b.x,y+b.y,z+b.z};}
    Vec3 operator-(Vec3 b)const{return {x-b.x,y-b.y,z-b.z};}
    Vec3 operator-()const{return {-x,-y,-z};}
    Vec3 operator*(float s)const{return {x*s,y*s,z*s};}
    float GetLength2D()const{return std::hypot(x,y);}
    bool IsValid()const{return true;}
    float GetLength()const{return std::hypot(GetLength2D(),z);}
    Vec3 Cross(Vec3 b)const{return {y*b.z-z*b.y,z*b.x-x*b.z,x*b.y-y*b.x};}
    Vec3 GetNormalizedSafe(Vec3 fallback)const{return GetLength()?*this*(1.f/GetLength()):fallback;}
};
const Vec3 FORWARD_DIRECTION(0,1,0);
struct IVehicle {int GetAmmoCount(int){return 2;}} vehicle;
struct IEntity {} headquarters;
bool over=false,wall=false,ally=false,edge=false,lip=false;
bool ClearTankRay(Vec3 a,Vec3 b,IVehicle&,IEntity*) {
    if (lip && a.x>6 && a.x<8 && a.z>10) return false;
    return !(a.x<110 && b.x>=110 && (wall || (edge && a.y>0.2f)));
}
bool HitsHq(IVehicle&,IEntity&,Vec3,Vec3){return !over;}
@LANE@
bool FriendlyBlast(int,int,Vec3,float){return ally;}
struct Helper {
    Vec3 direction;
    const Helper& GetWorldTM(){return *this;}
    Vec3 GetTranslation()const{return {0,0,10};}
    Vec3 GetColumn1()const{return direction;}
} helper;
constexpr float WEAPON_HIT_RANGE=2000;
struct Weapon {
    Vec3 path;
    Vec3 GetProbableHit(float){return {220,0,10};}
    Vec3 GetFiringPos(Vec3 hit){assert(hit.x==220);return helper.GetTranslation();}
    Vec3 GetFiringDir(Vec3 hit,Vec3 pos){assert(hit.x==220 && pos.z==10);return path;}
    float GetSpread(){return 0;}
    Vec3 GetFiringVelocity(Vec3){return {};}
    bool ready=true;
    int fired=0,stopped=0;
    bool CanFire(bool=true){return ready;}
    void StartFire(){++fired;}
    void StopFire(){++stopped;}
    int GetProjectileId(){return fired;}
} gun;
using EntityId=int;
#define WB_LOG(...) ((void)0)
bool tick(float speed=0,float barrelMiss=0,float shotMiss=0,bool late=false) {
    auto *weapon=&gun,*fire=&gun;
    int ammo=0,team=1,r=0,*rules=&r;
    auto* v=&vehicle;
    auto* hq=&headquarters;
    const Vec3 up(0,0,1),center(220,0,7),muzzle(0,0,10);
    const bool friends=FriendlyBlast(0,team,center,100.f);
    struct {float hold;} t{late?-1.f:1.f};
    const float m_now=0;
    const float blast=100.f;
    const HqTank::Ballistics shell{110,0.75f,55};
    struct Particle {float size=0.6f;} particle;
    struct Params {Particle* pParticleParams;} ammoParams{&particle};
    auto* params=&ammoParams;
    const float bore=particle.size*0.5f;
    const Vec3 pivot(0,0,2);
    const float length=7;
    @SOLUTION@
    const Vec3 heading(0,1,0);
    Vec3 predicted,point;
    float elevation=0;
    if (!wall && !over) {
        assert(solution({0,0,8},point,elevation,0,&heading,&predicted));
        assert(predicted.x>6.9f && predicted.z>10.f);
        lip=true;
        assert(solution(muzzle,point,elevation,0));
        assert(!solution({0,0,8},point,elevation,0,&heading,&predicted));
        lip=false;
    }
    Vec3 target;
    float rise=0;
    if (!solution(muzzle,target,rise,0.f)) return true;
    const Vec3 aim=target+up*rise;
    auto* cannon=&helper;
    auto* single=&gun;
    helper.direction=(aim-muzzle+Vec3(0,barrelMiss,0)).GetNormalizedSafe(FORWARD_DIRECTION);
    gun.path=(aim-muzzle+Vec3(0,shotMiss,0)).GetNormalizedSafe(FORWARD_DIRECTION);
    const Vec3 pos=muzzle;
    auto end=[](const char*){return true;};
    @SAMPLE@
    @RELEASE@
    return false;
}
bool local=true;
bool LocalShoreRange(){return local;}
struct BotMatch {static bool IsPowerStruggle(int){return true;}};
const char* loss(bool live=true,bool present=true,bool same=true,bool seated=true,bool playing=true,
                 bool boarded=true,int owner=0,int passenger=0){
    struct {int team=1,vehicle=4,actor=7; bool boarded,grant;} t{1,4,7,boarded,BotConfig::Get().qaHqTank==1};
    struct Tank {int owner; int GetOwnerId(){return owner;} bool IsDestroyed(){return false;}} tank{owner};
    struct Seat {int who; bool IsDriver(){return true;} int GetPassenger(){return who;}} driver{boarded?7:passenger};
    struct Rules {int GetTeam(int){return 1;} operator int(){return 1;}} game;
    struct Actor {
        int hp; Tank* link;
        int GetHealth(){return hp;}
        Tank* GetLinkedVehicle(){return link;}
    } actor{live?100:0,seated?&tank:nullptr};
    int team=same?1:2,id=7;
    bool owned=true;
    auto* v=present?&tank:nullptr;
    auto* seat=present?&driver:nullptr;
    auto* rules=&game;
    @ABORT@
    if (stop || t.boarded) return stop;
    const char* result="waiting";
    auto approach=[&]() {
        auto end=[&](const char* why){result=why;return false;};
        @LOCK@
        return true;
    };
    return approach() ? "approach" : result;

}
bool rolls=false,doorOpen=false;
int rollCalls=0,approaches=0;
@TASK@} walk;
bool oneSpot=false;
// Compile the actual failed-chain handler. The order retry belongs to a different task.
void failWalk(RidePoint goalPos,RidePoint last,bool intermediate=false,int stuckNear=0,
              UnstickStep step=UnstickStep::Wait){
    auto& m_tank=walk;
    struct Actor {EntityId GetEntityId()const{return 7;}} actor;
    Vec3 m_pathGoal(goalPos[0],goalPos[1],goalPos[2]),m_unstickTo(last[0],last[1],last[2]);
    bool m_unstickHasNext=intermediate, muted=false;
    float location[3]={}, m_now=9;
    int dummy=0,*mesh=&dummy;
    auto UnstickAtSlowLadder=[](int*){return false;};
    struct Travel {
        struct Retry {bool attempted=false; float point[3]={};};
        Retry Failure(int,float,const float*,const float*,const float*){return {};}
    } m_travel;
    @FAIL@
}
void dieOnFoot(){
    auto& m_tank=walk;
    @DEATH@
}
void detour(float m_now){
    struct Mesh {
        bool Ready() const {return true;}
        bool Reachable(const float*,const float* to,float,const void*) const {return doorOpen || to[0]>1;}
        bool Project(const float* p,float* q,float,float,float) const {
            std::copy(p,p+3,q);
            if (oneSpot) {q[0]=6; q[1]=0.1f;}
            return true;
        }
    } sheet, *mesh=&sheet;
    struct Body {Body* GetEntity(){return this;}} actor;
    int tank=0,*v=&tank,m_blackboard=0,id=7;
    using NavQueryBounds=int;
    auto WaterStartBounds=[](int,float,int&){return false;};
    auto TankCanRoll=[](int&,Body&,const Vec3&,const Vec3&){++rollCalls; return rolls;};
    auto World=[](const RidePoint& p){return Vec3(p[0],p[1],p[2]);};
    auto& t=walk;
    const Vec3 pos(0,0,10),feet(50,0,10);
    const RidePoint from={50,0,10},door={0,0,10},park={0,0,10};
#undef WB_LOG
#define WB_LOG(...) (++approaches)
    @DETOUR@
}
// Where the buyer walks: the way round, the proven line to the tank, then its door.
Vec3 walkTo(RidePoint from,bool leading,bool direct){
    struct {bool leading,direct; RidePoint via;} t={leading,direct,{0,-20,10}};
    auto World=[](const RidePoint& p){return Vec3(p[0],p[1],p[2]);};
    const Vec3 pos(0,0,10),goal(3,0,10);
    const RidePoint park={0,0,10};
    @LEG@
    return leg;
}
int calls=0;
struct {int actor=0;} m_tank;
bool UpdateHqTank(int,float){++calls;return true;}
void dispatch(){
    int actor=0,decisionTime=0;
    @GATE@
}
bool blockedSlope(){ // 0.35 is refused by the gentle pass and allowed by the fallback
    NavMeshCore mesh;
    return !HqTank::Strip(mesh,{0,0,10},{4,0,11.4f},0,2) && HqTank::Strip(mesh,{0,0,10},{4,0,11.4f},0,2,0.42f);
}
int main(){
    assert(BotConfig::Get().psTacTank==0);
    dispatch(); assert(calls==0);
    BotConfig::Get().qaHqTank=1;
    dispatch(); assert(calls==1);
    using namespace HqTank;
    assert(!loss());
    assert(!strcmp(loss(false),"driver_dead"));
    assert(!strcmp(loss(true,false),"tank_lost"));
    assert(!strcmp(loss(true,true,false),"owner_changed"));
    assert(!strcmp(loss(true,true,true,false),"driver_lost"));
    assert(!strcmp(loss(true,true,true,true,false),"match_end"));
    local=false; assert(!strcmp(loss(),"disabled")); local=true;
    BotConfig::Get().qaHqTank=0; assert(!strcmp(loss(),"disabled"));
    BotConfig::Get().psTacTank=1;
    local=false; dispatch(); assert(calls==2 && !loss());
    BotConfig::Get().qaHqTank=1; assert(!strcmp(loss(),"disabled"));
    BotConfig::Get().qaHqTank=0;
    assert(!strcmp(loss(false,true,true,false,true,false,7),"waiting"));
    assert(!strcmp(loss(true,true,true,false,true,false,7),"approach"));
    assert(!strcmp(loss(true,true,true,false,true,false,0),"lock_lost"));
    assert(!strcmp(loss(true,true,true,false,true,false,7,8),"lock_lost"));
    assert(!strcmp(loss(true,true,true,false,true,false,8),"owner_changed"));
    std::vector<Candidate> bots={{1,810,90,true},{2,749,1,true},{3,750,50,true},{4,910,5,false},{5,40,30,true}};
    Plan p; p.price=750; p.Select(bots,0,0);
    assert(p.buyer==3 && !p.saver && p.Spendable(3,780)==30 && p.Spendable(1,810)==810);
    p={}; p.factory=8; p.Select(bots,0,3);
    assert(!p.buyer && !p.saver && p.Guard(2) && p.Guard(5) && p.Guard(3) && !p.Guard(4) && !p.Guard(1));
    std::vector<TeamBot> team;
    for (auto& b:bots) { TeamBot bot{b.id}; bot.tankGuard=p.Guard(b.id); team.push_back(bot); }
    std::vector<TeamTarget> targets={{8,PsKind::Prototype,1,true},{9,PsKind::Energy,0,true}};
    auto orders=PlanStickyOrders(targets,team,1,1,TeamEvent::None,{}, {}, {});
    assert(orders.size()==team.size());
    for (auto& o:orders) assert((o.hold && o.target==8)==(o.bot==2 || o.bot==3 || o.bot==5));
    for (auto& b:team) b.tankGuard=0;
    orders=PlanStickyOrders(targets,team,1,2,TeamEvent::None,orders,{}, {});
    assert(std::count_if(orders.begin(),orders.end(),[](auto& o){return o.hold && o.target==8;})==1);
    bots={{1,390,3,true},{2,620,1,false},{3,540,2,true}};
    p={}; p.price=750; p.Select(bots,0,0);
    assert(!p.buyer && p.saver==2);
    PsBuyInput in; in.pp=p.Spendable(2,620); assert(!ChoosePsBuy(in).buyPrimary);
    in.pp=p.Spendable(2,800); assert(ChoosePsBuy(in).primaryPrice==50);
    in.pp=p.Spendable(1,390); assert(ChoosePsBuy(in).primaryPrice==125);
    detour(1); assert(!walk.routed && !walk.leading && approaches==1 && rollCalls==kAround);
    detour(1.5f); assert(rollCalls==kAround);          // one search a second
    detour(2.1f); assert(rollCalls==2*kAround && approaches==1);
    rolls=true; detour(3.2f); assert(walk.routed && walk.leading && approaches==2);
    const int used=rollCalls; detour(9); assert(rollCalls==used);
    walk.actor=7; walk.vehicle=4;
    const RidePoint first=walk.via,other={6,0,15};
    failWalk(first,first,true); assert(walk.leading); // unrelated intermediate corner
    failWalk(first,first,false,1); assert(walk.leading); // another bot is blocking
    failWalk(first,other); assert(walk.leading); // different floor
    failWalk(other,first); assert(walk.leading); // stale path
    walk.actor=9; failWalk(first,first); assert(walk.leading);
    walk.actor=7; walk.vehicle=0; failWalk(first,first); assert(walk.leading);
    walk.vehicle=4; walk.boarded=true; failWalk(first,first); assert(walk.leading);
    walk.boarded=false;
    // The usual first backoff replans the walk. Only the escalation to Wait replaces its goal.
    failWalk(first,first,false,0,UnstickStep::None);
    if (!walk.routed || !walk.leading || walk.via!=first) {
        puts("FAIL: buyer discarded a recoverable path on the first failure"); return 1;
    }
    failWalk(first,first);
    detour(10);
    if (!walk.leading || RideDistance(first,walk.via)<1.5f) {
        puts("FAIL: buyer reused the failed final detour or lost a reachable alternative"); return 1;
    }
    const auto second=walk.via;
    failWalk(second,second);
    oneSpot=true; detour(11); assert(!walk.routed && !walk.leading && !walk.direct);
    const float retryAt=walk.route; detour(11.5f); assert(walk.route==retryAt);
    oneSpot=false; detour(12); assert(walk.leading && walk.via!=first && walk.via!=second);
    failWalk(walk.via,walk.via);
    const int beforeDoor=rollCalls;
    doorOpen=true; detour(13); assert(walk.routed && !walk.leading && !walk.direct && rollCalls==beforeDoor);
    dieOnFoot(); doorOpen=false; detour(14); assert(walk.leading && walk.via==first);
    walk={}; doorOpen=true; detour(15); assert(walk.routed && !walk.leading && rollCalls==beforeDoor+1);
    assert(walkTo({0,-40,10},true,false).y==-20);
    assert(walkTo({0,-21,10},true,false).x==0 && walkTo({0,-21,10},true,false).y==0);
    assert(walkTo({0,-8,10},false,true).x==0);
    assert(walkTo({0,-5,10},false,true).x==3 && walkTo({0,-40,10},false,false).x==3);
    NavMeshCore mesh;
    auto grade=[](RidePoint p){return p[0]<20?3:p[0]<28?2:p[0]<32?1:0;};
    Search s;
    assert(s.Step(mesh,{0,0,10},0,grade) && s.route.front()[0]==32 && s.risk==0);
    assert(!Strip(mesh,{0,0,10},{4,0,12},0,2));
    tilt=true;
    assert(!Strip(mesh,{8,0,10},{12,0,10},0,2) && Strip(mesh,{8,0,10},{12,0,10},0,2,0.42f));
    tilt=false;
    post=true;
    assert(!Strip(mesh,{2,-0.5f,10},{2.2f,-0.5f,10},0,2));
    post=false;
    assert(Strip(mesh,{2,-0.5f,10},{2.2f,-0.5f,10},0,2));
    ledge=true;
    Search island;
    assert(island.Step(mesh,{0,0,10},0,grade) && island.route.empty());
    Search pad;
    auto roll=[](const RidePoint& p){return p[0]>=6 && fabs(p[1])<0.1f;};
    while (!pad.Step(mesh,{0,0,10},0,grade,roll)) {}
    assert(!pad.route.empty() && pad.route.front()[0]>=32 && pad.route.back()[0]<=12 && pad.route.back()[0]>=6);
    assert(pad.slope<0.2f && blockedSlope());
    ledge=false;
    narrow=true;
    Search blocked;
    assert(blocked.Step(mesh,{0,0,10},0,grade) && blocked.route.empty());
    Ballistics tac{110,0.75f,55};
    float rise=0;
    assert(tac.Aim(220,0,rise) && fabs(rise-1.50007f)<0.001f);
    assert(tac.Aim(440,25,rise) && fabs(rise-6.03f)<0.01f);
    assert(!tac.Aim(8000,0,rise) && !tac.Aim(0,0,rise));
    wall=true; tick(); wall=false;
    ally=true; tick(); ally=false;
    edge=true; tick(); edge=false;
    over=true; tick(); over=false;
    gun.ready=false; tick(); gun.ready=true;
    tick(2); tick(0,3); tick(0,0,3);
    assert(!gun.fired);
    tick();
    assert(gun.fired==1 && gun.stopped==1);
    ally=true; tick(); assert(gun.fired==1);
    tick(0,0,0,true); assert(gun.fired==2);
    puts("HQ tank flags, buyer, savings, cover, return, search, barrel and fire caller PASS");
}
"""
code = (code.replace("@LANE@", part(source, "Vec3 FutureMuzzle(", "// The entity bounds"))
        .replace("@ABORT@", part(source, "const auto& cfg=BotConfig::Get();", "if (stop ||"))
        .replace("@LOCK@", part(source, "if (v->GetOwnerId()!=id", "if ((pos-feet)"))
        .replace("@SAMPLE@", part(source, "const Vec3 hit=single->", "// Give team mates"))
        .replace("@GATE@", part(brain, "if ((m_tank.actor ||", "if (BotConfig::Get().qaMotion"))
        .replace("@TASK@", part(header, "struct TankTask {", "} m_tank;"))
        .replace("@FAIL@", part(recovery.split("case UnstickEvent::Failed:",1)[1],
                                "if (!muted && !stuckNear && mesh)", "m_nextRepath=m_minRepath=0;"))
        .replace("@DEATH@", part(brain, "m_tank.routed=", "UpdateHqTank(actor,dt);"))
        .replace("@DETOUR@", part(source, "if (!t.routed && m_now>=t.route)", "if (t.leading && RideDistance"))
        .replace("@LEG@", part(source, "if (t.leading && RideDistance", "Change(State::SEARCHING_ENEMY);\n            WBI_MOVETO(t.direct"))
        .replace("@SOLUTION@", part(source, "auto solution=", "auto& search="))
        .replace("@RELEASE@", part(source, "const Vec3 impact=origin+", "const EntityId projectile=")))
out = root / "units/hq-tank"
out.mkdir(parents=True, exist_ok=True)
unit = out / "caller.cpp"
unit.write_text(code, encoding="utf-8")
subprocess.run(["cl", "/nologo", "/std:c++17", "/EHsc", "/I", str(root / "Code"), unit.name],
               cwd=out, check=True)
subprocess.run([str(out / "caller.exe")], cwd=out, check=True)
# Test-PSDamage.ps1 builds the project's engine-free Lua interpreter in the same CI job.
subprocess.run([str(root / "units/qa-lua.exe"), "Tests/HqTank.lua"], cwd=root, check=True)
