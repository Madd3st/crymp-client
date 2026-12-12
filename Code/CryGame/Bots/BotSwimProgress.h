#pragma once
#include <cmath>

namespace WarsBots {
// Replanning and receiving new orders are not physical progress.
struct SwimProgress
{
    float since = -1, last = -1, x = 0, y = 0, until = -1;
    float waypoint[3] = {};
    bool reverse = false;

    bool Probe(float now, float px, float py)
    {
        if (last < 0 || now < last || now - last > 1.f) *this = {};
        last = now;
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
