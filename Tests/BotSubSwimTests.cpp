#include "CryGame/Bots/BotTransport.h"
// SPEC-006a p. 4 (D-058): real NavMeshCore on the shipped Shore navmesh (Tools/RecastBake/meshes, bake b23e85ff).
// Under the submarine deck the bot is below solid ground polygons and the nearest open water lies 15-19 m away at the
// hull side; out in the open sea nothing is overhead. Run from the repository root (CI does). No engine.
#include "CryGame/Bots/BotNavMeshCore.h"
#include "CryGame/Bots/BotSubSwim.h"
#include "CryGame/Bots/BotShoreExit.h"
#include "CryGame/Bots/BotOrderProgress.h"
#include "CryGame/Bots/BotTravelTasks.h"
#include "CryGame/Bots/BotPsHold.h"
#include <cmath>
#include "CryGame/Bots/BotSwimProgress.h"
#include <cstdio>
#include <string>
#include <vector>

using namespace WarsBots;

static int failures = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); ++failures; } } while (0)

int main(int argc, char** argv)
{
	const char* path = argc > 1 ? argv[1] : "Tools/RecastBake/meshes/Shore.navmesh";
	NavMeshCore m; std::string err;
	if (!m.LoadFile(path, &err)) { std::printf("FAIL load %s: %s\n", path, err.c_str()); return 1; }
    {
        const RidePoint boat={2102.f,1871.7f,99.94f}, car={1808.63f,1250.94f,110.95f};
        const RidePoint proto={2135.32f,1482.51f,111.06f}, energy={1960.98f,1387.64f,110.26f};
        auto deep=[](const RidePoint&){return true;};
        auto water=PlanRide(m,boat,boat,proto,true,99.5f,deep);
        CHECK(water.boat && water.saving>3.f);
        RideAudit audit;
        auto traced=PlanRide(m,boat,boat,proto,true,99.5f,deep,0,0,&audit);
        CHECK(traced.end==water.end && traced.saving==water.saving && audit.drop);
        CHECK(std::string(audit.reason)=="eligible" && audit.saving==water.saving);
        const auto dry=[](const RidePoint&){return false;};
        CHECK(!PlanRide(m,boat,boat,proto,true,99.5f,dry,0,0,&audit).saving);
        CHECK(!audit.drop && std::string(audit.reason)=="board_depth");
        CHECK(!PlanRide(m,boat,boat,boat,true,99.5f,deep,0,0,&audit).saving);
        CHECK(!audit.drop && std::string(audit.reason)=="goal_lt90");
        const auto shortStrip=[&](const RidePoint& p){return RideDistance(boat,p)<12.f;};
        CHECK(!PlanRide(m,boat,boat,proto,true,99.5f,shortStrip,0,0,&audit).saving);
        CHECK(audit.drop && audit.shallow && audit.saving<=3.f && std::string(audit.reason)=="saving");
        // The longer western strip left both boatDiag drivers swimming
        // over 21 m. Rank only valid drops, keeping depth and savings gates.
        const RidePoint launchPoint={2081.f,1872.f,99.94f};
        const RidePoint offshore={2060.7f,1789.5f,99.5f};
        const auto landing=PlanRide(m,launchPoint,launchPoint,proto,true,99.5f,deep);
        CHECK(landing.boat && landing.saving>3.f && landing.Length()>=60.f);
        CHECK(BoatSwimOut(m,landing.end,proto,99.5f)<BoatSwimOut(m,offshore,proto,99.5f));
        CHECK(BoatSwimOut(m,landing.end,proto,99.5f)<=10.f);
        auto blocked=[&](const RidePoint& q){return RideDistance(q,landing.end)>3.f;};
        const auto alternative=PlanRide(m,launchPoint,launchPoint,proto,true,99.5f,blocked);
        CHECK(alternative.boat && blocked(alternative.end));
        // boatLand: the shore route lost on the first scan with 31 m to
        // swim to the hull. At the seat the shorter crossing is worthwhile.
        const RidePoint west={1968.99f,1535.72f,100.57f};
        const auto initial=PlanRide(m,{2051.f,1878.6f,97.37f},launchPoint,west,true,99.5f,deep);
        const auto atHull=PlanRide(m,{2078.26f,1873.87f,98.09f},launchPoint,west,true,99.5f,deep);
        CHECK(initial.boat && atHull.boat && initial.saving>3.f && atHull.saving>3.f);
        CHECK(BoatSwimOut(m,atHull.end,west,99.5f)<BoatSwimOut(m,initial.end,west,99.5f));
        CHECK(!PlanRide(m,launchPoint,launchPoint,west,true,99.5f,dry).boat);
        // A bank to the side was outside the narrow goal-facing fan.
        const auto sideDrop=PlanRide(m,{2078.26f,1873.87f,98.09f},launchPoint,energy,true,99.5f,deep);
        CHECK(sideDrop.boat && BoatSwimOut(m,sideDrop.end,energy,99.5f)<=10.f);
        // Refinement may use the last deep metres, never cross the first
        // failed depth probe, even if a later point would be deep again.
        auto shoal=[&](const RidePoint& q) {
            const float distance=RideDistance(q,launchPoint);
            return distance<42.5f || distance>46.f;
        };
        auto safe=PlanRide(m,launchPoint,launchPoint,proto,true,99.5f,shoal);
        CHECK(safe.boat && safe.Length()>40.f && safe.Length()<42.5f);
        // One blocked approach became clear between scans in boatDiag.
        // Rechecking it does not depend on tracing and cannot loop per tick.
        BoatOpening window;
        using Event=BoatOpening::Event;
        bool clear=false;
        int rays=0;
        auto atSea=[&](const RidePoint& q){++rays; return clear && q==boat;};
        CHECK(window.Poll(true,atSea)==Event::None);
        window.Begin(false);
        CHECK(window.Poll(false,atSea)==Event::None && !rays);
        CHECK(window.Poll(true,atSea)==Event::Swim);
        CHECK(window.Poll(true,atSea)==Event::None && !rays);
        window.Blocked(car);
        window.Blocked(boat);
        CHECK(window.Poll(true,atSea)==Event::None && rays==2);
        clear=true;
        CHECK(window.Poll(true,atSea)==Event::Clear && rays==4);
        CHECK(window.Poll(true,atSea)==Event::None && rays==4);
        window.Begin(true);
        window.Blocked(boat);
        window={}; // ride selected, cancelled, dismounted, or a new life
        CHECK(window.Poll(true,atSea)==Event::None && rays==4);
        // recoverB60 run-02, driver 131003. The initial turn took the boat
        // farther from the landing before the six-second stall check.
        RideState launch;
        launch.Begin(1281,243,water,0.f);
        // Approximate headings from seated MOVE TRACE. The live test uses
        // the vehicle transform, which the archived trace did not record.
        launch.Board(0.f,80.f,-0.53f);
        auto idle=launch, wrong=launch, carLaunch=launch, rider=launch;
        launch.Observe(5.2f,82.f,true,0.84f,2.7f);
        launch.Observe(6.12f,81.2f,true,0.95f,2.f);
        CHECK(!launch.stopping && !launch.arrived);
        auto timeout=launch, invalid=launch, later=launch;
        timeout.Observe(10.1f,81.f,true,1.f,3.f);
        invalid.Observe(6.2f,78.f,false,1.f,2.f);
        later.Observe(7.f,75.f,true);
        later.Observe(13.1f,74.f,true,1.f,3.f);
        carLaunch.plan.boat=false;
        rider.driver=1;
        for (auto* control : {&idle,&wrong,&carLaunch,&rider}) {
            control->Observe(5.2f,82.f,true,control==&wrong ? -0.5f : 0.9f,control==&idle ? 0.f : 3.f);
            control->Observe(6.12f,81.2f,true);
            CHECK(control->stopping && !control->arrived);
        }
        for (auto* control : {&timeout,&invalid,&later}) CHECK(control->stopping && !control->arrived);
        launch.Observe(8.f,70.f,true);
        launch.Observe(13.f,30.f,true);
        launch.Observe(17.f,5.f,true);
        CHECK(launch.stopping && launch.arrived);
        launch.Begin(1281,243,water,18.f);
        CHECK(!launch.launchTurn && !launch.stopping);
        CHECK(PlanRide(m,car,car,energy,false,99.5f,deep).saving>3.f);
        CHECK(!PlanRide(m,boat,boat,proto,true,99.5f,[](const RidePoint&){return false;}).saving);
        CHECK(!PlanRide(m,car,car,car,false,99.5f,deep).saving);
        RideState ride;
        ride.Begin(10,344,water,1.f);
        CHECK(!ride.ApproachRefusal(1.f,32.f));
        CHECK(!ride.ApproachRefusal(5.f,20.f));
        CHECK(!ride.ApproachRefusal(9.f,12.f));
        CHECK(!ride.ApproachRefusal(13.f,8.f));
        CHECK(!ride.ApproachRefusal(16.f,4.f));
        const char* stalled=ride.ApproachRefusal(22.f,4.f);
        CHECK(stalled && std::string(stalled)=="no_progress");
        ride.Begin(10,344,water,1.f);
        CHECK(!ride.ApproachRefusal(20.9f,6.f));
        const char* late=ride.ApproachRefusal(21.f,4.f);
        CHECK(late && std::string(late)=="timeout");
        CHECK(!PlanRide(m,car,car,energy,false,99.5f,deep,-1.f,-1.f).saving);
        // Shore at 63.07: bots #3 and #15 were 1.75 m apart, both ~20 m from the car.
        CHECK(ride.CanMeet(20.f,20.f,1.f));
        CHECK(ride.CanMeet(31.f,30.f,1.f));
        CHECK(ride.CanMeet(18.f,30.5f,1.f));
        CHECK(!ride.CanMeet(18.f,31.f,1.f));
        CHECK(!ride.CanMeet(40.f,37.f,1.f));
        CHECK(!ride.CanMeet(20.f,20.f,5.f));
        ride.Board(2.f,100.f);
        CHECK(!ride.CanMeet(20.f,20.f,2.f));
        CHECK(ride.CanShare(344,3.f) && !ride.CanShare(211,3.f));
        CHECK(!ride.CanShare(344,5.f));
        auto passenger=ride;
        passenger.driver=7;
        CHECK(!passenger.CanShare(344,3.f));
        const RidePoint start={1975.f,1523.f,101.f}, bunker={1963.5f,1310.12f,117.77f};
        auto route=PlanRide(m,start,start,bunker,false,99.5f,deep);
        CHECK(route.bent && route.Length()>130.f);
        // Shore range: a few cm of suspension drift must not move the turn 30 m later.
        for (int i=0;i<18;++i)
        {
            const RidePoint parked={1974.9f+0.02f*i,1523.1f,101.19f};
            const auto leg=PlanRide(m,{1978.66f,1534.48f,101.5f},parked,bunker,false,99.48f,deep);
            CHECK(leg.bent && leg.turn[1]>1425.f && leg.end[1]<1360.f);
            CHECK(RideDistance(leg.end,bunker)<60.f);
        }
        CHECK(PedestrianConflict(12,0,0,9,0,0));
        CHECK(PedestrianConflict(10,4,0,8,0,-4));
        CHECK(!PedestrianConflict(10,4,0,8,0,4));
        CHECK(!PedestrianConflict(10,0,4,8,0,0));
        CHECK(!PedestrianConflict(-3,0,0,8,0,0));
        RideState brake;
        CHECK(brake.BrakeForPedestrian(1,true) && brake.BrakeForPedestrian(1.2f,false));
        CHECK(!brake.BrakeForPedestrian(1.6f,false) && !brake.yieldSince);
        CHECK(brake.BrakeForPedestrian(2,true));
        CHECK(!brake.BrakeForPedestrian(8.1f,true) && brake.stopping);
        RideState turning;
        turning.Begin(11,96,route,0.f);
        CHECK(std::fabs(turning.Remaining(route.board)-route.Length())<0.1f);
        CHECK(!turning.passedTurn);
        CHECK(turning.Remaining(route.turn)>0.f && turning.passedTurn);
        if (route.extended) turning.Remaining(route.second);
        CHECK(turning.Remaining(route.end)==0.f);
        RidePlan triple{{0,0,0},{60,20,0},5.f,false,{20,0,0},true,{40,20,0},true};
        RideState testRide;
        testRide.Begin(11,96,triple,0.f);
        CHECK(testRide.Aim()==triple.turn);
        const auto steering=testRide.LookAhead({2,4,0},5.f);
        CHECK(steering[0]==14.f && steering[1]==0.f);
        CHECK(testRide.LookAhead({18,0,0},8.f)==triple.turn);
        CHECK(std::fabs(testRide.Remaining(triple.board)-triple.Length())<0.01f);
        testRide.Remaining(triple.turn);
        CHECK(testRide.Aim()==triple.second);
        CHECK(testRide.Remaining(triple.second)==20.f && testRide.Aim()==triple.end);
        testRide.Board(1.f,20.f);
        CHECK(!testRide.Reverse(3.f,0.f,true));
        CHECK(!testRide.Reverse(4.f,0.f,false));
        CHECK(!testRide.Reverse(4.f,2.f,true));
        CHECK(testRide.Reverse(4.f,0.f,true));
        CHECK(testRide.Reverse(5.f,1.f,true));
        CHECK(!testRide.Reverse(5.1f,1.f,false));
        CHECK(!testRide.Reverse(5.2f,0.f,true));
        testRide.Observe(7.1f,20.f,true);
        CHECK(!testRide.stopping && !testRide.Reverse(8.f,0.f,true));
        testRide.Observe(11.1f,20.f,true);
        CHECK(testRide.stopping && !testRide.Reverse(12.f,0.f,true));
        ride.Observe(5.f,50.f,true);
        CHECK(!ride.CanExit(5.f,0.f));
        auto stuck=ride;
        stuck.Observe(12.f,50.f,true);
        CHECK(stuck.stopping && !stuck.arrived);
        ride.Observe(9.f,4.f,true);
        CHECK(ride.arrived && !ride.CanExit(9.f,5.f) && ride.CanExit(9.f,1.f));
        ride.nextExit=10.f;
        CHECK(ride.boarded && !ride.CanExit(9.5f,0.f) && ride.CanExit(10.f,0.f));
    }
    // 52839d8e at t=550: reserve away from the snapped team base.
    {
        const float base[]={1839.8f,1238.6f,111.3f};
        const float positions[][3]={{1820.589f,1676.748f,100.977f},{1791.617f,1673.744f,100.224f},{1802.190f,1674.007f,100.366f}};
        for(const auto& pos:positions) CHECK(m.Reachable(pos,base,2.6f));
    }
    // e57447ac #14: verify the extra sector ray on the actual prototype mesh.
    {
        const float c[]={2135.32f,1482.51f,111.06f};
        float center[3];
        CHECK(m.Project(c,center,2.f,2.f,4.f));
        const HoldConfig cfg;
        bool usable=false;
        const float r=cfg.ringMax;
        for(float angle:RotationProbes(MakeApproach(0,0,20,-200),cfg,-5.74f,-13.81f))
        {
            const float q[]={c[0]+r*std::cos(angle),c[1]+r*std::sin(angle),c[2]};
            float s[3];
            std::vector<float> path;
            if(!m.Project(q,s,1.5f,6.f,6.f) || !m.FindPath(center,s,path)) continue;
            const float* prev=center;
            float len=0;
            for(size_t i=0;i+2<path.size();i+=3)
            {
                const float* v=&path[i];
                len+=std::hypot(v[0]-prev[0],v[1]-prev[1],v[2]-prev[2]);
                prev=v;
            }
            if(len<=cfg.pathMax) usable=true;
        }
        CHECK(usable);
    }
    // 0a50156d #14: both recoveries ended downhill from the same corner.
    {
        const float a[]={1982.8f,1551.9f,101.1f}, b[]={1985.3f,1548.4f,101.7f};
        const float corner[]={1995.9f,1552.1f,107.8f}, goal[]={2135.32f,1482.51f,111.06f};
        BotTravelTasks tasks;
        tasks.Approach(344,150.02f,a);
        CHECK(!tasks.Failure(m,150.02f,a,goal,corner).attempted);
        for(int i=151;i<=165;++i) tasks.Approach(344,float(i),b);
        tasks.Approach(344,165.13f,b);
        auto different=tasks, flat=tasks;
        CHECK(!different.Failure(m,165.13f,b,goal,goal).attempted);
        const float upper[]={b[0],b[1],107.8f};
        CHECK(!flat.Failure(m,165.13f,upper,goal,corner).attempted);
        const auto retry=tasks.Failure(m,165.13f,b,goal,corner);
        CHECK(retry.attempted && retry.found);
        CHECK(tasks.Approach(344,165.26f,b));
        auto same=tasks, hold=tasks, changed=tasks;
        same.ObserveOrder(344,true);
        hold.ObserveOrder(344,false);
        changed.ObserveOrder(211,true);
        CHECK(same.Approach(344,165.53f,b));
        CHECK(!hold.Approach(344,165.53f,b));
        CHECK(!changed.Approach(344,165.53f,b));
    }
    // d68e7f0d #6: two failed recoveries, then successful path refreshes
    // without leaving the same patch of ground on the way to 344.
    {
        const float origin[]={1989.92f,1550.09f,102.31f};
        const float a[]={1985.1f,1557.4f,102.7f}, b[]={1983.7f,1554.4f,101.5f};
        const float goal[]={2135.32f,1482.51f,111.06f};
        BotTravelTasks tasks;
        for(int i=0;i<45;++i)
        {
            const float now=402.57f+i;
            CHECK(!tasks.Approach(344,now,origin));
            if(i==25 || i==34)
            {
                const float* p=i==25?a:b;
                const float t=i==25?427.62f:436.85f;
                tasks.Approach(344,t,p);
                CHECK(!tasks.Failure(m,t,p,goal).attempted);
            }
        }
        BotTravelTasks changed=tasks, moved=tasks;
        CHECK(!changed.Approach(211,447.57f,origin,&m,goal).attempted);
        CHECK(!moved.Approach(344,447.57f,goal,&m,goal).attempted);
        auto retry=tasks.Approach(344,447.57f,origin,&m,goal);
        CHECK(retry.attempted && retry.found && retry.point);
        CHECK(!tasks.Approach(344,447.7f,origin,&m,goal).attempted);
    }
    // Two backoffs in the pit, a short excursion, then failure near both
    // starts. Crossing the first radius alone did not get either bot out.
    {
        struct Case { int id; float a[3], b[3], turn[3], c[3], goal[3], times[4]; };
        const Case cases[] = {
            // f0bf219c #15, lines 26070/26846/27728/28886.
            {316,{1982.4f,1241.9f,104.1f},{1986.f,1246.8f,102.5f},{1985.411f,1259.549f,103.3f},
             {1984.6f,1253.6f,102.7f},{2082.12f,1284.04f,124.46f},{243.82f,253.53f,263.27f,274.26f}},
            // 16a0e002 #11, after the order already changed from 316 to 211.
            {211,{1984.5f,1241.f,104.5f},{1987.4f,1247.1f,102.3f},{1985.514f,1259.903f,103.32f},
             {1982.2f,1243.9f,103.4f},{2149.41f,1292.33f,123.78f},{90.88f,100.58f,104.48f,115.61f}}
        };
        for (const auto& r : cases)
        {
            const float* t = r.times;
            BotTravelTasks tasks;
            auto travel = [&](BotTravelTasks& state, int id, int leg, const float* p, const float* q) {
                for (float time=t[leg]+.5f; time<t[leg+1]; time+=.5f)
                {
                    float v[3];
                    const float u=(time-t[leg])/(t[leg+1]-t[leg]);
                    for(int i=0;i<3;++i) v[i]=p[i]+u*(q[i]-p[i]);
                    state.Approach(id,time,v);
                }
                state.Approach(id,t[leg+1],q);
            };
            tasks.Approach(r.id,t[0],r.a);
            CHECK(!tasks.Failure(m,t[0],r.a,r.goal).attempted);
            travel(tasks,r.id,0,r.a,r.b);
            CHECK(!tasks.Failure(m,t[1],r.b,r.goal).attempted);
            auto left=tasks;
            travel(left,r.id,1,r.b,r.goal);
            travel(left,r.id,2,r.goal,r.c);
            CHECK(!left.Failure(m,t[3],r.c,r.goal).attempted);
            travel(tasks,r.id,1,r.b,r.turn);
            auto changed=tasks, onward=tasks;
            travel(changed,r.id+1,2,r.turn,r.c);
            CHECK(!changed.Failure(m,t[3],r.c,r.goal).attempted);
            travel(onward,r.id,2,r.turn,r.turn);
            CHECK(!onward.Failure(m,t[3],r.turn,r.goal).attempted);
            travel(tasks,r.id,2,r.turn,r.c);
            const auto retry=tasks.Failure(m,t[3],r.c,r.goal);
            CHECK(retry.attempted && retry.found && retry.point);
            CHECK(!tasks.Failure(m,t[3],r.c,r.goal).attempted);
        }
    }
    // 6daab592 #10: the first failure expires, but the last three fit in 45s.
    {
        OrderProgress retry;
        const float times[]={561.46f,587.03f,608.99f,619.15f};
        const float positions[][2]={{1984.1f,1550.4f},{1986.5f,1549.7f},
                                    {1990.f,1554.3f},{1990.1f,1556.8f}};
        for(int i=0;i<4;++i)
        {
            if(i) for(float t=times[i-1]+1.f;t<times[i];t+=1.f)
                retry.Travel(211,t,positions[i-1]);
            retry.Travel(211,times[i],positions[i]);
            CHECK(retry.Failed(times[i],positions[i])==(i==3));
        }
    }
    // 41e7d3ad #6: still closing on the uphill waypoint at 158.63.
    {
        const float start[]={2007.89f,1765.38f,103.65f};
        const float uphill[]={2018.87f,1764.94f,107.64f};
        const float via[]={2029.11f,1768.8f,113.26f};
        OrderProgress moving;
        moving.Travel(344,146.55f,start);
        moving.StartDetour(start,via);
        OrderProgress stalled=moving;
        for(int i=1;i<=12;++i)
        {
            CHECK(moving.Travel(344,146.5f+i,i<6?start:uphill));
            CHECK(stalled.Travel(344,146.5f+i,start));
        }
        CHECK(!stalled.Travel(344,158.63f,start));
        CHECK(moving.Travel(344,158.63f,uphill));
        OrderProgress arrived=moving;
        CHECK(!arrived.Travel(344,159.f,via));
        CHECK(!arrived.Travel(344,159.5f,start));
        for(int i=1;i<=5;++i) CHECK(moving.Travel(344,158.63f+i,uphill));
        CHECK(!moving.Travel(344,164.63f,uphill));
    }
    // 700d93c7, #5. Three failed recoveries on the same approach.
    {
        OrderProgress progress;
        const float a[]={2114.f,1379.1f,109.2f}, b[]={2110.f,1390.6f,111.4f}, c[]={2113.9f,1379.4f,109.3f};
        const float goal[]={2082.12f,1284.04f,124.46f};
        for(int i=0;i<=28;++i)
        {
            const float* p=i==12?b:i==28?c:a;
            progress.Travel(316,float(i),p);
            if(i==0 || i==12 || i==28) CHECK(progress.Failed(float(i),p)==(i==28));
        }
        CHECK(progress.Reroute(m,c,goal));
        BotTravelTasks tasks;
        for(int i=0;i<=28;++i)
        {
            const float* p=i==12?b:i==28?c:a;
            CHECK(!tasks.Approach(316,float(i),p));
            if(i==0 || i==12 || i==28)
            {
                const auto result=tasks.Failure(m,float(i),p,goal);
                CHECK(result.attempted==(i==28));
                CHECK(result.found==(i==28));
            }
        }
        CHECK(tasks.Approach(316,29.f,c));
        tasks.Reset();
        CHECK(!tasks.Approach(316,29.1f,c));
        CHECK(tasks.Order()==316);
        tasks.CancelApproach();
        CHECK(tasks.Order()==0);
        CHECK(progress.Travel(316,29.f,c));
        CHECK(!progress.Travel(344,30.f,c));
        CHECK(!progress.Failed(31.f,c)); // no travel tick
        CHECK(!progress.Travel(344,35.f,c));
        CHECK(!progress.Failed(35.f,c));
        progress.Travel(344,36.f,goal);
        CHECK(progress.failures==0);
    }
    // 060a6c4a #14: the order became reachable 3.3 m short of open water.
    {
        BotTravelTasks tasks;
        const float foot[]={2085.6f,1779.0f,98.5f}, goal[]={2135.32f,1482.51f,111.06f};
        const float afloat[]={2085.76f,1780.69f,97.95f};
        const auto start=tasks.Shore(m,463.28f,344,foot,99.4f,goal);
        CHECK(start.attempted && start.point);
        tasks.Shore(m,464.f,344,foot,99.4f,goal);
        tasks.Shore(m,465.f,344,foot,99.4f,goal);
        const auto resume=tasks.Shore(m,465.29f,344,afloat,99.4f,goal,true);
        CHECK(resume.point && resume.point==start.point && !resume.attempted);
        auto changed=tasks;
        CHECK(!changed.Shore(m,465.4f,211,afloat,99.4f,goal,true).point);
        CHECK(!tasks.Shore(m,465.5f,344,start.point,99.4f,goal,true).point);
        CHECK(!tasks.Shore(m,476.f,344,foot,99.4f,goal,true).point);
    }
    // fb573e1f: disconnected shallows during the order to capture bunker 211.
    {
        const float foot[3]={2087.81f,1780.16f,99.58f}, bunker[3]={2149.41f,1292.33f,123.78f};
        CHECK(!m.Reachable(foot,bunker,2.6f));
        ShoreExit exit;
        CHECK(exit.Update(m,600.f,211,foot,99.4f,bunker));
        BotTravelTasks tasks;
        CHECK(tasks.Shore(m,600.f,211,foot,99.4f,bunker).attempted);
        CHECK(tasks.Shore(m,600.1f,211,foot,99.4f,bunker).point);
        tasks.CancelShore();
        CHECK(!tasks.Shore(m,600.2f,211,foot,99.4f,bunker).point);
        const auto water=WaterQueryBounds();
        CHECK(m.Reachable(exit.waypoint,bunker,2.6f,&water));
        CHECK(exit.Update(m,600.2f,211,foot,99.4f,bunker));
        CHECK(!exit.Update(m,600.4f,212,foot,99.4f,bunker));
        CHECK(!exit.Update(m,610.f,211,foot,90.f,bunker));
        CHECK(!exit.Update(m,620.f,211,foot,99.4f,foot));
    }
    // 62c2b032 #12, t=671.27: after the lateral leg the next path crossed the failed slope again.
    {
        const float pit[]={2111.6f,1389.3f,111.f}, goal[]={2082.12f,1284.04f,124.46f};
        const float via[]={2131.2f,1377.6f,107.9f}, reached[]={2131.30f,1379.06f,107.65f};
        OrderProgress order;
        order.Travel(316,671.27f,pit);
        order.BeginRetry(671.27f);
        order.StartDetour(pit,via);
        for(float t=672;t<676;t+=1.f) CHECK(order.Travel(316,t,pit));
        CHECK(!order.ReturnCost(316,675.f));
        CHECK(!order.Travel(316,675.56f,reached));
        NavCostContext cost;
        cost.botSeed=12u*2654435761u;
        cost.points=order.ReturnCost(316,675.56f);
        CHECK(cost.points);
        cost.pointCount=cost.points ? 1 : 0;
        m.SetCostContext(&cost);
        std::vector<float> path;
        CHECK(m.FindPath(reached,goal,path));
        m.SetCostContext(nullptr);
        CHECK(!path.empty() && std::hypot(path[0]-pit[0],path[1]-pit[1])>16.f);
        CHECK(!order.ReturnCost(211,675.56f));
        CHECK(!order.ReturnCost(316,692.f));
        order.Travel(316,678.f,reached);
        CHECK(!order.ReturnCost(316,678.f));
    }
    // a8bb3853 #14: movement control ended at 376.18. Momentum took the bot
    // inside 1 m at 376.51, then it returned to the same disconnected patch.
    {
        const float goal[]={2135.32f,1482.51f,111.06f};
        const float start[]={2088.5f,1780.8f,99.7f}, retry[]={2087.1f,1780.6f,98.9f};
        const float samples[][4]={
            {373.02f,2087.986f,1780.989f,99.174f},
            {373.52f,2087.781f,1781.318f,98.851f},
            {374.03f,2087.597f,1781.619f,98.558f},
            {374.77f,2087.490f,1781.987f,98.268f},
            {375.51f,2087.019f,1783.004f,97.713f},
            {376.03f,2086.681f,1783.702f,97.511f}
        };
        const float before[]={2086.535f,1784.058f,97.423f}, near[]={2086.405f,1784.477f,97.396f};
        BotTravelTasks tasks;
        CHECK(tasks.Shore(m,372.18f,344,start,99.4f,goal).attempted);
        for (const auto& row : samples) CHECK(tasks.Shore(m,row[0],344,row+1,99.4f,goal,true).point);
        CHECK(!tasks.Shore(m,376.27f,344,before,99.4f,goal,true).point);
        auto missed=tasks, interrupted=tasks, canceled=tasks, expired=tasks;
        CHECK(!tasks.Shore(m,376.51f,344,near,99.4f,goal,true).point);
        CHECK(!tasks.ShoreCost(376.51f,344,near));
        CHECK(tasks.Shore(m,380.36f,344,retry,99.4f,goal).attempted);
        CHECK(tasks.ShoreCost(380.36f,344,retry));
        canceled.CancelShore();
        canceled.Shore(m,376.51f,344,near,99.4f,goal,true);
        interrupted.Shore(m,377.51f,344,near,99.4f,goal,true);
        expired.Shore(m,377.21f,344,before,99.4f,goal,true);
        expired.Shore(m,378.10f,344,before,99.4f,goal,true);
        CHECK(!expired.Shore(m,378.22f,344,near,99.4f,goal,true).point);
        for (auto* control : {&missed,&interrupted,&canceled,&expired}) {
            CHECK(control->Shore(m,380.36f,344,retry,99.4f,goal).attempted);
            CHECK(!control->ShoreCost(380.36f,344,retry));
        }
    }
    // Two archived exits. Getting to the first open-water step is not enough:
    // a second exit from the same shallows must steer away from the previous start.
    {
        struct Replay {
            unsigned bot; int id; float startTime, retryTime;
            float start[3], nearStep[3], retry[3], afloat[3], order[3], destination[3];
        };
        const Replay cases[] = {
            // f0bf219c #14: exit lines 52887 and 53821, then a path to the post.
            {14,344,513.4f,521.64f,{2088.2f,1780.7f,99.5f},{2085.913f,1784.390f,97.063f},
             {2086.7f,1779.9f,99.f},{2086.94f,1783.98f,97.54f},
             {2135.32f,1482.51f,111.06f},{2121.46f,1476.77f,110.24f}},
            // 4b90fef3 #8: same pattern on another stretch, heading to energy.
            {8,64,331.4f,339.45f,{2013.2f,1636.9f,98.8f},{2016.782f,1638.987f,97.874f},
             {2014.5f,1637.2f,98.5f},{2018.870f,1639.291f,98.141f},
             {1960.98f,1387.64f,110.26f},{1960.98f,1387.64f,110.26f}}
        };
        for (const Replay& r : cases)
        {
            BotTravelTasks tasks;
            const float t=r.startTime, retry=r.retryTime;
            CHECK(tasks.Shore(m,t,r.id,r.start,99.4f,r.order).attempted);
            CHECK(!tasks.ShoreCost(t,r.id,r.start));
            auto noArrival=tasks;
            CHECK(!tasks.Shore(m,t+1,r.id,r.nearStep,99.4f,r.order,true).point);
            CHECK(!tasks.ShoreCost(t+1,r.id,r.nearStep));
            auto expired=tasks;
            CHECK(expired.Shore(m,retry+36,r.id,r.retry,99.4f,r.order).attempted);
            CHECK(!expired.ShoreCost(retry+36,r.id,r.retry));
            auto changed=tasks;
            CHECK(changed.Shore(m,retry,r.id+1,r.retry,99.4f,r.order).attempted);
            CHECK(!changed.ShoreCost(retry,r.id+1,r.retry));
            CHECK(tasks.Shore(m,retry,r.id,r.retry,99.4f,r.order).attempted);
            CHECK(!tasks.Shore(m,retry+1,r.id,r.afloat,99.4f,r.order,true).point);
            NavCostContext cost;
            cost.botSeed=r.bot*2654435761u;
            cost.points=tasks.ShoreCost(retry+1,r.id,r.afloat);
            cost.pointCount=cost.points ? 1 : 0;
            const auto water=WaterQueryBounds(99.4f-r.afloat[2]);
            std::vector<float> path;
            std::vector<NavPathLink> links;
            m.SetCostContext(&cost);
            const bool found=m.FindPathLinks(r.afloat,r.destination,path,links,nullptr,&water);
            m.SetCostContext(nullptr);
            CHECK(found && !path.empty());
            if (!path.empty())
            {
                const auto distance=[&](const float* p){return std::hypot(p[0]-r.start[0],p[1]-r.start[1]);};
                CHECK(distance(path.data()) > distance(r.afloat));
            }
            CHECK(cost.points);
            CHECK(!tasks.ShoreCost(retry+1,r.id+1,r.afloat));
            CHECK(!tasks.ShoreCost(retry+1,r.id,r.destination));
            CHECK(!tasks.ShoreCost(retry+31,r.id,r.afloat));
            noArrival.Shore(m,retry,r.id,r.retry,99.4f,r.order);
            CHECK(!noArrival.ShoreCost(retry,r.id,r.retry));
            auto rewound=tasks;
            rewound.Shore(m,t,r.id,r.start,99.4f,r.order);
            CHECK(!rewound.ShoreCost(retry+1,r.id,r.afloat));
            auto canceled=tasks;
            canceled.CancelShore();
            CHECK(!canceled.ShoreCost(retry+1,r.id,r.afloat));
            tasks.Reset();
            CHECK(!tasks.ShoreCost(retry+1,r.id,r.afloat));
        }
    }
    // 6cdab19c #14: first short leg succeeded, normal steering returned
    // to the same hull. A second probe must not repeat the same local leg.
    {
        BotTravelTasks tasks;
        const float target[]={2135.32f,1482.51f,111.06f};
        const auto water=WaterQueryBounds(1.4f);
        const float xs[]={2087.8f,2089.1f,2090.6f,2092.2f,2092.f,2089.f,2087.8f};
        const float ys[]={1893.7f,1894.6f,1894.9f,1895.1f,1894.9f,1895.7f,1896.55f};
        int probes=0;
        for(int i=-10;i<=18;++i)
        {
            const int j=i<0?0:i>6?6:i;
            const float p[]={xs[j],ys[j],98.1f};
            const auto leg=tasks.Swim(m,float(i+78),p,target,water);
            if(!leg.attempted) continue;
            ++probes;
            CHECK(leg.found && leg.point);
            if(!leg.point) continue;
            CHECK(m.RayClear(p,leg.point,&water));
            CHECK(m.Reachable(leg.point,target,2.6f,&water));
            if(probes==2) CHECK(std::hypot(leg.point[0]-p[0],leg.point[1]-p[1])>10.f);
        }
        CHECK(probes==2);
    }
    {
        SwimProgress watch;
        watch.Probe(0,0,0);
        watch.BeginLeg(0,0,0,false);
        watch.Probe(1,1,0);
        CHECK(!watch.returned);
        watch.Probe(2,5,0);
        watch.Probe(3,2,0);
        CHECK(watch.returned);
        watch.Probe(4,21,0);
        CHECK(!watch.returned);
        watch.Probe(5,1,0);
        CHECK(!watch.returned);
    }
    // trafficEB #14: the short westward probe succeeded on the mesh six
    // times, but the actor's X stayed at 2087.77. A retry must try the other side.
    {
        BotTravelTasks tasks;
        const float target[]={1960.98f,1387.64f,110.26f};
        const auto water=WaterQueryBounds(1.3f);
        const float first[]={2087.77f,1894.7f,98.2f}, second[]={2087.77f,1897.6f,98.2f};
        for (int i=0;i<10;++i) CHECK(!tasks.Swim(m,float(i),first,target,water).attempted);
        auto leg=tasks.Swim(m,10.f,first,target,water);
        CHECK(leg.point && leg.point[0]<first[0]-4.f);
        for (int i=11;i<20;++i) CHECK(!tasks.Swim(m,float(i),second,target,water).attempted);
        auto retry=tasks.Swim(m,20.f,second,target,water);
        CHECK(retry.point && retry.point[0]>second[0]+10.f);
        CHECK(retry.point && m.RayClear(second,retry.point,&water) && !m.SolidAbove(retry.point));
        CHECK(retry.point && m.Reachable(retry.point,target,2.6f,&water));
        tasks.CancelSwim();
        CHECK(!tasks.Swim(m,21.f,second,target,water).attempted);
    }
    // 118654a7 #14: after reaching a 14 m leg the path led back to the hull.
    // The forward diagonal on the old side must not outrank a clear retreat on the other.
    for (float y : {1893.9f,1895.3f,1896.4f})
    {
        const float target[]={2135.32f,1482.51f,111.06f};
        const float origin[]={2087.77f,y,98.1f};
        const auto water=WaterQueryBounds(1.41f);
        BotTravelTasks tasks;
        int now=0;
        float lastX=0;
        for (int attempt=0;attempt<3;++attempt)
        {
            BotTravelTasks::Step leg;
            for (int i=0;i<12 && !leg.attempted;++i)
                leg=tasks.Swim(m,float(now++),origin,target,water);
            CHECK(leg.attempted && leg.found && leg.point);
            if (!leg.point) break;
            const float dx=leg.point[0]-origin[0], dy=leg.point[1]-origin[1];
            CHECK(m.RayClear(origin,leg.point,&water) && !m.SolidAbove(leg.point));
            CHECK(m.Reachable(leg.point,target,2.6f,&water));
            if (attempt) CHECK(std::hypot(dx,dy)>10.f);
            if (attempt==2) CHECK(dx*lastX<0);
            lastX=dx;
            // Keep the samples continuous while the swimmer departs and returns.
            for (int i=1;i<=16;++i)
            {
                const float f=float(i<=8?i:16-i)/8.f;
                const float pos[]={origin[0]+f*dx,origin[1]+f*dy,origin[2]};
                const auto step=tasks.Swim(m,float(now++),pos,target,water);
                CHECK(!step.attempted);
            }
        }
    }
    // 689419d7: 25 unsuccessful probes against the hull while heading to 344.
    // Both side preferences must have an escape, even when forward diagonals fail.
    {
        const float target[3]={2135.32f,1482.51f,111.06f};
        const float poses[][3]={{2087.75f,1894.03f,98.10f},{2087.7f,1895.0f,98.1f},
                                {2087.7f,1895.3f,98.f},{2087.8f,1894.3f,98.f}};
        for (const auto& pos:poses) for (bool reverse:{false,true})
        {
            const auto water=WaterQueryBounds(99.4f-pos[2]);
            float out[3]={};
            const bool found=m.SwimDetour(pos,target,water,reverse,out);
            CHECK(found);
            if (!found) continue;
            CHECK(m.RayClear(pos,out,&water));
            CHECK(!m.SolidAbove(out));
            CHECK(m.Reachable(out,target,2.6f,&water));
            CHECK(std::hypot(out[0]-pos[0],out[1]-pos[1])>4.f);
        }
    }
    // hullRepeat run-01. Real Shore mesh, simplified physical corridor:
    // side obstacles absent from the mesh and a closed end toward the goal.
    {
        const float origin[]={2087.73f,1895.19f,98.07f}, target[]={1968.99f,1535.72f,100.57f};
        const auto water=WaterQueryBounds(99.52f-origin[2]);
        const auto open=[](const float* q) { return q[0]>2087.68f && q[0]<2097.95f && q[1]>1893.f; };
        BotTravelTasks tasks;
        int probes=0;
        auto passage=[&](const float* q) { ++probes; return open(q); };
        for (int i=0;i<10;++i) tasks.Swim(m,float(i),origin,target,water,passage);
        CHECK(probes==0);
        const auto leg=tasks.Swim(m,10.f,origin,target,water,passage);
        CHECK(leg.attempted && leg.found && leg.point && open(leg.point));
        // A free sideways leg still turns back into the wall. Clear its end.
        if (leg.point) CHECK(leg.point[1] > origin[1]+4.f);
        CHECK(probes>0 && probes<=9);
        if (leg.point) CHECK(m.RayClear(origin,leg.point,&water) && m.Reachable(leg.point,target,2.6f,&water));
        const int before=probes;
        for (int i=11;i<20;++i) tasks.Swim(m,float(i),origin,target,water,passage);
        CHECK(probes==before);
        const auto blocked=tasks.Swim(m,20.f,origin,target,water,[&](const float*) { ++probes; return false; });
        CHECK(blocked.attempted && !blocked.found && !blocked.point && probes>before && probes-before<=15);
    }
    // Shore 4a896ab7, actor 130963. Repeated successful paths while oscillating.
    SwimProgress progress;
    for (int i=0;i<10;++i) CHECK(!progress.Probe(float(i),2087.75f,1894.f+i%2));
    CHECK(progress.Probe(10.f,2087.75f,1894.f));
    const float start[3]={2087.715f,1894.239f,97.997f}, goal[3]={1794.54f,1690.64f,101.47f};
    const auto bounds=WaterQueryBounds(1.403f);
    CHECK(m.SwimDetour(start,goal,bounds,progress.reverse,progress.waypoint));
    BotTravelTasks swimTasks;
    for(int i=0;i<10;++i) CHECK(!swimTasks.Swim(m,float(i),start,goal,bounds).point);
    const auto via=swimTasks.Swim(m,10.f,start,goal,bounds).point;
    CHECK(via);
    const float vx=via ? via[0] : 0.f, vy=via ? via[1] : 0.f;
    CHECK(swimTasks.IsSwimStep(10.f,vx,vy));
    CHECK(!swimTasks.IsSwimStep(10.f,goal[0],goal[1]));
    CHECK(!swimTasks.IsSwimStep(10.1f,vx,vy));
    swimTasks.CancelSwim();
    CHECK(!swimTasks.IsSwimStep(10.f,vx,vy));
    CHECK(!swimTasks.Swim(m,10.1f,start,goal,bounds).point);
    CHECK(m.RayClear(start,progress.waypoint,&bounds));
    CHECK(!m.SwimDetour(start,start,bounds,false,progress.waypoint));
    progress.until=16.f;
    CHECK(progress.Following(11.f,start[0],start[1]));
    CHECK(!progress.Following(16.f,start[0],start[1]));
    for(int i=20;i<45;++i) CHECK(!progress.Probe(float(i),float(i),0.f));
	// the bot in the water pocket under the lower deck (07.11: 130993 at (2118.7,1882.6,88.4), swim=1)
	const float pit[3] = {2118.7f, 1882.6f, 88.4f};
	CHECK(!m.SwimDetour(pit,goal,bounds,false,progress.waypoint));
	CHECK(m.SolidAbove(pit));                                     // floor 90.16 / deck 99.76 above
	float w[3] = {0, 0, 0};
	CHECK(m.NearestOpenWater(pit, 40.f, w));
	const float d = std::hypot(w[0] - pit[0], w[1] - pit[1]);
	std::printf("pit -> open water (%.1f,%.1f,%.2f) %.1f m\n", w[0], w[1], w[2], d);
	CHECK(d > 10.f && d < 25.f);                                  // the hull side, not under the hull
	CHECK(std::fabs(w[2] - 99.5f) < 0.2f);                        // the sea surface
	CHECK(!m.SolidAbove(w));                                       // open sky over the target
	CHECK(!(w[0] > 2103.f && w[0] < 2138.f && w[1] > 1877.f && w[1] < 1892.f));   // outside the hull box
	// Codex 59c1391 fact: start (2116.75,1882.61,87.60) -> detour_reason=start_off_mesh. The bounded water start box
	// reaches at most 2.8 m up (WaterQueryBounds) and the lowest polygon over that point is the deck at 93.4: no start
	// polygon, whatever the native water plane is. This is why the path never starts there.
	{
		const float start[3] = {2116.75f, 1882.61f, 87.60f};
		for (float lift : {1.5f, 6.f, 11.9f})
		{
			const NavQueryBounds b = WaterQueryBounds(lift);
			CHECK(b.up <= 2.8f);
			std::vector<float> xyz; std::vector<NavPathLink> links; const char* why = "";
			CHECK(!m.FindPathLinks(start, w, xyz, links, &why, &b));
			std::printf("start lift %.1f -> %s\n", lift, why);
			CHECK(std::string(why) == "start_off_mesh");
		}
		CHECK(m.SolidAbove(start));
	}
	// Codex #41 re-review 1bae48b5: both real swim-outs timed out deep under open sky - owner (2118.8,1898.0,78.7),
	// server B (2118.6,1898.1,78.1), surface 99.5. There nothing is overhead (SubSwimVertical asks the native ascent),
	// the deep start does not reach the open-water target, and a start near the surface over the same point does: that
	// reach is the physical success of the swim-out, so only the ascent can end it.
	{
		const float deep[2][3] = {{2118.8f, 1898.0f, 78.7f}, {2118.6f, 1898.1f, 78.1f}};
		for (const auto& d : deep)
		{
			CHECK(!m.SolidAbove(d));
			CHECK(SubSwimVertical(m.SolidAbove(d), 99.5f, d[2]) == 1);
			const NavQueryBounds low = WaterQueryBounds(99.5f - d[2]);
			const bool deepReach = m.Reachable(d, w, 2.6f, &low);
			const float top[3] = {d[0], d[1], 98.2f};
			const NavQueryBounds near = WaterQueryBounds(99.5f - top[2]);
			const bool topReach = m.Reachable(top, w, 2.6f, &near);
			std::printf("deep (%.1f,%.1f,%.1f) reach=%d, surface 98.2 reach=%d\n", d[0], d[1], d[2], deepReach ? 1 : 0, topReach ? 1 : 0);
			CHECK(!deepReach);
			CHECK(topReach);
			CHECK(SubSwimVertical(m.SolidAbove(top), 99.5f, top[2]) == 0);   // released 1.3 m under the surface
		}
		CHECK(SubSwimVertical(m.SolidAbove(pit), 99.5f, pit[2]) == -1);       // under the deck: descend
	}
	// out in the open sea: nothing overhead
	const float sea[3] = {2118.6f, 1898.3f, 98.5f};
	CHECK(!m.SolidAbove(sea));
	// no open water far inland within a short radius
	const float land[3] = {1961.0f, 1387.6f, 110.3f};
	float w2[3];
	CHECK(!m.NearestOpenWater(land, 10.f, w2));
	std::printf(failures ? "BotSubSwimTests FAIL %d\n" : "BotSubSwimTests PASS\n", failures);
	return failures ? 1 : 0;
}
