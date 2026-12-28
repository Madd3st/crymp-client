// DS-048 #3: PS-1 capture goal. Engine-free planner: pick the nearest capturable point that is not owned by the
// bot's team, weighted by the point value (nCaptureIndex) and by power generation, then hold it until captured and
// move to the next. The engine adapter (BotPSCapture.cpp) supplies the live owner teams; no engine includes here.
#pragma once
#include <cmath>
#include <vector>

namespace WarsBots {

struct PsCapturePoint
{
    int id = 0;              // capturable entity id (flag/factory/alien energy point): ownership/events
    int areaId = 0;          // DS-072: verified AreaShape ENTITY id from the level XML (never the local number)
    int areaLocalId = 0;     // Properties.captureAreaId: local area number inside that shape
    int ownerTeam = 0;       // 0 = neutral
    int value = 1;           // nCaptureIndex 1..3 (100/200/300 PP per DS-028)
    int captureSeconds = 15; // informational
    bool capturable = true;
    bool power = false;      // AlienEnergyPoint: power is the first objective
    int kind = 1;            // SPEC-005 PsKind: 0 energy, 1 factory, 2 prototype, 3 bunker (BotTeamOrders.h)
    bool validAreaGoal = false; // independent of actor reachability
    bool hasDestination = false; // DS-072: x/y/z is an interior area destination, not the entity pivot
    float x = 0, y = 0, z = 0;
    // The destination belongs to areaId. Occupancy includes every validated
    // shape sharing the capture binding, even without a path to its interior.
    std::vector<int> boundAreas;
    template<class Visit> void ForEachArea(Visit visit) const
    {
        if (areaId) visit(areaId);
        for (int id : boundAreas) if (id != areaId) visit(id);
    }
};

struct PsCapturePlan
{
    bool valid = false;
    bool hold = false;       // already inside the capture radius
    int id = 0;
    float x = 0, y = 0, z = 0;
};

class BotPSCapture
{
public:
    void Reset() { m_target = 0; }
    int Target() const { return m_target; }

    // Nearest point not owned by `team`; value/power bonus -8 m/-6 m. Keeps the current target while it is still
    // capturable and not beaten by more than `switchMargin` metres (no oscillation between equal points).
    // DS-072: `hold` is the native capture-area membership of the current target, not a 6 m pivot sphere.
    PsCapturePlan Update(const PsCapturePoint* points, int count, int team, float bx, float by, float bz,
                         bool currentInside = false, float switchMargin = 15.f)
    {
        PsCapturePlan plan;
        if (!points || count <= 0 || team == 0) { m_target = 0; return plan; }
        int best = 0, current = 0;
        float bestScore = 1e9f, currentScore = 1e9f;
        for (int i = 0; i < count; ++i)
        {
            const PsCapturePoint& p = points[i];
            if (!p.capturable || !p.hasDestination || p.ownerTeam == team) continue;
            const float dx = p.x - bx, dy = p.y - by, dz = p.z - bz;
            const float d = std::sqrt(dx * dx + dy * dy + dz * dz);
            const float score = d - 8.0f * float(p.value > 0 ? p.value : 1) - (p.power ? 6.0f : 0.0f);
            if (p.id == m_target) { current = p.id; currentScore = score; }
            if (score < bestScore) { best = p.id; bestScore = score; }
        }
        if (!best) { m_target = 0; return plan; }
        // Hysteresis: keep a valid current target unless the alternative is clearly better.
        if (current && best != current && currentScore <= bestScore + switchMargin)
        {
            best = current;
        }
        m_target = best;
        for (int i = 0; i < count; ++i)
        {
            if (points[i].id != best) continue;
            plan.valid = true;
            plan.id = best;
            plan.x = points[i].x; plan.y = points[i].y; plan.z = points[i].z;
            plan.hold = (best == current) && currentInside;
            break;
        }
        return plan;
    }

private:
    int m_target = 0;
};

} // namespace WarsBots
