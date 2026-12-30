"""Run the actual selection, memory and first-primary distance code against controlled observations."""
from pathlib import Path
import subprocess

root = Path(__file__).resolve().parents[1]
bots = root / "Code/CryGame/Bots"
out = root / "units/perception-caller"
for name in ("CryCommon/CryMath/Cry_Math.h", "CryCommon/CryEntitySystem/IEntity.h"):
    stub = out / name
    stub.parent.mkdir(parents=True, exist_ok=True)
    stub.write_text("#pragma once\n", encoding="ascii")

src = (bots / "BotCombat.cpp").read_text(encoding="utf-8-sig")
body = src[src.index("bool BotCombat::CanSee("):src.index("// wb_bot_pro_fire: true while an ally")]
fire = src[src.index("bool BotCombat::Attack("):src.index("// Detection can use eyes;")]
brain = (bots / "BotBrain.cpp").read_text(encoding="utf-8-sig")
distance = brain[brain.index("const float enemyD ="):brain.index("const float seenAge =")]
pre=r'''
#include <algorithm>
#include <cmath>
#include <cstring>
#include <cstdio>
#include <cassert>
#include "CryGame/Bots/BotConfig.h"
#include "CryGame/Bots/BotPsHold.h"
#include "CryGame/Bots/BotAimControl.h"
#include "CryGame/Bots/BotDifficulty.h"
#include "CryGame/Bots/BotAuditFixes.h"
#include "CryGame/Bots/BotVehicleTarget.h"
#define WB_LOG(...) ((void)0)
using EntityId=unsigned;
struct Vec3 {
 float x,y,z; Vec3(float a=0,float b=0,float c=0):x(a),y(b),z(c){}
 Vec3 operator-()const{return {-x,-y,-z};}
 Vec3 operator-(Vec3 v)const{return {x-v.x,y-v.y,z-v.z};}
 float Dot(Vec3 v)const{return x*v.x+y*v.y+z*v.z;}
 float GetLengthSquared()const{return Dot(*this);}
 float GetLength()const{return sqrtf(GetLengthSquared());}
 Vec3 GetNormalizedSafe(Vec3 alt)const{float n=GetLength();return n>0?Vec3(x/n,y/n,z/n):alt;}
 bool IsValid()const{return true;}
};
Vec3 FORWARD_DIRECTION(0,1,0);
struct SMovementState{Vec3 eyeDirection{0,1,0},weaponPosition;};
struct pe_status_dynamics{Vec3 v;};
struct IPhysicalEntity{bool GetStatus(pe_status_dynamics*){return false;}};
bool firing=false,quiet=false; struct IFireMode{bool IsFiring(){return firing;}} fm;
struct IWeapon{IFireMode*GetFireMode(int){return &fm;} int GetCurrentFireMode(){return 0;}};
struct CWeapon:IWeapon{bool IsSilencerAttached(){return quiet;}};
struct IItem{IItem*GetClass(){return this;}const char*GetName(){return "SCAR";}IItem*GetEntity(){return this;}IWeapon*GetIWeapon(){static CWeapon w;return &w;}};
struct IActor{
 EntityId id=1; Vec3 p; int GetHealth(){return 100;}EntityId GetEntityId(){return id;}
 IActor* GetEntity(){return this;} Vec3 GetWorldPos(){return p;} IActor& GetWorldTM(){return *this;}IActor&GetWorldRotation(){return *this;}
 Vec3 GetColumn1(){return FORWARD_DIRECTION;}IPhysicalEntity*GetPhysics(){return nullptr;}
 IItem*GetCurrentItem(){static IItem x;return id==2?&x:nullptr;} IActor* GetMovementController(){return this;} void GetMovementState(SMovementState&){}
};
class CActor:public IActor{};
enum{NANOMODE_SPEED=0,NANOMODE_CLOAK=2,NANOMODE_DEFENSE=3};
struct CNanoSuit{int mode=NANOMODE_DEFENSE;bool IsActive(){return true;}int GetMode(){return mode;}};
struct CPlayer:CActor {CNanoSuit suit;static CPlayer*FromIActor(IActor* i){return static_cast<CPlayer*>(i);}CNanoSuit*GetNanoSuit(){return &suit;}};
CPlayer target,other;
bool rival=false;
struct Game{
 int idx=0;Game*GetIGameFramework(){return this;}Game*GetIActorSystem(){return this;}
 IActor* GetActor(EntityId id){return id==2?&target:nullptr;}
 Game*CreateActorIterator(){idx=0;return this;}IActor* Next(){return idx++==0?&target:(rival && idx==2?&other:nullptr);}
} game,*g_pGame=&game;
using IActorIteratorPtr=Game*;
struct Env{bool pPhysicalWorld=true;}env,*gEnv=&env;
#include "CryGame/Bots/BotCombat.h"
namespace WarsBots {
unsigned g_scanCount=0;bool ray=true;
bool Enemy(IActor*t,CActor&){return t==&target || (rival && t==&other);}
struct BotWeapons{static IWeapon* Current(CActor&){static CWeapon w;return &w;}static bool HasAmmunition(CActor&,IWeapon&){return false;}static bool HasRockets(CActor&){return false;}};
Vec3 Eyes(IActor&a){return a.p;}
Vec3 BotCombat::AimPoint(IActor&t){return t.p;}
bool BotCombat::InClosedHull(IActor&){return false;}
void BotCombat::StopFire(){}
bool ClearRay(CActor&,IActor&,Vec3,Vec3,EntityId&){return ray;}
bool Sight(CActor&,IActor&,EntityId&){return ray;}
'''

post = r'''
}
using namespace WarsBots;
bool seek(BotCombat& m_combat, IActor* enemy, CActor& actor) {
    DISTANCE
    return ShouldSeekFirstPrimary(true,false,enemyD,false,false);
}
int main(){
 CPlayer me; target.id=2; other.id=3; other.p={0,6,0};
 auto p=BotProfile::Make(BotStyle::Universal,BotSkill::Veteran);ApplyDifficulty(p);
 int failures=0;
 auto check=[&](bool ok,const char* name){if(!ok){printf("FAIL %s\n",name);++failures;}};
 for(int mode=0;mode<5;mode++){
  BotCombat old,fresh;old.Configure(p);fresh.Configure(p);ray=true;target.p={0,20,0};target.suit.mode=NANOMODE_DEFENSE;
  for(int i=1;i<=10;i++)old.FindEnemy(me,0.1f*i);
  check(old.Target()==2 && old.Visible(),"acquire");
  check(old.Attack(me,target,1.f,false),"visible target passes initial fire checks");
  if(mode==0 || mode==3)target.suit.mode=NANOMODE_CLOAK;
  if(mode==2 || mode==4)ray=false;
  int leaks=0,wrongWeapon=0;
  for(int i=11;i<=52;i++){
   target.p={0,mode==4?5.f:((mode==1 || mode==3)?-1:1)*(20.f+(i-10)*.1f),0};
   IActor* remembered=old.FindEnemy(me,0.1f*i);fresh.FindEnemy(me,0.1f*i);
   if(fresh.Visible() || fresh.Target() || old.Visible() || old.LastPosition().y!=20.f ||
      old.LastAim().y!=20.f || old.LastSeen()!=1.f) ++leaks;
   if(!seek(old,remembered,me)) ++wrongWeapon;
   if(i==11)check(remembered==&target,"keep last contact");
   if(i==11)check(!old.Attack(me,target,1.1f,false),"do not shoot from memory");
  }
  printf("hidden route %d: leaks=%d weapon errors=%d\n",mode,leaks,wrongWeapon);
  check(!leaks && !wrongWeapon && !old.Target(),"loss and expiry");
  ray=true;target.p={0,18,0};target.suit.mode=NANOMODE_DEFENSE;
  old.FindEnemy(me,5.3f);check(!old.Visible(),"fresh reaction");
  for(int i=54;i<=64;i++)old.FindEnemy(me,0.1f*i);
  check(old.Visible() && old.LastPosition().y==18.f,"reacquire");
 }
 BotCombat c;c.Configure(p);
 for(int i=1;i<=10;i++)c.FindEnemy(me,.1f*i);
 rival=true;target.p={0,-15,0};
 for(int i=11;i<=19;i++){
  c.FindEnemy(me,.1f*i);
  check(c.Target()==2 && !c.Visible() && c.LastSeen()==1.f,"finish cannot re-observe");
 }
 for(int i=20;i<=34;i++)c.FindEnemy(me,.1f*i);
 check(c.Target()==3 && c.Visible(),"select visible rival");rival=false;
 ray=false;target.suit.mode=NANOMODE_DEFENSE;
 for(int i=0;i<3;i++){
   firing=true;quiet=i>0;target.p={0,i==2?6.f:25.f,0};BotCombat ear;ear.Configure(p);Vec3 pos;
   ear.FindEnemy(me,1.f);
   check(ear.Heard(1.f,.5f,pos)==(i!=1) && !ear.Visible() && !ear.Target(),"gunshot and silencer");
 }
 firing=false;BotCombat hit;hit.Configure(p);hit.NotifyDamage(2,1.f);
 hit.FindEnemy(me,1.1f);Vec3 initial,later;check(hit.Heard(1.1f,.2f,initial),"damage cue");
 target.p={0,27,0};hit.FindEnemy(me,1.2f);
 check(hit.Heard(1.2f,.2f,later) && later.y==initial.y && !hit.Visible(),"damage is not tracking");
 ray=true;BotConfig::Get().botPerception=0;target.p={0,-20,0};BotCombat legacy;legacy.Configure(p);
 legacy.FindEnemy(me,1.f);check(legacy.Visible(),"explicit legacy LOS mode");
 return failures;
}
'''
# The muzzle and friendly-lane stages have their own tests. Stop after the visual gate.
(out / "contacts.cpp").write_text(pre + body + fire + "return true; }\n" + post.replace("DISTANCE", distance), encoding="utf-8")
subprocess.run(["cl", "/nologo", "/std:c++17", "/EHsc", "/utf-8", "/I.", "/I", str(root / "Code"),
                "contacts.cpp"], cwd=out, check=True)
subprocess.run([str(out / "contacts.exe")], cwd=out, check=True)
