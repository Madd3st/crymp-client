// Engine-free route clearance. Distances are to the already eroded navmesh boundary.
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <vector>
#include "BotCorners.h"

namespace WarsBots {
using ClearancePoint = std::array<float, 3>;

// Query supplies Begin(point), Project(point,out), Distance(point), Visible(a,b).
// Plan all corners together before validating segments. This lets two nearby turns
// move away from a boundary together, without being pinned by the other's raw point.
// Keep endpoints and executor-owned points exact.
template<class Query>
int ClearRouteCorners(const float* start, std::vector<float>& xyz,
    const std::vector<bool>& fixed, Query& query, float wanted = .405f) // 5 mm numeric margin over .4 m
{
    const size_t count = xyz.size()/3;
    if (count < 2) return 0;
    const auto original = xyz;
    struct Choice {
        ClearancePoint pos{};
        float clearance=0, score=-1;
        int previous=-1;
    };
    struct Turn {
        // Raw, full, legacy, two shorter shifts and the visible goal approach.
        std::array<Choice,6> choices{};
        int size=1;
        float baseline=0;
    };
    std::vector<Turn> turns(count);
    for (size_t i=0;i<count;++i)
        std::copy_n(&original[i*3],3,turns[i].choices[0].pos.begin());

    constexpr float diagonal = .70710678f;
    constexpr float directions[8][2] = {{1,0},{diagonal,diagonal},{0,1},{-diagonal,diagonal},
        {-1,0},{-diagonal,-diagonal},{0,-1},{diagonal,-diagonal}};
    for (size_t i=0; i+1<count; ++i)
    {
        if (i<fixed.size() && fixed[i]) continue;
        float* point = &xyz[i*3];
        if (!query.Begin(point)) continue;
        float distance = query.Distance(point);
        Turn& turn=turns[i];
        if (distance < 0 || distance >= wanted) continue;
        turn.choices[0].clearance=distance;
        // Bounded local search of the clearance field. A step past the medial
        // axis reduces min distance to the opposing wall, and is never accepted.
        // Shrinking steps resolve a narrow door centre to within 6.25 mm.
        for (float step=.2f; step>=.006f; step*=.5f)
        {
            for (int iteration=0; iteration<4 && distance<wanted; ++iteration)
            {
                ClearancePoint best{point[0],point[1],point[2]};
                float bestDistance = distance;
                struct Candidate { ClearancePoint point; float distance; } candidates[8];
                for (int k=0;k<8;++k)
                {
                    const float move = std::min(step,wanted-distance);
                    ClearancePoint candidate{point[0]+move*directions[k][0],point[1]+move*directions[k][1],point[2]};
                    candidates[k]={candidate,query.Distance(candidate.data())};
                }
                std::stable_sort(candidates,candidates+8,[](const Candidate& a,const Candidate& b){return a.distance>b.distance;});
                for (const auto& choice : candidates)
                {
                    if (choice.distance <= bestDistance+1e-5f) break;
                    const auto& candidate=choice.point; ClearancePoint snapped;
                    if (std::hypot(candidate[0]-original[i*3],candidate[1]-original[i*3+1]) > .8f) continue;
                    if (!query.Project(candidate.data(),snapped.data())) continue;
                    const float d = query.Distance(snapped.data());
                    // Stop at wanted rather than drifting sideways along a plateau.
                    if (d <= bestDistance+1e-5f) continue;
                    best = snapped; bestDistance = d;
                    break;
                }
                if (bestDistance <= distance+1e-5f) break;
                std::copy(best.begin(),best.end(),point);
                distance = bestDistance;
            }
        }
        const auto append=[&](const ClearancePoint& candidate,float gap) {
            if (gap<=turn.choices[0].clearance+1e-5f || turn.size>=int(turn.choices.size())) return;
            for (int j=0;j<turn.size;++j) if (turn.choices[j].pos==candidate) return;
            auto& choice=turn.choices[turn.size++];
            choice.pos=candidate;
            choice.clearance=gap;
        };
        append({point[0],point[1],point[2]},distance);
        const auto& raw=turn.choices[0].pos;
        const auto offer=[&](float x,float y) {
            const float p[]={x,y,raw[2]};
            ClearancePoint snapped;
            if (!query.Project(p,snapped.data())) return 0.f;
            const float gap=query.Distance(snapped.data());
            append(snapped,gap);
            return gap;
        };
        // Keep the old turn bisector as one candidate. It must pass the same
        // projection and incoming/outgoing segment tests as any other option.
        const auto legacy=OffsetCorner(i?&original[3*i-3]:start,raw.data(),&original[3*i+3]);
        if (legacy.moved) turn.baseline=offer(legacy.x,legacy.y);
        if (distance>.1f)
        {
            for (float scale : {.65f,.35f})
                offer(raw[0]+scale*(point[0]-raw[0]),raw[1]+scale*(point[1]-raw[1]));
        }
        // The fixed goal can lie behind a second corner. Merely shortening
        // an outward offset then approaches the first wall again. Probe the
        // visible part of the local clearance field around the original turn.
        const bool fixedNext=i+2==count || (i+1<fixed.size() && fixed[i+1]);
        const float* next=&original[3*i+3];
        if (fixedNext && !query.Visible(point,next))
        {
            ClearancePoint best;
            float bestDistance=turn.choices[0].clearance;
            for (float radius : {.75f*wanted,.5f*wanted})
                for (const auto& direction : directions)
                {
                    const float p[]={raw[0]+radius*direction[0],raw[1]+radius*direction[1],raw[2]};
                    ClearancePoint snapped;
                    if (query.Distance(p)<=bestDistance || !query.Project(p,snapped.data())) continue;
                    const float gap=query.Distance(snapped.data());
                    if (gap<=bestDistance || !query.Visible(snapped.data(),next)) continue;
                    best=snapped;
                    bestDistance=gap;
                }
            if (bestDistance>turn.choices[0].clearance) append(best,bestDistance);
        }
    }
    // A turn has independent alternatives. Keep the best reachable prefix for
    // each choice; one forbidden leg cannot invalidate unrelated improvements.
    // Two untouched endpoints preserve the original Detour leg. Every changed
    // leg must be fully traversable, even next to a fixed start, goal or link.
    for (size_t i=0;i<count;++i)
    {
        Turn& turn=turns[i];
        const Turn* prev=i?&turns[i-1]:nullptr;
        for (int j=0;j<turn.size;++j)
        {
            Choice& to=turn.choices[j];
            const float gap=std::min(wanted,to.clearance);
            // Prioritise capsule room at tight turns and preserve an existing
            // safe margin before buying additional space at a different turn.
            const float value=gap+4.f*std::min(gap,.1f)+2.f*std::min(gap,turn.baseline);
            for (int k=0;k<(prev?prev->size:1);++k)
            {
                const float score=prev?prev->choices[k].score:0.f;
                if (score<0 || score+value<=to.score) continue;
                if ((j || k) && !query.Visible(prev?prev->choices[k].pos.data():start,to.pos.data())) continue;
                to.score=score+value;
                to.previous=k;
            }
        }
    }
    int changed=0, selected=0; // the final point is fixed
    for (size_t i=count;i-->0;)
    {
        const Choice& choice=turns[i].choices[selected];
        std::copy_n(choice.pos.data(),3,&xyz[3*i]);
        if (selected) ++changed;
        selected=choice.previous;
    }
    return changed;
}
}
