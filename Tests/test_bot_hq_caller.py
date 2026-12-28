"""Real HQ probe caller. Deterministic engine boundaries, no credit for a mocked projectile."""
from pathlib import Path
import subprocess

root = Path(__file__).resolve().parents[1]
bots = root / "Code/CryGame/Bots"
source = (bots / "BotBrainHq.cpp").read_text(encoding="utf-8-sig")
header = (bots / "BotBrain.h").read_text(encoding="utf-8-sig")
fields = header[header.index("struct HqRun"):header.index("} m_hq;") + len("} m_hq;")]
caller = source[source.index("bool BotBrain::UpdateHqProbe("):source.index('static_assert(__LINE__')]
stub = r"""
#include <cassert>
#include <vector>
#include <cstdio>
#include <string>
#include "CryGame/Bots/BotHqProbe.h"
#include "CryGame/Bots/BotPSCapture.h"
#include "CryGame/Bots/BotTeamOrders.h"
using namespace WarsBots;
#define WB_LOG(...) ((void)0)
#define WBI(field, value) m_intent.field=(value)
#define WBI_MOVETO(d, a) do { m_intent.move=true; m_intent.destination=(d); m_intent.aim=(a); } while (0)
using EntityId=unsigned;
using ScriptHandle=unsigned;
struct Vec3 {
    float x=0,y=0,z=0;
    Vec3(float a=0,float b=0,float c=0): x(a),y(b),z(c) {}
    Vec3 operator+(Vec3 b)const{return {x+b.x,y+b.y,z+b.z};}
    Vec3 operator-(Vec3 b)const{return {x-b.x,y-b.y,z-b.z};}
    float Dot(Vec3 b)const{return x*b.x+y*b.y+z*b.z;}
    float GetLength()const{return sqrtf(Dot(*this));}
    float GetLength2D()const{return sqrtf(x*x+y*y);}
    bool IsValid()const{return true;}
    Vec3 GetNormalizedSafe(Vec3)const{float d=GetLength();return {x/d,y/d,z/d};}
};
const Vec3 FORWARD_DIRECTION(1,0,0);
struct AABB { Vec3 min,max; Vec3 GetCenter(){return {};} };
int pp=499, power=100, buys=0, shots=0, owner=1;
bool inZone=false, allowed=true, given=false, hasGun=false, selected=false, clearLane=true, enabled=true;
struct IScriptTable {};
struct SS {
    std::string fn;
    bool BeginCall(IScriptTable*,const char* f){fn=f;return true;}
    template<class P> void PushFuncParam(P){}
    void EndCall(int& v){v=fn=="GetPlayerPP"?pp:500;}
    void EndCall(float& v){v=float(power);}
    void EndCall(bool& v){
        if(fn=="IsInBuyZone"){v=inZone;return;}
        assert(fn=="WarsBotsBuy" && inZone);
        buys++; v=allowed; hasGun=allowed && given;
    }
} scripts;
using IScriptSystem=SS;
struct IEntity {
    IScriptTable table;
    IScriptTable* GetScriptTable(){return &table;}
    unsigned GetId(){return 10;} Vec3 GetWorldPos(){return {90,0,-3};}
    void GetWorldBounds(AABB&){}
} hqEntity;
struct Entities { IEntity* GetEntity(unsigned){return &hqEntity;} } entities;
struct Env { SS* pScriptSystem=&scripts; Entities* pEntitySystem=&entities; } env, *gEnv=&env;
struct CGameRules {
    int GetTeam(unsigned id){return id==10?2:(id==9?owner:1);}
    IEntity* GetEntity(){return &hqEntity;}
} rules;
struct IFireMode { int GetAmmoCount(){return 1;} } fireMode;
struct IWeapon {
    bool CanFire(){return true;}
    int GetCurrentFireMode(){return 0;}
    IFireMode* GetFireMode(int){return &fireMode;}
    void StartFire(){++shots;} void StopFire(){}
} gun;
struct IItem {
    unsigned GetEntityId(){return 11;}
    IWeapon* GetIWeapon(){return &gun;}
    bool CanSelect(){return true;}
} item;
struct SMovementState { Vec3 weaponPosition,fireDirection; };
struct CPlayer {
    Vec3 aim;
    CPlayer* GetEntity(){return this;} Vec3 GetWorldPos(){return {};}
    unsigned GetEntityId(){return 7;} int GetHealth(){return 100;}
    bool CheckInventoryRestrictions(const char*){return true;}
    bool GetLinkedVehicle(){return false;} bool GetInventory(){return true;}
    CPlayer* GetMovementController(){return this;}
    void GetMovementState(SMovementState& s){s.fireDirection=aim;}
    IItem* GetCurrentItem(){return selected?&item:nullptr;}
} player;
struct BotBrain;
struct BotInstance { CPlayer* GetActor()const{return &player;} const BotBrain& Brain()const; };
struct Game {
    Game& GetBotManager(){return *this;}
    template<class F> void ForEachBot(F){}
    Game* GetIGameFramework(){return this;} Game* GetIItemSystem(){return this;}
    void SetActorItem(CPlayer*, unsigned, bool){selected=true;}
    CGameRules* GetGameRules(){return &rules;}
} game, *g_pGame=&game;
struct Mesh {
    bool Project(const float*,float* out,float,float,float){out[0]=10;out[1]=out[2]=0;return true;}
    bool Reachable(const float*,const float*,float){return true;}
} mesh;
Mesh* CurrentNavMesh(){return &mesh;}
IItem* OwnedTac(CPlayer&){return hasGun?&item:nullptr;}
IEntity* EnemyHeadquarters(CGameRules&,int){return &hqEntity;}
void PSCaptureSnapshot(std::vector<PsCapturePoint>& v,CGameRules&,const float*){
    PsCapturePoint p;p.id=9;p.x=5;p.hasDestination=true;p.ownerTeam=owner;p.kind=int(PsKind::Prototype);v.push_back(p);
}
float HqHealth(IEntity&){return 5000;}
bool StrikeLane(CPlayer&,IEntity&,IItem&,Vec3,Vec3,float,CGameRules&,int){return clearLane;}
struct BotWeapons {static bool ReloadIfNeeded(CPlayer&,IWeapon&){return false;}};
enum class State {SEARCHING_ENEMY,ATTACKING};
enum class BotCombatIntent {None,Aim};
enum {NANOMODE_CLOAK=1,NANOMODE_DEFENSE=2};
struct BotBrain {
    float m_now=0;
    struct {bool swimming=false;int mode=0;} m_blackboard;
    struct {bool Visible(){return false;} void Reset(){}} m_combat;
    struct {Vec3 destination,aim;bool move=false;int suitMode=0;BotCombatIntent combat=BotCombatIntent::None;} m_intent;
    bool HqProbeEnabled(){return enabled;}
    void Change(State){} void TravelGait(float){}
    Vec3 Steer(Vec3,Vec3 p,int){return p;}
    void ExecuteIntent(CPlayer& p,float){p.aim=m_intent.aim;}
    bool UpdateHqProbe(CPlayer&,float);
"""
cases = r"""
BotBrain b;
const BotBrain& BotInstance::Brain()const{return b;}
bool tick(float t){b.m_now=t;b.m_intent={};return b.UpdateHqProbe(player,.1f);}
int main(){
    assert(!tick(1) && !buys); pp=500; power=99;
    assert(!tick(4)); power=100; owner=2;
    assert(!tick(7)); owner=1;
    assert(tick(10) && b.m_intent.move && !buys);
    owner=2;assert(!tick(11) && !b.m_hq.team);owner=1;
    inZone=true;allowed=false;
    assert(!tick(24) && buys==1 && !shots);allowed=true;
    assert(!tick(40) && buys==2 && !shots);given=true;
    clearLane=false;
    assert(tick(55) && buys==3 && b.m_intent.move && !shots);
    clearLane=true;
    assert(tick(56) && selected && !shots);
    assert(tick(57) && shots==1);
    assert(tick(57.1f) && shots==1);
    hasGun=false;assert(!tick(65) && shots==1 && !b.m_hq.team);
    enabled=false;assert(!tick(100) && buys==3);
    puts("PASS native HQ task caller (mocked world)");
}
"""
out = root / "units"
out.mkdir(exist_ok=True)
cpp = out / "BotHqCaller.cpp"
cpp.write_text(stub + fields + "\n};\n" + caller + cases, encoding="utf-8")
subprocess.run(["cl.exe", "/nologo", "/std:c++17", "/EHsc", "/I", str(root / "Code"), cpp.name],
               cwd=out, check=True)
subprocess.run([str(cpp.with_suffix(".exe"))], cwd=out, check=True)
