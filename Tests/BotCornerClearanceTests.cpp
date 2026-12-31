#include "CryGame/Bots/BotCornerClearance.h"
#include <cassert>
#include <cstdio>
using namespace WarsBots;
struct Geometry {
    std::vector<std::array<float,2>> polygon;
    bool inside(const float* p) const {
        bool result=false;
        for(size_t i=0,j=polygon.size()-1;i<polygon.size();j=i++) {
            const auto& a=polygon[i]; const auto& b=polygon[j];
            const float dx=b[0]-a[0],dy=b[1]-a[1];
            const float t=std::max(0.f,std::min(1.f,((p[0]-a[0])*dx+(p[1]-a[1])*dy)/(dx*dx+dy*dy)));
            if(std::hypot(p[0]-a[0]-t*dx,p[1]-a[1]-t*dy)<1e-5f) return true;
            if((a[1]>p[1])!=(b[1]>p[1]) && p[0]<(b[0]-a[0])*(p[1]-a[1])/(b[1]-a[1])+a[0]) result=!result;
        }
        return result;
    }
    bool Project(const float* p,float* out) const { if(!inside(p))return false; std::copy(p,p+3,out);return true; }
    bool Begin(const float* p) const {return inside(p);}
    float Distance(const float* p) const {
        float distance=100;
        for(size_t i=0;i<polygon.size();++i) {
            const auto& a=polygon[i];const auto& b=polygon[(i+1)%polygon.size()];
            const float dx=b[0]-a[0],dy=b[1]-a[1];
            const float t=std::max(0.f,std::min(1.f,((p[0]-a[0])*dx+(p[1]-a[1])*dy)/(dx*dx+dy*dy)));
            distance=std::min(distance,std::hypot(p[0]-a[0]-t*dx,p[1]-a[1]-t*dy));
        }
        return distance;
    }
    bool Visible(const float* a,const float* b) const {
        for(int i=0;i<=1000;++i) {
            float p[]={a[0]+(b[0]-a[0])*i/1000.f,a[1]+(b[1]-a[1])*i/1000.f,0};
            if(!inside(p))return false;
        }
        return true;
    }
};
static void check(Geometry& g,const float* start,const std::vector<float>& path) {
    for(size_t i=0;i<path.size();i+=3) {
        assert(g.inside(&path[i]));assert(g.Visible(i?&path[i-3]:start,&path[i]));
    }
}
int main() {
    const float a[]={1,.04f,0};
    // Physical door .9 m, baked radius .3 m: remaining mesh opening .3 m.
    Geometry door{{{0,0},{4,0},{4,.3f},{0,.3f}}};
    std::vector<float> p={2,.01f,0,3,.04f,0};auto raw=p;
    assert(ClearRouteCorners(a,p,{},door)>0);check(door,a,p);
    assert(std::fabs(p[1]-.15f)<.007f);assert(p[3]==raw[3] && p[4]==raw[4]);
    Geometry corridor{{{0,0},{4,0},{4,2},{0,2}}};
    p={2,.01f,0,3,.04f,0};ClearRouteCorners(a,p,{},corridor);check(corridor,a,p);assert(corridor.Distance(p.data())>=.4f);
    // Exterior obstacle corner (the concave vertex of the walkable L).
    Geometry corner{{{0,0},{4,0},{4,2},{2,2},{2,4},{0,4}}};
    const float b[]={3.5f,1.8f,0};p={2,2,0,1.8f,3.5f,0};
    ClearRouteCorners(b,p,{},corner);check(corner,b,p);assert(corner.Distance(p.data())>=.4f);
    // Two close turns in a notched passage, current neighbours must stay visible.
    Geometry turns{{{0,0},{6,0},{6,4},{3.2f,4},{3.2f,1.5f},{2.8f,1.5f},{2.8f,4},{0,4}}};
    const float c[]={1,3,0};p={2.8f,1.5f,0,3.2f,1.5f,0,5,3,0};
    auto old=p;ClearRouteCorners(c,p,{},turns);check(turns,c,p);
    assert(turns.Distance(p.data())>.1f && turns.Distance(&p[3])>.1f);
    // Dead end: a U-turn must gain clearance; exact destination is preserved.
    const float d[]={1,.15f,0};p={3.99f,.01f,0,1,.15f,0};
    ClearRouteCorners(d,p,{},door);check(door,d,p);assert(p[0]<3.9f && std::fabs(p[1]-.15f)<.007f);
    // No spare space at the centre, deterministic no-op (also protected links).
    p={2,.15f,0,3,.15f,0};old=p;ClearRouteCorners(d,p,{},door);assert(p==old);
    p={2,.01f,0,3,.15f,0};old=p;ClearRouteCorners(d,p,{true,false},door);assert(p==old);
    // A bad starting leg pins the first point. If the second point remained
    // raw, both raw-to-full and raw-to-raw tests in this narrow section would
    // reject the next moved neighbour. A smaller, visible step bridges the gap.
    struct PinnedStart : Geometry
    {
        bool Visible(const float* from,const float* to) const
        {
            if (from[0]<.5f) return false;
            if (from[0]<1.5f && to[1]>.22f) return false;
            if (from[0]>1.5f && from[0]<2.5f && from[1]<.05f && to[1]>.05f) return false;
            return Geometry::Visible(from,to);
        }
    } pinned;
    pinned.polygon={{0,0},{6,0},{6,2},{0,2}};
    const float feet[]={.2f,.02f,0};
    p={1,.01f,0,2,.01f,0,3,.01f,0,4,.01f,0,5,.1f,0}; old=p;
    ClearRouteCorners(feet,p,{},pinned);
    assert(p[1]==old[1] && p[4]>=.1f && p[4]<=.22f && p[7]>=.4f && p[10]>=.4f);
    for(size_t i=3;i<p.size();i+=3) assert(pinned.Visible(&p[i-3],&p[i]));
    assert(std::equal(p.end()-3,p.end(),old.end()-3));
    std::puts("BotCornerClearanceTests OK: door, corridor, exterior, consecutive, dead end, no space, protected, exact goal, blocked starting leg");
}
