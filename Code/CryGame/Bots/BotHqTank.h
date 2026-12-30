#pragma once
#include "BotTransport.h"
#include <algorithm>
#include <unordered_set>
#include <vector>

namespace WarsBots::HqTank
{
struct Candidate
{
    unsigned id;
    int pp;
    float distance;
    bool available;
};

struct Plan
{
    unsigned factory=0, hq=0, buyer=0, saver=0;
    RidePoint goal={};
    bool fallback=false;
    int price=0;
    static constexpr int kCover=4;       // wb_bot_tank_escort; without it two bots hold the factory
    unsigned crew=0, cover[kCover]={};
    unsigned tank=0;                     // built: the cover walks with it
    float nextWait=0;

    int Spendable(unsigned id,int pp) const
    {
        return id==saver || id==buyer ? std::max(0,pp-price) : pp;
    }

    int Cover(unsigned id) const
    {
        for (int i=0;i<kCover;++i) if (id && cover[i]==id) return i;
        return -1;
    }

    int Guard(unsigned id) const
    {
        return id && (crew==id || Cover(id)>=0) ? int(factory) : 0;
    }

    // Keep an eligible buyer on the way. A dead saver still needs protection
    // from revive purchases. A paid job needs defenders, never a second buyer.
    // The buyer holds the factory too: the lock lasts only 90 s after the build.
    void Select(std::vector<Candidate>& bots,unsigned previous,unsigned building,const Plan* escort=nullptr)
    {
        std::sort(bots.begin(),bots.end(),[](const Candidate& a,const Candidate& b) {
            return a.distance==b.distance ? a.id<b.id : a.distance<b.distance;
        });
        // An escort keeps its bots; only a dead or busy one is replaced by the nearest.
        if (building && escort) std::stable_partition(bots.begin(),bots.end(),[&](const Candidate& c){return escort->Cover(c.id)>=0;});
        const int want=escort ? kCover : 2;
        crew=building;
        int richest=-1, guards=0;
        for (const auto& bot:bots)
        {
            if (building)
            {
                if (bot.id!=building && bot.available && guards<want)
                    cover[guards++]=bot.id;
                continue;
            }
            if (bot.pp>richest) { richest=bot.pp; saver=bot.id; }
            if (bot.available && bot.pp>=price && (!buyer || bot.id==previous)) buyer=bot.id;
        }
        if (buyer) saver=0;
    }
};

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

inline const char* Abort(bool enabled,bool owned,bool playing,bool canContinue,bool sameTeam,
                         bool tankPresent,bool driver)
{
    if (!enabled || !owned) return "disabled";
    if (!playing) return "match_end";
    if (!canContinue) return "driver_dead";
    if (!sameTeam) return "owner_changed";
    if (!tankPresent) return "tank_lost";
    if (!driver) return "driver_lost";
    return nullptr;
}

inline bool Ready(float speed,float barrelError,float shotError,bool canFire,bool clear)
{
    // Errors at the target, in metres. The HQ is about 17 x 10 x 10 m, and the driver's eye is 2 m off the bore. Require both the physical barrel and the firing locator.
    return speed<0.25f && barrelError<1.5f && shotError<2.5f && canFire && clear;
}

// Search only the connected dry footprint. A pedestrian path can use a ladder
// or a doorway. Both tracks must instead stay on continuous ground.
inline bool Strip(const NavMeshCore& mesh,const RidePoint& a,const RidePoint& b,float sea,float half,float slope=0.18f)
{
    const float d=RideDistance(a,b);
    if (d<0.1f || std::fabs(a[2]-b[2])>slope*d || !mesh.RayClear(a.data(),b.data())) return false;
    // Between the tracks too: a tank gets stuck on a single post or tree.
    float low=a[2], high=a[2];
    for (float side : {-half,half,-half*0.75f,half*0.75f,-half*0.5f,half*0.5f,-half*0.25f,half*0.25f})
    {
        const float x=(a[1]-b[1])*side/d, y=(b[0]-a[0])*side/d;
        auto edge=[&](const RidePoint& p,RidePoint& q) {
            RidePoint s={p[0]+x,p[1]+y,p[2]};
            return mesh.Project(s.data(),q.data(),0.35f,0.85f,0.85f) && q[2]>sea+0.25f &&
                   RideDistance(s,q)<0.4f && mesh.RayClear(p.data(),q.data());
        };
        RidePoint left,right;
        if (!edge(a,left) || !edge(b,right) || !mesh.RayClear(left.data(),right.data())) return false;
        low=std::min(low,left[2]); high=std::max(high,left[2]);
    }
    // Side slope: the hull slides down across a hill as well.
    return high-low<=2.f*half*slope;
}

// Points around a tank from near to far, 16 directions, 6 to 30 m.
constexpr int kAround=16*13;
constexpr float kNear=6.f;
inline RidePoint Around(RidePoint p,int k)
{
    const float a=(k%16)*0.392699f, d=kNear+2.f*(k/16);
    p[0]+=std::cos(a)*d; p[1]+=std::sin(a)*d;
    return p;
}

struct NoExit { bool operator()(const RidePoint&) const { return false; } };

struct Search
{
    struct Cell { RidePoint p; int x,y,parent; };
    std::vector<Cell> cells;
    std::unordered_set<int> seen;
    int head=0, best=-1, risk=3, start=0;
    // A tank slides back on a 20 degree climb. Take steep ground only when no gentle route exists.
    float half=2.f, slope=0.18f;
    std::vector<RidePoint> route;

    // A new tank stands on a factory pad. The pedestrian mesh ends at its ledge,
    // so start 0 is the tank itself and the others are nearby mesh points which
    // the caller proves the hull can reach in a straight line.
    template<class Exit>
    bool Start(const NavMeshCore& mesh,const RidePoint& origin,float sea,Exit& exit)
    {
        cells.clear(); seen.clear();
        head=0;
        while (start<=kAround || slope<0.4f)
        {
            if (start>kAround) { start=0; slope=slope<0.2f ? 0.26f : 0.42f; }
            const int k=start++-1;
            const RidePoint s=k<0 ? origin : Around(origin,k);
            RidePoint p;
            if (!mesh.Project(s.data(),p.data(),k<0?1.f:0.35f,2.f,3.f) || p[2]<=sea+0.25f || (k>=0 && !exit(p))) continue;
            cells.push_back({p,0,0,-1});
            seen.insert(0);
            return true;
        }
        return false;
    }

    // Incremental breadth-first search. Grade 0 outside all turret ranges,
    // 1 in cover, 2 exposed, 3 no shot. Prefer a short route within a grade.
    template<class Grade,class Exit=NoExit>
    bool Step(const NavMeshCore& mesh,const RidePoint& origin,float sea,Grade grade,Exit exit={})
    {
        for (int n=0;n<64 && head<10000;++n,++head)
        {
            if (head>=int(cells.size()))
            {
                if (best>=0) break;
                if (!Start(mesh,origin,sea,exit)) return true;
            }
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
                    RideDistance(s,p)>0.4f || !Strip(mesh,c.p,p,sea,half,slope)) continue;
                seen.insert(key);
                cells.push_back({p,x,y,head});
            }
        }
        if (risk && head<10000 && (best<0 || (head<int(cells.size()) && head<=best+1800))) return false;
        // The first cell is the tank itself unless the search began outside the pad.
        for (int i=best;i>(start>1?-1:0);i=cells[i].parent) route.push_back(cells[i].p);
        // Back is the next waypoint. Keep the end at the front for final braking.
        return true;
    }
};
}
