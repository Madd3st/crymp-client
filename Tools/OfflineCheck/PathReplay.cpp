// Replay start/goal samples on the recorded mesh. Live traffic, memory, water bounds
// and per-actor bans cannot be reconstructed from old fallback logs.
#include "CryGame/Bots/BotNavMeshCore.h"
#include <chrono>
#include <fstream>
#include <iostream>
#include <sstream>
using namespace WarsBots;
int main(int argc, char** argv) {
    if (argc!=4) return 2;
    NavMeshCore mesh;
    std::ifstream links(argv[2]), samples(argv[3]);
    std::ostringstream text;
    text << links.rdbuf();
    if (!mesh.LoadFile(argv[1]) || !links || !samples || !mesh.LoadLinkKinds(text.str().c_str())) return 3;
    mesh.SetLinkMask(NavLinkFlag(NavLinkDrop)|NavLinkFlag(NavLinkJump)|NavLinkFlag(NavLinkStrength)|NavLinkFlag(NavLinkLadder));
    TroddenMap traffic;
    float a[3], b[3], t;
    unsigned bot;
    while(samples >> t >> bot >> a[0] >> a[1] >> a[2] >> b[0] >> b[1] >> b[2]) {
        if (!bot) {
            if(auto ref=mesh.PolyAt(a)) traffic.Pass(ref,t);
            continue;
        }
        for(int mode=0;mode<3;++mode) {
            NavCostContext cost;
            if (mode==2) {cost.trodden=&traffic; cost.now=t;}
            cost.botSeed=bot*2654435761u;
            mesh.SetCostContext(mode?&cost:nullptr);
            std::vector<float> xyz;
            std::vector<NavPathLink> path;
            const char* reason="none";
            int nodes=0;
            auto start=std::chrono::steady_clock::now();
            bool ok=mesh.FindPathLinks(a,b,xyz,path,&reason,nullptr,&nodes);
            auto ms=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();
            mesh.SetCostContext(nullptr);
            std::cout << t << ' ' << bot << ' ' << mode << ' ' << (ok?"ok":reason) << ' ' << nodes << ' ' << ms << '\n';
        }
    }
    return samples.eof()?0:4;
}
