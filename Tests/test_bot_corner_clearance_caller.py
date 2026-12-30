"""Compile both real SteerCorners bodies and compare flag-OFF output bit for bit."""
from pathlib import Path
import subprocess
import argparse

root = Path(__file__).resolve().parents[1]
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--out', type=Path, default=root/'units/corner-caller')
args = parser.parse_args()
args.out.mkdir(parents=True, exist_ok=True)
current = (root/'Code/CryGame/Bots/BotBrainNavigation.cpp').read_text(encoding='utf8')
# Never compare the implementation to itself after committing the change.
baseline = 'be254bc3cfb001514ab438dc6dd4c1e158be2752'
before = subprocess.check_output(['git', 'show', baseline + ':Code/CryGame/Bots/BotBrainNavigation.cpp'], cwd=root, text=True, encoding='utf8')
def body(source):
    return source[source.index('Vec3 BotBrain::SteerCorners('):source.index('static_assert(__LINE__')]
pre = r'''
#include "CryGame/Bots/BotCorners.h"
#include <vector>
#include <cmath>
#include <cstring>
#include <cassert>
#include <cstdio>
using namespace WarsBots;
float fabs_tpl(float f){return std::fabs(f);}
struct Vec3 {float x=0,y=0,z=0;Vec3()=default;Vec3(float a,float b,float c):x(a),y(b),z(c){}
Vec3 operator-(Vec3 b)const{return {x-b.x,y-b.y,z-b.z};} float GetLength2D()const{return std::hypot(x,y);}};
struct NavQueryBounds{};
struct NavPathLink{int kind=0;}; enum {NavLinkLadder=4};
struct NavMeshCore {
 int projects=0,rays=0;bool open=true;
 bool Project(const float* q,float* s,float,float,float){++projects;std::memcpy(s,q,12);return int(q[0]*10)%5!=0;}
 bool RayClear(const float*,const float*,const NavQueryBounds*){++rays;return open;}
};
bool WaterStartBounds(int,float,NavQueryBounds&){return false;}
struct BotBrain {
 std::vector<Vec3> m_path;size_t m_pathIndex=0,m_cornerFor=size_t(-1);Vec3 m_pathStart;
 CornerPlan m_cornerPlan;bool m_cornerSlow=false,m_pathClearance=false;int m_blackboard=0;
 int link=-1;NavPathLink value;
 const NavPathLink* LinkAtCorner(size_t i){return int(i)==link?&value:nullptr;}
 Vec3 SteerCorners(NavMeshCore&,const Vec3&);
};
struct OldBrain:BotBrain {Vec3 SteerCorners(NavMeshCore&,const Vec3&);};
'''
main = r'''
int main(){
 unsigned seed=17;auto random=[&](){seed=seed*1664525u+1013904223u;return (seed%100000)*.001f;};
 for(int trial=0;trial<1000;++trial){
  BotBrain now;OldBrain old;now.m_pathStart={random(),random(),0};
  for(int j=0;j<7;++j)now.m_path.push_back({random(),random(),0});
  now.link=trial%3==0?3:-1;static_cast<BotBrain&>(old)=now;
  NavMeshCore n,o;n.open=o.open=trial%2==0;
  for(int tick=0;tick<50;++tick){
   const auto c=now.m_path[now.m_pathIndex];Vec3 feet{c.x+(random()-50)*.01f,c.y+(random()-50)*.01f,(tick%9==0)?3.f:0.f};
   auto a=now.SteerCorners(n,feet),b=old.SteerCorners(o,feet);
   assert(std::memcmp(&a,&b,sizeof a)==0);assert(now.m_pathIndex==old.m_pathIndex);
   assert(now.m_cornerFor==old.m_cornerFor && now.m_cornerSlow==old.m_cornerSlow);
   assert(now.m_cornerPlan.x==old.m_cornerPlan.x && now.m_cornerPlan.y==old.m_cornerPlan.y);
   assert(n.projects==o.projects && n.rays==o.rays);
  }
 }
 BotBrain clear;clear.m_pathStart={0,0,0};clear.m_path={{2,0,0},{2,2,0}};clear.m_pathClearance=true;
 NavMeshCore mesh;mesh.open=false;auto aim=clear.SteerCorners(mesh,{2,0,0});
 assert(aim.x==2 && aim.y==0 && clear.m_pathIndex==0 && mesh.projects==0 && mesh.rays==1);
 std::puts("Corner caller OK: 50000 legacy-equivalent ticks; new mode uses route points and checks early-pass ray");
}
'''
source = pre+body(current)+body(before).replace('BotBrain::SteerCorners', 'OldBrain::SteerCorners')+main
(args.out/'caller.cpp').write_text(source, encoding='utf8')
subprocess.run(['cl.exe', '/nologo', '/std:c++17', '/O2', '/EHsc', '/I'+str(root/'Code'), 'caller.cpp', '/Fe:caller.exe'], cwd=args.out, check=True)
subprocess.run([str((args.out/'caller.exe').resolve())], cwd=args.out, check=True)
