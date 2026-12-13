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

    bool Update(const NavMeshCore& mesh, float now, int id, const float* p, float surface, const float* goal, bool allowStart=true)
    {
        if (target != id || now < last || now-last > 1.f) until = 0;
        last = now;
        target = id;
        if (now < until)
        {
            const float dist = std::hypot(p[0]-waypoint[0],p[1]-waypoint[1]);
            if (dist > 1.f && dist <= 7.f && std::fabs(p[2]-surface) < 2.5f) return true;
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
            waypoint[0]=w[0]; waypoint[1]=w[1]; waypoint[2]=w[2];
            until = now + 4.f;
            return true;
        }
        return false;
    }
};
}
