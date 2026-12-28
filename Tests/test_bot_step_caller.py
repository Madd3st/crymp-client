"""Replay the real SafeStep body against deterministic ray intersections (no engine)."""
from pathlib import Path
import subprocess

root = Path(__file__).resolve().parents[1]
src = (root / "Code/CryGame/Bots/BotMovement.cpp").read_text(encoding="utf-8")
step = src[src.index("bool BotMovement::SafeStep("):src.index("bool BotMovement::Move(")]
out = root / "units/step-caller"
out.mkdir(exist_ok=True, parents=True)
pre = r'''
#include <algorithm>
#include <cmath>
#include <cstdio>
using std::min; using std::max;
struct Vec3 {
    float x,y,z;
    Vec3(float X=0,float Y=0,float Z=0):x(X),y(Y),z(Z){}
    Vec3 operator+(Vec3 b)const{return {x+b.x,y+b.y,z+b.z};}
    Vec3 operator*(float s)const{return {x*s,y*s,z*s};}
    float Dot(Vec3 b)const{return x*b.x+y*b.y+z*b.z;}
};
enum {PE_STATIC=1,ent_all=255,ent_terrain=1,ent_static=2,ent_rigid=4,ent_sleeping_rigid=8,
      rwi_stop_at_pierceable=1,rwi_colltype_any=2};
struct IPhysicalEntity { int GetType(){return PE_STATIC;} } solid;
struct ray_hit { float dist; Vec3 pt,n; IPhysicalEntity* pCollider=&solid; int partid=0; };
struct CActor {
    CActor* GetEntity(){return this;} Vec3 GetWorldPos(){return {};}
    IPhysicalEntity* GetPhysics(){return &solid;} CActor* GetCurrentItem(){return nullptr;}
    CActor* GetEntityFromPhysics(IPhysicalEntity*){return nullptr;}
    unsigned GetId(){return 0;}
};
using IItem=CActor;
struct BotConfig {int physicsDiagnostics=0,qaMotion=0;static BotConfig Get(){return {};}};
#define WB_LOG(...) ((void)0)
enum Scene {Flat,Edge,Deep,Wall,Shoulder,Second,Center,Incline,Ledge,WaterWall,Gap,Ramp,Knee,Steep} scene;
struct World {
    int RayWorldIntersection(Vec3 p, Vec3 d,int mask,unsigned,ray_hit* h,int,IPhysicalEntity*,IPhysicalEntity* = nullptr){
        if(mask!=ent_all){
            if(scene==Edge || (scene==Gap && p.x>.55f && p.x<.9f))return 0;
            float z=scene==Deep ? -3.2f : scene==Incline ? .72f*p.x : scene==Ledge ? 2.8f : 0;
            if(scene==Ramp)z=.35f*p.x;
            if(p.z<z || p.z+d.z>z)return 0;
            h->pt=Vec3(p.x,p.y,z);h->n=Vec3(0,0,scene==Steep?.3f:1.f);h->dist=p.z-z;return 1;
        }
        auto hit=[&](float x,Vec3 n){
            if(x<p.x || x>p.x+d.x)return 0;
            h->dist=x-p.x;h->pt=p+Vec3(h->dist,0,0);h->n=n;return 1;
        };
        if(scene==Wall || scene==WaterWall)return hit(.18f,Vec3(-1,0,0));
        if(scene==Knee && p.z<.6f)return hit(.25f,Vec3(-1,0,0));
        if(scene==Center && p.y==0)return hit(.18f,Vec3(1,0,0));
        if((scene==Shoulder||scene==Second) && p.y>.29f){
            if(p.x<.178f)return hit(.178f,Vec3(1,0,0));
            if(scene==Second)return hit(.6f,Vec3(-1,0,0));
        }
        if(scene==Incline && p.z+d.z<.72f*(p.x+d.x))return hit(2.f,Vec3(-.58f,0,.81f));
        return 0;
    }
} world;
struct Env {World* pPhysicalWorld=&world;CActor* pEntitySystem=nullptr;} env,*gEnv=&env;
struct BotMovement {
'''
main = r'''
int main(){
    CActor a; BotMovement m; int failed=0;
    auto check=[&](Scene s,bool expected,bool retreat,bool wet=false){
        scene=s;
        const char* reason="";
        bool ok=m.SafeStep(a,{1,0,0},retreat?1.5f:2.7f,true,retreat?0.f:.16f,wet,reason EXTRA);
        if(ok!=expected){++failed;printf("FAIL scene=%d retreat=%d reason=%s\n",s,retreat,reason);}
    };
    check(Flat,true,false);
    check(Incline,true,false);
    check(Edge,false,false);
    check(Deep,false,false);
    check(Ledge,false,false);
    check(Wall,false,true);
    check(Shoulder,true,true);
    check(Shoulder,false,false);
    check(Center,false,true);
    check(Second,false,true);
    check(WaterWall,false,false,true);
    for (Scene s : {Flat,Gap,Ramp,Edge,Deep,Wall,Knee,Shoulder,Second,Ledge,Steep}) {
        scene=s;
        const char* reason="";
        bool ok=m.MeshEntryClear(a,{1.64f,0,s==Ramp?.574f:0.f},reason);
        if(ok!=(s==Flat || s==Ramp)){++failed;printf("FAIL entry scene=%d reason=%s\n",s,reason);}
    }
    return failed;
}
'''
signature = step[:step.index("{")].replace("BotMovement::", "")
entry = step[step.index("bool BotMovement::MeshEntryClear("):]
signature += ";\n" + entry[:entry.index("{")].replace("BotMovement::", "")
source = pre + signature + ";\n};\n" + step + main.replace(" EXTRA", ",retreat" if "bool retreat" in signature else "")
(out / "step.cpp").write_text(source, encoding="utf-8")
subprocess.run(["cl", "/nologo", "/std:c++17", "/EHsc", "step.cpp"], cwd=out, check=True)
subprocess.run([str(out / "step.exe")], cwd=out, check=True)
