#pragma once
#include "BotSwimProgress.h"
#include "BotShoreExit.h"
#include "BotOrderProgress.h"

namespace WarsBots {
// Per-life travel state. No actor, input, logging or game clock dependencies.
// Callers choose when a task is allowed. Only this object advances its timers.
class BotTravelTasks
{
    SwimProgress swim;
    ShoreExit shore;
    OrderProgress approach;
public:
    struct Step
    {
        const float* point = nullptr; // borrowed until the next mutation
        bool attempted = false;
        bool found = false;
    };

    void Reset() { *this = {}; }
    void CancelSwim() { swim = {}; }
    // The point and time are copied verbatim by Steer on the current tick.
    // A previous leg or a later movement override must not own the view.
    bool IsSwimStep(float now, float x, float y) const
    {
        return swim.last==now && now<swim.until && x==swim.waypoint[0] && y==swim.waypoint[1];
    }
    void CancelShore() { shore.Cancel(); }
    void CancelApproach() { approach = {}; }

    // A hold can return before Approach runs. Invalidate the old capture leg
    // even if the same point is assigned again inside Travel's one-second gap.
    void ObserveOrder(int target, bool capture)
    {
        if (approach.order && (!capture || target != approach.order)) CancelApproach();
    }

    Step Swim(const NavMeshCore& mesh, float now, const float* p, const float* goal, const NavQueryBounds& bounds,
              const NavMeshCore::SwimClear& clear = {})
    {
        Step step;
        if (swim.Probe(now,p[0],p[1]))
        {
            step.attempted = true;
            // A leg that never left the original 4 m circle failed too.
            // Short forward-first probes can select the same blocked side twice.
            const bool extended = swim.returned || (!swim.departed && now<=swim.watchUntil);
            step.found = mesh.SwimDetour(p,goal,bounds,swim.reverse,swim.waypoint,extended,clear);
            if (step.found)
            {
                // Probe flips this bit on retry. Remember the side actually selected
                // by the mesh, which can differ from the requested preference.
                const float dx=swim.waypoint[0]-p[0], dy=swim.waypoint[1]-p[1];
                swim.reverse=(goal[0]-p[0])*dy-(goal[1]-p[1])*dx < 0.f;
                const float length = std::hypot(dx,dy);
                swim.BeginLeg(now,p[0],p[1],extended && length>10.f);
            }
        }
        if (swim.Following(now,p[0],p[1])) step.point = swim.waypoint;
        return step;
    }

    Step Shore(const NavMeshCore& mesh, float now, int id, const float* p, float surface, const float* goal, bool reachable=false)
    {
        const float before = shore.until;
        if (!shore.Update(mesh,now,id,p,surface,goal,!reachable)) return {};
        return {shore.waypoint, before != shore.until, true};
    }

    const NavCostPoint* ShoreCost(float now, int id, const float* p) const { return shore.Cost(now,id,p); }

    const float* Approach(int id, float now, const float* p)
    {
        return approach.Travel(id,now,p) ? approach.via : nullptr;
    }

    Step Approach(int id, float now, const float* p, const NavMeshCore* mesh, const float* goal)
    {
        Step step;
        step.point=Approach(id,now,p);
        if (!step.point && mesh && approach.Confined(now))
        {
            step.attempted=true;
            step.found=approach.Reroute(*mesh,p,goal);
            if (step.found) step.point=approach.via;
        }
        return step;
    }

    Step Failure(const NavMeshCore& mesh, float now, const float* p, const float* goal, const float* corner=nullptr)
    {
        if (!approach.Failed(now,p,corner)) return {};
        const bool found = approach.Reroute(mesh,p,goal);
        return {approach.via,true,found};
    }
    int Order() const { return approach.order; }
    const NavCostPoint* ReturnCost(int id, float now) const { return approach.ReturnCost(id,now); }
};
}
