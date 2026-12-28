#pragma once
#include "CryGame/Bots/BotNavMeshCore.h"
#include <cmath>

namespace WarsBots {
// Local step from a disconnected shallow patch back to open water.
// This selects a destination only. Native movement still checks every step.
struct ShoreExit
{
    float next = 0, until = 0, last = -1;
    int target = 0;
    float waypoint[3] = {};
    float origin[3] = {};
    float watchUntil = 0, avoidUntil = 0;
    NavCostPoint avoid;

    void Cancel()
    {
        until = watchUntil = avoidUntil = 0; // keep the probe cooldown
    }

    const NavCostPoint* Cost(float now, int id, const float* p) const
    {
        if (id != target || now < last || now >= avoidUntil) return nullptr;
        if (std::fabs(p[2]-avoid.p[2]) > 4.f || std::hypot(p[0]-avoid.p[0],p[1]-avoid.p[1]) > 20.f)
            return nullptr;
        return &avoid;
    }

    bool Update(const NavMeshCore& mesh, float now, int id, const float* p, float surface, const float* goal, bool allowStart=true)
    {
        if (now < last) *this = {};
        if (target != id) Cancel();
        if (now-last > 1.f || now >= next) until = 0;
        last = now;
        target = id;
        if (until > 0)
        {
            const float dist = std::hypot(p[0]-waypoint[0],p[1]-waypoint[1]);
            // Steering ends at four seconds. Until the next probe is allowed,
            // keep observing the actual swim without issuing another move.
            if (dist > 1.f && dist <= 7.f && std::fabs(p[2]-surface) < 2.5f) return now < until;
            // The local step really happened. Keep its origin across ordinary replans.
            if (dist <= 1.f && std::fabs(p[2]-surface) < 2.5f) watchUntil = now + 30.f;
            until = 0;
        }
        // The first connected water polygon can still be in the shallows.
        // Finish the active leg, but never start one for a reachable order.
        if (!allowStart) { until = 0; return false; }
        if (now < next || std::fabs(p[2]-surface) > 1.f) return false;
        next = now + 6.f;
        if (!mesh.PolyAt(p) || mesh.Reachable(p,goal,2.6f)) return false;
        // Only accept an open, water-only projection with a route to this order.
        const auto bounds = WaterQueryBounds();
        for (int i=0; i<12; ++i)
        {
            const float angle = (i + int(now/6.f)) * 0.52359878f;
            const float q[3] = {p[0]+5.f*std::cos(angle),p[1]+5.f*std::sin(angle),surface};
            float w[3];
            if (!mesh.Project(q,w,0.4f,0.6f,0.6f,true) || mesh.SolidAbove(w) ||
                !mesh.Reachable(w,goal,2.6f,&bounds)) continue;
            // Another disconnected start next to the last one: discourage the return
            // on this bot's next routes. A sole route through here remains usable.
            if (now < watchUntil && std::hypot(p[0]-origin[0],p[1]-origin[1]) <= 3.f &&
                std::fabs(p[2]-origin[2]) <= 2.f)
            {
                avoid = NavCostPoint{{origin[0],origin[1],origin[2]},7.f,8.f};
                avoidUntil = now + 20.f;
            }
            watchUntil = 0;
            origin[0]=p[0]; origin[1]=p[1]; origin[2]=p[2];
            waypoint[0]=w[0]; waypoint[1]=w[1]; waypoint[2]=w[2];
            until = now + 4.f;
            return true;
        }
        return false;
    }
};
}
