#pragma once
#include "CryGame/Bots/BotNavMeshCore.h"
#include <cmath>

namespace WarsBots {
// Replanning alone cannot clear a failed approach. Count failures only
// during continuous travel on the same order, inside a small neighbourhood.
struct OrderProgress
{
    int order = 0, failures = 0;
    float tick = -1, first = 0, x = 0, y = 0;
    float lastFailure = 0, lastX = 0, lastY = 0;
    float until = 0, retryAt = 0, via[3] = {};
    float localSince = -1, localX = 0, localY = 0;
    float initialDistance = 0;
    bool right = false;
    bool uphill = false;
    float lastCorner[3] = {};
    NavCostPoint failedApproach;
    bool reachedVia = false;

    // On the return leg prefer another corridor. Never forbid the only path.
    const NavCostPoint* ReturnCost(int id, float now) const
    {
        return reachedVia && id == order && now == tick && now < retryAt ? &failedApproach : nullptr;
    }

    bool Travel(int id, float now, const float* p)
    {
        if (id != order || now < tick || now-tick > 1.f) *this = {};
        order = id;
        tick = now;
        if (localSince < 0 || std::hypot(p[0]-localX,p[1]-localY)>10.f)
        {
            localSince = now;
            localX = p[0];
            localY = p[1];
        }
        // A short backoff can leave the first radius but stay beside the
        // latest failure. Forget the cluster only after leaving both.
        if (failures)
        {
            const bool nearLast = failures > 1 && std::hypot(p[0]-lastX,p[1]-lastY) <= 16.f;
            if (!nearLast && std::hypot(p[0]-x,p[1]-y) > 16.f) failures = 0;
            if (!nearLast) lastFailure = first;
        }
        if (failures && now-first > 45.f)
        {
            failures = now-lastFailure <= 45.f ? 1 : 0;
            first = lastFailure;
            x = lastX;
            y = lastY;
        }
        if (until <= 0) return false;
        const float remaining=std::hypot(p[0]-via[0],p[1]-via[1]);
        if (remaining < 2.f) { until = 0; reachedVia = true; }
        else if (now >= until)
        {
            // One grace period for net progress, still inside the 20s retry cooldown.
            until = initialDistance-remaining >= 6.f ? until+6.f : 0.f;
            initialDistance = 0;
        }
        return now < until;
    }

    bool Failed(float now, const float* p, const float* corner=nullptr)
    {
        if (!order || tick != now || now < retryAt) return false;
        // Count only failures back in the original neighbourhood. Do not
        // chain unrelated stalls along a route that is still advancing.
        if (failures && std::hypot(p[0]-x,p[1]-y) > 16.f) failures = 0;
        if (!failures) { first = now; x = p[0]; y = p[1]; }
        // Two separate backoffs below the same elevated corner indicate a
        // repeated climb failure even when recovery moved the bot downhill.
        const bool below = corner && corner[2]-p[2] >= 3.f;
        const bool repeated = failures && below && uphill && now-lastFailure>=15.f &&
            std::hypot(corner[0]-lastCorner[0],corner[1]-lastCorner[1],corner[2]-lastCorner[2])<1.f;
        uphill = below;
        if (below) for (int i=0;i<3;++i) lastCorner[i]=corner[i];
        lastFailure = now; lastX = p[0]; lastY = p[1];
        ++failures;
        if (!repeated && (failures < 3 || now-first < 15.f)) return false;
        return BeginRetry(now);
    }

    // A valid path does not imply progress. Count prolonged confinement
    // independently of recovery events, only on uninterrupted travel.
    bool Confined(float now)
    {
        if (!order || tick!=now || now<retryAt || failures<2 || first<localSince ||
            now-first<15.f || now-localSince<45.f) return false;
        return BeginRetry(now);
    }

    bool BeginRetry(float now)
    {
        reachedVia = false;
        failures = 0;
        localSince = -1;
        retryAt = now + 20.f;
        right = !right;
        return true;
    }

    void StartDetour(const float* p, const float* v)
    {
        reachedVia = false;
        failedApproach = NavCostPoint{{p[0],p[1],p[2]},16.f,8.f};
        via[0]=v[0]; via[1]=v[1]; via[2]=v[2];
        initialDistance=std::hypot(p[0]-via[0],p[1]-via[1]);
        until=tick+12.f;
    }

    // A lateral waypoint is advisory. Normal pathfinding and movement
    // must still succeed, and both legs must be reachable in this direction.
    bool Reroute(const NavMeshCore& mesh, const float* p, const float* goal)
    {
        const float dx=goal[0]-p[0], dy=goal[1]-p[1];
        const float len=std::hypot(dx,dy);
        if (len < 35.f) return false;
        for (float ahead : {6.f, -8.f, 14.f})
        for (float side : {1.f,-1.f})
        {
            const float s=right ? side : -side;
            const float q[3]={p[0]+(ahead*dx-22*s*dy)/len,p[1]+(ahead*dy+22*s*dx)/len,p[2]};
            float v[3];
            if (!mesh.Project(q,v,2.f,6.f,6.f) || !mesh.Reachable(p,v,2.6f) ||
                !mesh.Reachable(v,goal,2.6f)) continue;
            StartDetour(p,v);
            return true;
        }
        return false;
    }
};
}
