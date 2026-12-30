// Engine-free replay of the production route postprocess; input from corner_clearance_replay.py.
#include "CryGame/Bots/BotNavMeshCore.h"
#include "CryGame/Bots/BotCorners.h"
#include "CryGame/Bots/BotCornerClearance.h"
#include <chrono>
#include <fstream>
#include <iostream>
#include <sstream>
#include <iomanip>
#include <cassert>
#include <cstring>
using namespace WarsBots;
static double ms(std::chrono::steady_clock::time_point t) {return std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-t).count();}
static float distance(NavMeshCore& mesh,const float* p) {float d=0,n[2];return mesh.WallClearance(p,.8f,d,n)?d:-1;}
// Two nearly opposing segments and a centre error under the final 6.25 mm
// search step identify narrow passages without assuming that a door is present.
static bool narrowCentre(NavMeshCore& mesh,const float* p)
{
    std::vector<float> walls;
    if (!mesh.ClearanceWalls(p,walls)) return false;
    struct Side {float dx,dy,d;};
    std::vector<Side> sides;
    for (size_t j=0;j+3<walls.size();j+=4)
    {
        const float ax=walls[j]-p[0], ay=walls[j+1]-p[1];
        const float vx=walls[j+2]-walls[j], vy=walls[j+3]-walls[j+1];
        const float n=vx*vx+vy*vy;
        if (n<1e-10f) continue;
        const float t=std::clamp(-(ax*vx+ay*vy)/n,0.f,1.f);
        const float dx=ax+t*vx, dy=ay+t*vy, d=std::hypot(dx,dy);
        if (d>=.415f || d<=1e-5f) continue;
        for (const auto& other:sides)
            if (dx*other.dx+dy*other.dy<-.98f*d*other.d && d+other.d<.8f &&
                std::abs(d-other.d)<=.0125f) return true;
        sides.push_back({dx,dy,d});
    }
    return false;
}

// Probe for a 10 cm margin against the actual, fixed final neighbours.
// "blocked" means at least one sampled point has room but none is visible
// from both neighbours. A finite probe cannot prove no other route exists.
static const char* residual(NavMeshCore& mesh,const float* p,const float* a,const float* b)
{
    bool found=false;
    for (float radius:{.15f,.25f,.40f,.60f})
        for (int i=0;i<16;++i)
        {
            const float angle=i*.3926990817f;
            float q[]={p[0]+radius*std::cos(angle),p[1]+radius*std::sin(angle),p[2]}, sn[3];
            if (!mesh.ClearanceProject(q,sn) || distance(mesh,sn)<.1f) continue;
            found=true;
            if (mesh.DryWalkSegment(a,sn) && mesh.DryWalkSegment(sn,b)) return "other";
        }
    return found?"blocked":"other";
}

int main(int argc,char** argv) {
    if(argc!=5)return 2;
    NavMeshCore mesh;std::ifstream links(argv[2]),samples(argv[3]);std::ostringstream text;text<<links.rdbuf();
    if(!mesh.LoadFile(argv[1])||!links||!samples||!mesh.LoadLinkKinds(text.str().c_str()))return 3;
    mesh.SetLinkMask(NavLinkFlag(NavLinkDrop)|NavLinkFlag(NavLinkJump)|NavLinkFlag(NavLinkStrength)|NavLinkFlag(NavLinkLadder));
    std::ofstream corners(argv[4]);
    corners<<std::setprecision(9); // preserve float comparisons at the .1/.4 m thresholds
    corners<<"id,index,final,link,angle,short,projection_rejected,raw,legacy,after,legacy_bad_legs,new_bad_legs,moved,x,y,z,raw_bad_legs,dry,raw_in,raw_out,narrow,residual\n";
    std::cout<<"id,ok,reason,points,changed,query_ms,clearance_ms\n";
    int id,bot,layered,water;float a[3],b[3],lift;
    while(samples>>id>>bot>>layered>>water>>lift>>a[0]>>a[1]>>a[2]>>b[0]>>b[1]>>b[2]) {
        NavCostContext cost;cost.botSeed=unsigned(bot)*2654435761u;mesh.SetCostContext(layered?&cost:nullptr);
        NavQueryBounds bounds=WaterQueryBounds(lift);
        std::vector<float> xyz;std::vector<NavPathLink> path;const char* reason="none";
        bool dry=false;
        auto t=std::chrono::steady_clock::now();bool ok=mesh.FindPathLinks(a,b,xyz,path,&reason,water?&bounds:nullptr,nullptr,&dry);double query=ms(t);
        auto raw=xyz,legacy=xyz;std::vector<bool> fixed(xyz.size()/3,false),rejected(fixed.size(),false);std::vector<float> angles(fixed.size(),0);
        for(const auto& l:path)for(int i=l.corner;i<=l.corner+1;++i)if(i>=0&&size_t(i)<fixed.size())fixed[i]=true;
        for(size_t i=0;i+1<xyz.size()/3;++i) {
            if(fixed[i])continue;
            const float* prev=i?&raw[(i-1)*3]:a;const float* c=&raw[i*3];const float* next=&raw[(i+1)*3];
            auto plan=OffsetCorner(prev,c,next);angles[i]=plan.turnDeg;
            if(plan.moved) {
                const float q[]={plan.x,plan.y,c[2]};float s[3];
                rejected[i]=!mesh.Project(q,s,.2f,.6f,.6f)||std::hypot(s[0]-q[0],s[1]-q[1])>.05f;
                if(!rejected[i]) {legacy[i*3]=q[0];legacy[i*3+1]=q[1];}
            }
        }
        t=std::chrono::steady_clock::now();int changed=ok&&!water&&dry?mesh.ClearPathCorners(a,xyz,path,true):0;double elapsed=ms(t);
        if (water || !dry) xyz=legacy;
        assert(xyz.size()==raw.size());
        if (!xyz.empty()) assert(std::memcmp(&xyz[xyz.size()-3],&raw[raw.size()-3],3*sizeof(float))==0);
        if (dry && !water) for(size_t i=0;i<fixed.size();++i)
            if(fixed[i]) assert(std::memcmp(&xyz[i*3],&raw[i*3],3*sizeof(float))==0);
        mesh.SetCostContext(nullptr);
        std::cout<<id<<','<<ok<<','<<reason<<','<<xyz.size()/3<<','<<changed<<','<<query<<','<<elapsed<<'\n';
        for(size_t i=0;i<xyz.size()/3;++i) {
            const bool final=i+1==xyz.size()/3;
            const auto bad=[&](const std::vector<float>& p) {return (!mesh.DryWalkSegment(i?&p[(i-1)*3]:a,&p[i*3]))+(!final&&!mesh.DryWalkSegment(&p[i*3],&p[(i+1)*3]));};
            const bool shortLeg=std::hypot(raw[i*3]-(i?raw[(i-1)*3]:a[0]),raw[i*3+1]-(i?raw[(i-1)*3+1]:a[1]))<.5f || (!final&&std::hypot(raw[i*3]-raw[(i+1)*3],raw[i*3+1]-raw[(i+1)*3+1])<.5f);
            int ri=0,ro=0;mesh.DryWalkSegment(i?&raw[(i-1)*3]:a,&raw[i*3],&ri);if(!final)mesh.DryWalkSegment(&raw[i*3],&raw[(i+1)*3],&ro);
            const float gap=distance(mesh,&xyz[i*3]);
            const bool audit=dry && !water && !final && !fixed[i];
            const bool narrow=audit && gap<.4f && narrowCentre(mesh,&xyz[i*3]);
            const char* cause=!audit || gap>=.1f ? "" : narrow ? "narrow" :
                residual(mesh,&raw[i*3],i?&xyz[3*i-3]:a,&xyz[3*i+3]);
            corners<<id<<','<<i<<','<<final<<','<<bool(fixed[i])<<','<<angles[i]<<','<<shortLeg<<','<<bool(rejected[i])<<','<<distance(mesh,&raw[i*3])<<','<<distance(mesh,&legacy[i*3])<<','<<gap<<','<<bad(legacy)<<','<<bad(xyz)<<','<<((dry&&!water)&&(raw[i*3]!=xyz[i*3]||raw[i*3+1]!=xyz[i*3+1]))<<','<<raw[i*3]<<','<<raw[i*3+1]<<','<<raw[i*3+2]<<','<<bad(raw)<<','<<dry<<','<<ri<<','<<ro<<','<<narrow<<','<<cause<<'\n';
        }
    }
    return samples.eof()?0:4;
}
