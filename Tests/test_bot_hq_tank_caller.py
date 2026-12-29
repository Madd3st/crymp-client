"""Compile the real tank search, lane and release decision with engine boundaries stubbed."""
from pathlib import Path
import subprocess

root = Path(__file__).resolve().parents[1]
bots = root / "Code/CryGame/Bots"
source = (bots / "BotBrainHqTank.cpp").read_text(encoding="utf-8-sig")
brain = (bots / "BotBrain.cpp").read_text(encoding="utf-8-sig")


def part(text, first, last):
    i = text.index(first)
    return text[i:text.index(last, i)]


code = r"""
#include "CryGame/Bots/BotHqTank.h"
#include "CryGame/Bots/BotConfig.h"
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
    Vec3 GetNormalizedSafe(Vec3)const{return *this*(1.f/GetLength2D());}
};
const Vec3 FORWARD_DIRECTION(0,1,0);
struct IVehicle {int GetAmmoCount(int){return 2;}} vehicle;
struct IEntity {} headquarters;
bool over=false,wall=false,ally=false,edge=false;
bool ClearTankRay(Vec3 a,Vec3 b,IVehicle&,IEntity*) {
    return !(a.x<110 && b.x>=110 && (wall || (edge && a.y>0.2f)));
}
bool HitsHq(IVehicle&,IEntity&,Vec3,Vec3){return !over;}
@LANE@
bool FriendlyBlast(int,int,Vec3,float){return ally;}
struct Weapon {
    bool ready=true;
    int fired=0,stopped=0;
    bool CanFire(bool=true){return ready;}
    void StartFire(){++fired;}
    void StopFire(){++stopped;}
    int GetProjectileId(){return fired;}
} gun;
using EntityId=int;
#define WB_LOG(...) ((void)0)
bool tick(float speed=0,float barrelError=0,float error=0,bool late=false) {
    auto *weapon=&gun,*fire=&gun;
    int ammo=0,team=1,r=0,*rules=&r;
    auto* v=&vehicle;
    auto* hq=&headquarters;
    const Vec3 up(0,0,1),center(220,0,7),muzzle(0,0,10);
    const bool friends=FriendlyBlast(0,team,center,100.f);
    struct {float hold;} t{late?-1.f:1.f};
    const float m_now=0;
    const float blast=100.f,distance=220.f;
    const HqTank::Ballistics shell{110,0.75f,55};
    struct Particle {float size=0.6f;} particle;
    struct Params {Particle* pParticleParams;} ammoParams{&particle};
    auto* params=&ammoParams;
    const float bore=particle.size*0.5f;
    @SOLUTION@
    Vec3 target;
    float rise=0;
    if (!solution(muzzle,target,rise,0.f)) return true;
    const Vec3 shot(1,0,rise/distance);
    @RELEASE@
    return false;
}
bool local=true;
bool LocalShoreRange(){return local;}
const char* loss(bool alive=true,bool present=true,bool same=true,bool seated=true,bool playing=true){
    struct {int team=1,vehicle=4; bool boarded=true;} t;
    struct Tank {int GetOwnerId(){return 0;} bool IsDestroyed(){return false;}} tank;
    struct Seat {bool IsDriver(){return true;} int GetPassenger(){return 7;}} driver;
    struct Rules {int GetTeam(int){return 1;}} game;
    struct Actor {
        int hp; Tank* link;
        int GetHealth(){return hp;}
        Tank* GetLinkedVehicle(){return link;}
    } actor{alive?100:0,seated?&tank:nullptr};
    int team=same?1:2,id=7;
    bool owned=true;
    auto* v=present?&tank:nullptr;
    auto* seat=present?&driver:nullptr;
    auto* rules=&game;
    @ABORT@
    return stop;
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
    puts("HQ tank search, abort, aim and fire caller PASS");
}
"""
code = (code.replace("@LANE@", part(source, "bool TankLane(", "// The entity bounds"))
        .replace("@ABORT@", part(source, "const char* stop=HqTank::Abort", "if (stop ||"))
        .replace("@GATE@", part(brain, "if ((m_tank.actor ||", "if (BotConfig::Get().qaMotion"))
        .replace("@SOLUTION@", part(source, "auto solution=", "auto& search="))
        .replace("@RELEASE@", part(source, "if (!HqTank::Ready(", "const EntityId projectile=")))
out = root / "units/hq-tank"
out.mkdir(parents=True, exist_ok=True)
unit = out / "caller.cpp"
unit.write_text(code, encoding="utf-8")
subprocess.run(["cl", "/nologo", "/std:c++17", "/EHsc", "/I", str(root / "Code"), unit.name],
               cwd=out, check=True)
subprocess.run([str(out / "caller.exe")], cwd=out, check=True)
# Test-PSDamage.ps1 builds the project's engine-free Lua interpreter in the same CI job.
subprocess.run([str(root / "units/qa-lua.exe"), "Tests/HqTank.lua"], cwd=root, check=True)
