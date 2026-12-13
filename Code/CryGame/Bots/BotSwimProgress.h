#pragma once
#include <cmath>

namespace WarsBots {
// Replanning and receiving new orders are not physical progress.
struct SwimProgress
{
    float since = -1, last = -1, x = 0, y = 0, until = -1;
    float waypoint[3] = {};
    bool reverse = false;
    float originX = 0, originY = 0, watchUntil = -1;
    bool departed = false, returned = false;

    void BeginLeg(float now, float px, float py, bool extended)
    {
        originX = px; originY = py;
        watchUntil = now + 30.f;
        departed = returned = false;
        until = now + (extended ? 10.f : 6.f);
    }

    bool Probe(float now, float px, float py)
    {
        if (last < 0 || now < last || now - last > 1.f) *this = {};
        last = now;
        if (now <= watchUntil)
        {
            const float distance = std::hypot(px-originX,py-originY);
            if (distance >= 4.f) departed = true;
            if (departed && distance <= 3.f) returned = true;
            if (distance >= 20.f) watchUntil = -1;
        }
        if (now > watchUntil) returned = false;
        if (since < 0 || std::hypot(px-x, py-y) >= 4.f)
        {
            since = now; x = px; y = py;
        }
        if (now - since < 10.f) return false;
        since = now;
        reverse = !reverse;
        return true;
    }

    bool Following(float now, float px, float py)
    {
        if (now >= until) return false;
        if (std::hypot(px-waypoint[0], py-waypoint[1]) > 1.f) return true;
        until = -1;
        return false;
    }
};
}
