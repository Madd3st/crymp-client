#pragma once
#include "CryGame/Bots/BotNavMeshCore.h"
#include <array>
#include <algorithm>
#include <cmath>
#include <vector>

namespace WarsBots {
using RidePoint = std::array<float,3>;

inline float RideDistance(const RidePoint& a, const RidePoint& b)
{
    return std::hypot(a[0]-b[0],a[1]-b[1]);
}

// A ride covers an open section of a longer trip. Never drive a pedestrian
// path through doors, ladders or jump links. Native movement owns steering.
struct RidePlan
{
    RidePoint board{}, end{};
    float saving = 0.f;
    bool boat = false;
    RidePoint turn{};
    bool bent=false;
    RidePoint second{};
    bool extended=false;
    float Tail() const
    {
        return extended ? RideDistance(turn,second)+RideDistance(second,end) : RideDistance(turn,end);
    }
    float Length() const
    {
        return bent ? RideDistance(board,turn)+Tail() : RideDistance(board,end);
    }
};

inline float RideSaving(float direct, float approach, float driven, float finish, bool boat)
{
    const float foot = boat ? 3.5f : 5.f;
    return direct/foot - (approach/foot + 4.f + driven/(boat ? 11.f : 10.f) + finish/foot);
}

// Compare the ends of validated boat strips. Sample toward the
// order and to either side. A beach can be abeam of the boat.
// A dry, connected point in sight is an estimate, never a driving waypoint.
inline float BoatSwimOut(const NavMeshCore& mesh,const RidePoint& end,const RidePoint& goal,float sea)
{
    const float bearing=std::atan2(goal[1]-end[1],goal[0]-end[0]);
    const float limit=(std::min)(36.f,RideDistance(end,goal));
    for (float d=2.f;d<=limit;d+=(d<10.f ? 2.f : 5.f))
        for (float delta:{0.f,0.38f,-0.38f,0.75f,-0.75f,1.15f,-1.15f,1.57f,-1.57f})
        {
            const RidePoint q={end[0]+d*std::cos(bearing+delta),end[1]+d*std::sin(bearing+delta),sea};
            RidePoint land;
            if (mesh.Project(q.data(),land.data(),0.8f,2.f,2.f) && land[2]>sea+0.25f &&
                RideDistance(q,land)<=0.8f && mesh.RayClear(end.data(),land.data()) &&
                mesh.Reachable(land.data(),goal.data())) return d;
        }
    return limit;
}

// Only populated by movement diagnostics. A free seat, an open strip, a
// connected dismount and a useful time saving are four different checks.
struct RideAudit
{
    const char* reason="no_strip";
    RidePoint board{};
    float saving=0.f;
    bool drop=false, shallow=false, overhead=false, narrow=false, blocked=false;
};

// Require a continuous drivable strip, a place to board, and a foot or swim
// route from the drop-off to the actual objective. Probe a few headings only.
template<class Deep>
RidePlan PlanRide(const NavMeshCore& mesh, const RidePoint& feet, const RidePoint& origin,
                  const RidePoint& goal, bool boat, float sea, Deep deep, float forwardX=0.f, float forwardY=0.f,
                  RideAudit* audit=nullptr)
{
    RidePlan best;
    const float direct=RideDistance(feet,goal), dist=RideDistance(origin,goal);
    auto reject=[&](const char* reason) {
        if (audit) audit->reason=reason;
        return RidePlan{};
    };
    if (audit) *audit={};
    const char* limit=direct<90.f ? "goal_lt90" : dist<70.f ? "boat_goal_lt70" : nullptr;
    if (limit && (!boat || !audit)) return reject(limit);
    if (RideDistance(feet,origin)>36.f) return reject("range");
    RidePoint base;
    const float anchor[3]={origin[0],origin[1],boat ? sea : origin[2]};
    if (!mesh.Project(anchor,base.data(),2.f,2.f,3.f,boat)) return reject("board_mesh");
    if (boat && !deep(base)) return reject("board_depth");
    if (boat && mesh.SolidAbove(base.data())) return reject("board_overhead");
    if (!boat && base[2]<sea+0.25f) return best;
    const float approach=RideDistance(feet,base);
    const auto water=WaterQueryBounds(sea-feet[2]);
    if (approach>4.f && !mesh.Reachable(feet.data(),base.data(),2.6f,feet[2]<sea ? &water : nullptr)) return reject("approach");
    const float yaw=std::atan2(goal[1]-base[1],goal[0]-base[0]);
    float bestScore=0.f, bestSwim=0.f;
    // Evaluate the complete journey, including the distance already driven to a bend.
    auto scan=[&](RidePoint start,float bearing,float prefix,const RidePoint* first=nullptr)
    {
        const float dx=std::cos(bearing), dy=std::sin(bearing);
        RidePoint last=start;
        RidePlan crossing;
        auto advance=[&](float d)
        {
            RidePoint q={start[0]+dx*d,start[1]+dy*d,last[2]}, p;
            if (!mesh.Project(q.data(),p.data(),0.8f,2.f,2.f,boat) ||
                !mesh.RayClear(last.data(),p.data()) || RideDistance(q,p)>0.8f)
            { if (audit) audit->blocked=true; return false; }
            if (boat && mesh.SolidAbove(p.data())) { if (audit) audit->overhead=true; return false; }
            if (boat && !deep(p)) { if (audit) audit->shallow=true; return false; }
            if (!boat && (p[2]<sea+0.25f || std::fabs(p[2]-last[2])>1.75f)) return false;
            bool wide=true;
            for (float side : {-1.35f,1.35f})
            {
                RidePoint shoulder={p[0]-dy*side,p[1]+dx*side,p[2]}, edge;
                if (!mesh.Project(shoulder.data(),edge.data(),0.45f,0.8f,0.8f,boat) ||
                    !mesh.RayClear(p.data(),edge.data()) || (!boat && edge[2]<sea+0.25f)) { wide=false; break; }
            }
            if (!wide) { if (audit) audit->narrow=true; return false; }
            last=p;
            const float saving=RideSaving(direct,approach,prefix+d,RideDistance(p,goal),boat)-(prefix>0.f ? 1.f : 0.f)-(first ? 1.f : 0.f)
                // A short exit leg spends most of its length turning and braking.
                -(prefix>0.f && d<40.f ? (40.f-d)*0.12f : 0.f);
            // Account for foot detours beyond the last validated drivable point.
            const float score=saving-(boat ? 0.f : 0.025f*RideDistance(p,goal));
            const bool candidate=saving>3.f && (boat ? saving>crossing.saving : (!best.saving || score>bestScore));
            // Do not pay for extra connectivity checks when tracing is off.
            if (!candidate && (!audit || (audit->drop && saving<=audit->saving))) return true;
            if (!mesh.Reachable(p.data(),goal.data()))
            {
                if (audit && !audit->drop) audit->reason="no_drop";
                return true;
            }
            if (audit && (!audit->drop || saving>audit->saving))
            {
                audit->board=base;
                audit->saving=saving;
                audit->drop=true;
                audit->reason=saving>3.f ? "eligible" : "saving";
            }
            if (candidate && boat) crossing={base,p,saving,true};
            else if (candidate)
            {
                bestScore=score;
                best={base,p,saving,boat,first ? *first : start,prefix>0.f};
                if (first) { best.second=start; best.extended=true; }
            }
            return true;
        };
        for (float d=5.f; d<=160.f && d<RideDistance(start,goal); d+=5.f)
        {
            if (advance(d)) continue;
            // Do not discard the entire last interval. Stop on the first
            // failed metre, with exactly the same depth and width probes.
            if (boat)
                for (float fine=d-4.f;fine<d;fine+=1.f)
                    if (!advance(fine)) break;
            break;
        }
        if (crossing.saving>0.f)
        {
            // Rank already worthwhile routes by time to the order. The
            // remaining leg is partly swimming (3.5 m/s), partly on foot (5 m/s).
            const float swim=BoatSwimOut(mesh,crossing.end,goal,sea);
            const float finish=RideDistance(crossing.end,goal);
            const float score=crossing.saving+(finish-swim)*(1.f/3.5f-1.f/5.f);
            // Prefer a drop next to a walkable bank over another long swim.
            // Compare time among equally close drops, keeping the 3 s gate.
            if (!best.saving || swim<bestSwim || (swim==bestSwim && score>bestScore))
            { bestScore=score; bestSwim=swim; best=crossing; }
        }
        return last;
    };
    for (float angle : {0.f,0.38f,-0.38f,0.75f,-0.75f})
    {
        const float bearing=yaw+angle;
        if (!boat && (forwardX || forwardY) && std::cos(bearing)*forwardX+std::sin(bearing)*forwardY<0.25f) continue;
        const RidePoint last=scan(base,bearing,0.f);
        const float length=RideDistance(base,last);
        if (boat || length<30.f || RideDistance(last,goal)<35.f) continue;
        // Start turning before the end of the first clear strip.
        RidePoint bend={base[0]+(length-10.f)*std::cos(bearing),base[1]+(length-10.f)*std::sin(bearing),last[2]};
        RidePoint snapped;
        if (!mesh.Project(bend.data(),snapped.data(),0.8f,4.f,4.f) || snapped[2]<sea+0.25f) continue;
        for (float delta : {0.f,0.42f,-0.42f,0.84f,-0.84f})
            scan(snapped,bearing+delta,RideDistance(base,snapped));
        // Long approaches can turn before a narrow end of the strip.
        if (length>=120.f)
        {
            RidePoint early={base[0]+(length-40.f)*std::cos(bearing),
                             base[1]+(length-40.f)*std::sin(bearing),snapped[2]};
            RidePoint pivot;
            if (mesh.Project(early.data(),pivot.data(),0.8f,4.f,4.f) && pivot[2]>=sea+0.25f)
                for (float delta : {0.42f,-0.42f})
                    scan(pivot,bearing+delta,RideDistance(base,pivot));
        }
    }
    // Extend only the winning strip, limiting the additional fan to five scans.
    if (best.bent && RideDistance(best.turn,best.end)>30.f && RideDistance(best.end,goal)>35.f)
    {
        const auto initial=best;
        const float bearing=std::atan2(initial.end[1]-initial.turn[1],initial.end[0]-initial.turn[0]);
        for (float delta : {0.f,0.42f,-0.42f,0.84f,-0.84f})
            scan(initial.end,bearing+delta,initial.Length(),&initial.turn);
    }
    if (audit && best.saving>0.f) audit->saving=best.saving;
    if (limit) return reject(limit); // describe the strip, never grant a rejected trip
    return best;
}

// Between normal vehicle scans, react once to entering the water and once
// to clearing a blocked boarding line. These points are hints only. A fresh
// selection still has to validate the seat, route, depth, saving and approach.
struct BoatOpening
{
    enum class Event { None, Swim, Clear };
    void Begin(bool swimming)
    {
        enter=!swimming;
        watched.clear();
    }
    void Blocked(const RidePoint& board) { watched.push_back(board); }
    template<class Clear>
    Event Poll(bool swimming,Clear clear)
    {
        if (!swimming) return Event::None;
        if (enter) { enter=false; return Event::Swim; }
        for (const auto& board:watched)
            if (clear(board)) { watched.clear(); return Event::Clear; }
        return Event::None;
    }
private:
    bool enter=false;
    std::vector<RidePoint> watched;
};

// Project relative motion into the car's forward and lateral axes.
inline bool PedestrianConflict(float ahead,float lateral,float height,float speed,
                               float alongSpeed,float crossSpeed)
{
    if (std::fabs(height)>2.5f || ahead<0.f || ahead>5.f+speed*0.7f+speed*speed/9.f) return false;
    const float closing=speed-alongSpeed;
    const float eta=closing>0.5f ? (ahead-2.5f)/closing : 0.f;
    const float look=eta<0.f ? 0.f : eta>1.5f ? 1.5f : eta;
    return std::fabs(lateral)<1.9f || std::fabs(lateral+look*crossSpeed)<2.f;
}

struct RideState
{
    float yieldSince=0, brakeUntil=0, brakeSpeed=0;
    bool BrakeForPedestrian(float now,bool danger)
    {
        if (danger) brakeUntil=now+0.45f;
        if (now>=brakeUntil) { yieldSince=brakeSpeed=0; return false; }
        if (!yieldSince) yieldSince=now;
        reverseUntil=bypassUntil=0;
        if (now-yieldSince>6.f) { stopping=true; return false; }
        progressAt=now;
        return true;
    }
    float boardBest=1e9f, boardProgress=0;
    const char* ApproachRefusal(float now,float distance)
    {
        if (distance+1.f<boardBest) { boardBest=distance; boardProgress=now; }
        if (!(now-boardProgress<5.f)) return "no_progress";
        if (!(now-since<20.f)) return "timeout";
        return nullptr;
    }
    unsigned vehicle=0, driver=0;
    bool passedTurn=false, passedSecond=false;
    RidePoint bypass{};
    float bypassUntil=0, reverseUntil=0;
    bool reversed=false;
    bool Reverse(float now,float speed,bool clear)
    {
        if (stopping || driver || plan.boat || !clear) { reverseUntil=0; return false; }
        if (!reversed && speed<0.7f && now-progressAt>2.5f && bestDistance>10.f)
        {
            reversed=true;
            reverseUntil=now+2.f;
            bypassUntil=0;
            side=side>0 ? -1 : 1;
            keepSideUntil=reverseUntil+2.f;
        }
        return now<reverseUntil;
    }
    RidePoint LookAhead(const RidePoint& pos,float speed) const
    {
        const auto end=Aim();
        const auto start=passedSecond ? plan.second : passedTurn ? plan.turn : plan.board;
        const float length=RideDistance(start,end);
        if (length<1.f) return end;
        const float dx=(end[0]-start[0])/length, dy=(end[1]-start[1])/length;
        const float along=(pos[0]-start[0])*dx+(pos[1]-start[1])*dy;
        const float lead=9.f+0.6f*speed;
        const float d=along+lead;
        if (d>=length || d<0.f) return end;
        return {start[0]+dx*d,start[1]+dy*d,start[2]+(end[2]-start[2])*d/length};
    }
    RidePoint Aim() const
    {
        if (plan.bent && !passedTurn) return plan.turn;
        return plan.extended && !passedSecond ? plan.second : plan.end;
    }
    int side=0;
    float keepSideUntil=0;
    float Remaining(const RidePoint& pos)
    {
        if (plan.bent && !passedTurn)
        {
            const float toTurn=RideDistance(pos,plan.turn);
            if (toTurn>7.f) return toTurn+plan.Tail();
            passedTurn=true;
        }
        if (plan.extended && !passedSecond)
        {
            const float d=RideDistance(pos,plan.second);
            if (d>7.f) return d+RideDistance(plan.second,plan.end);
            passedSecond=true;
        }
        return RideDistance(pos,plan.end);
    }
    bool CanMeet(float driverToSeat,float toSeat,float now) const
    {
        if (toSeat<=12.f) return true;
        // Estimate arrival skew at 5 m/s within the driver's 2.5 s wait budget.
        return !boarded && toSeat<=36.f && toSeat<=driverToSeat+12.5f && now-since<2.5f;
    }
    bool CanShare(int order,float now) const
    {
        return vehicle && !driver && target==order && !stopping && (!boarded || now-since<2.5f);
    }
    int target=0;
    RidePlan plan;
    float since=0, progressAt=0, bestDistance=0, nextExit=0;
    float launchAlignment=1.f;
    bool launchTurn=false;
    bool boarded=false, stopping=false, arrived=false, exitRequested=false;

    void Begin(unsigned id, int order, const RidePlan& route, float now)
    {
        *this={}; vehicle=id; target=order; plan=route; since=now;
    }
    void Board(float now, float remaining, float alignment=1.f)
    {
        boarded=true; since=progressAt=now; bestDistance=remaining;
        launchAlignment=alignment; launchTurn=false;
    }
    void Observe(float now, float remaining, bool valid, float alignment=1.f, float speed=0.f)
    {
        if (stopping) return;
        if (remaining+2.f<bestDistance) { bestDistance=remaining; progressAt=now; reversed=false; reverseUntil=0; }
        // A boat facing across or away from its course first describes an arc.
        // Only a moving, aligning launch earns extra time. Never refresh the
        // distance watchdog on heading alone or extend later stalls.
        if (valid && plan.boat && !driver && progressAt==since && now-since<=6.f &&
            launchAlignment<0.5f && alignment>0.5f && alignment-launchAlignment>=0.5f && speed>1.f)
            launchTurn=true;
        arrived=valid && remaining<=6.f;
        const bool turning=launchTurn && progressAt==since;
        stopping=arrived || !valid || now-progressAt>((reversed || turning) ? 10.f : 6.f) || now-since>50.f;
    }
    bool CanExit(float now, float speed) const
    {
        return stopping && speed<1.5f && now>=nextExit;
    }
};
}
