#pragma once
#include "BotTransport.h"
#include <algorithm>
#include <unordered_set>
#include <vector>

namespace WarsBots::HqTank
{
struct Ballistics
{
    float speed, gravity, lifetime;
    // Low arc. Solve for t^2 without subtracting nearly equal roots.
    bool Aim(float range,float dz,float& rise) const
    {
        if (!(speed>0 && gravity>=0 && range>0 && lifetime>0)) return false;
        const double a=double(speed)*speed-gravity*dz, d2=double(range)*range+dz*dz;
        const double disc=a*a-gravity*gravity*d2;
        if (disc<0 || a<=0) return false;
        const double t2=2*d2/(a+std::sqrt(disc));
        rise=float(0.5*gravity*t2);
        return t2<lifetime*lifetime;
    }
};

inline const char* Abort(int flag,bool local,bool playing,bool alive,bool sameTeam,
                         bool tankPresent,bool driver)
{
    if (flag!=1 || !local) return "disabled";
    if (!playing) return "match_end";
    if (!alive) return "driver_dead";
    if (!sameTeam) return "owner_changed";
    if (!tankPresent) return "tank_lost";
    if (!driver) return "driver_lost";
    return nullptr;
}

inline bool Ready(float speed,float barrelError,float shotError,bool canFire,bool clear)
{
    // Errors at the target, in metres. Require both the physical barrel and the firing locator.
    return speed<0.25f && barrelError<1.5f && shotError<1.f && canFire && clear;
}

// Search only the connected dry footprint. A pedestrian path can use a ladder
// or a doorway. Both tracks must instead stay on continuous ground.
inline bool Strip(const NavMeshCore& mesh,const RidePoint& a,const RidePoint& b,float sea,float half)
{
    const float d=RideDistance(a,b);
    if (d<0.1f || std::fabs(a[2]-b[2])>0.42f*d || !mesh.RayClear(a.data(),b.data())) return false;
    for (float side : {-half,half})
    {
        const float x=(a[1]-b[1])*side/d, y=(b[0]-a[0])*side/d;
        auto edge=[&](const RidePoint& p,RidePoint& q) {
            RidePoint s={p[0]+x,p[1]+y,p[2]};
            return mesh.Project(s.data(),q.data(),0.35f,0.85f,0.85f) && q[2]>sea+0.25f &&
                   RideDistance(s,q)<0.4f && mesh.RayClear(p.data(),q.data());
        };
        RidePoint left,right;
        if (!edge(a,left) || !edge(b,right) || !mesh.RayClear(left.data(),right.data())) return false;
    }
    return true;
}

struct Search
{
    struct Cell { RidePoint p; int x,y,parent; };
    std::vector<Cell> cells;
    std::unordered_set<int> seen;
    int head=0, best=-1, risk=3;
    float half=2.f;
    std::vector<RidePoint> route;

    // Incremental breadth-first search. Grade 0 outside all turret ranges,
    // 1 in cover, 2 exposed, 3 no shot. Prefer a short route within a grade.
    template<class Grade>
    bool Step(const NavMeshCore& mesh,const RidePoint& origin,float sea,Grade grade)
    {
        if (cells.empty())
        {
            RidePoint p;
            if (!mesh.Project(origin.data(),p.data(),1.f,2.f,3.f) || p[2]<=sea+0.25f) return true;
            cells.push_back({p,0,0,-1});
            seen.insert(0);
        }
        for (int n=0;n<64 && head<int(cells.size()) && head<10000;++n,++head)
        {
            const Cell c=cells[head];
            if (RideDistance(c.p,cells.front().p)>12.f)
            {
                const int r=grade(c.p);
                if (r<risk) { risk=r; best=head; }
                if (!risk || (best>=0 && head>best+1800)) break;
            }
            for (int dx=-1;dx<=1;++dx)
            for (int dy=-1;dy<=1;++dy)
            {
                const int x=c.x+dx,y=c.y+dy,key=x*4096+y;
                if (seen.count(key)) continue;
                RidePoint s={cells.front().p[0]+x*4.f,cells.front().p[1]+y*4.f,c.p[2]},p;
                if (!mesh.Project(s.data(),p.data(),0.35f,2.4f,2.4f) || p[2]<=sea+0.25f ||
                    RideDistance(s,p)>0.4f || !Strip(mesh,c.p,p,sea,half)) continue;
                seen.insert(key);
                cells.push_back({p,x,y,head});
            }
        }
        if (risk && head<int(cells.size()) && head<10000 && (best<0 || head<=best+1800)) return false;
        for (int i=best;i>0;i=cells[i].parent) route.push_back(cells[i].p);
        // Back is the next waypoint. Keep the end at the front for final braking.
        return true;
    }
};
}
