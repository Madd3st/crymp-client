"""Exercise the look direction during direct boarding and temporary swim legs."""
from pathlib import Path
import subprocess

root = Path(__file__).resolve().parents[1]
bots = root / "Code/CryGame/Bots"


def fragment(file, start, end):
    text = (bots / file).read_text(encoding="utf-8-sig")
    i = text.index(start)
    return text[i:text.index(end, i)]


# The ship, raycast, cached corner and Steer are fixture inputs. Use the actual
# decision, intent write, route selection and look policy with a clear eye ray.
decision = fragment("BotBrainPowerStruggle.cpp", "const Vec3 board(b[0]", "TravelGait((p-pos).GetLength())")
route = fragment("BotBrainControl.cpp", "LookVec pts[8]", "if (n==0")
write = fragment("BotIntent.h", "void MoveTo(", "void AimAt(")
match = fragment("BotTravelTasks.h", "bool IsSwimStep(", "void CancelShore()")
source = r"""
#include "CryGame/Bots/BotLookPolicy.h"
#include "CryGame/Bots/BotSwimProgress.h"
#include <vector>
#include <cstdio>
using namespace WarsBots;
struct Vec3 {
    float x,y,z;
    Vec3(float x=0,float y=0,float z=0):x(x),y(y),z(z){}
};
struct Intent {
    bool move=false,swimToBoard=false,queueAlign=false;
    Vec3 destination,aim;
    const char* psAction=nullptr;
    @WRITE@
};
#define WBI_MOVETO(...) m_intent.MoveTo(__VA_ARGS__)

float yaw(bool boat,bool swimming,bool overrideStep,int detour=0) {
    // boardC0 #4, MOVE DECISION 9884 and LOOK TRACE 9953.
    std::vector<Vec3> m_path={{2045.074f,1873.466f,98.188f}};
    size_t m_pathIndex=0;
    const Vec3 feet=detour?Vec3(2095.20f,1894.409f,98.075f):Vec3(2047.589f,1875.102f,98.096f);
    const Vec3 pos=feet,p(2081.84f,1871.61f,99.51f);
    const float b[]={p.x,p.y,p.z};
    struct { bool swimming; } m_blackboard{swimming};
    struct { struct { bool boat; } plan; } m_ride{{boat}};
    auto Steer=[&](Vec3,Vec3){return m_path[0];};
    Intent m_intent;
    @DECISION@
    struct Travel { SwimProgress swim; @MATCH@ } m_travel;
    const float m_now=117.09f;
    if (detour) {
        // deckBrake run-03 #2. The previous path remains cached while
        // the escape leg (line 13543) runs in the opposite direction.
        m_path[0]={2072.907f,1894.400f,99.511f};
        auto& s=m_travel.swim;
        s.waypoint[0]=2102.32f; s.waypoint[1]=1894.40f; s.waypoint[2]=99.51f;
        s.BeginLeg(111.94f,2087.8f,1894.8f,true);
        s.last=detour==2 ? m_now-.1f : m_now;
        if (detour==3) s.until=m_now;
        m_intent.MoveTo({s.waypoint[0],s.waypoint[1],s.waypoint[2]},p);
    }
    if (overrideStep) m_intent.MoveTo(m_path[0],p);
    @ROUTE@
    unsigned rays=0;
    LookInput in;
    in.eye={feet.x,feet.y,feet.z+1.6f};
    in.hasCorner=in.pathActive=true;
    in.corner=ClearPathLookAhead({feet.x,feet.y,feet.z},pts,n,rays,[](const LookVec&){return true;});
    return BotLookPolicy().Update(in).yaw;
}

int main() {
    float a=yaw(true,true,false),b=yaw(true,false,false),c=yaw(false,true,false),d=yaw(true,true,true);
    printf("direct boat %.2f land %.2f car %.2f override %.2f\n",a,b,c,d);
    float leg=yaw(false,true,false,1), stale=yaw(false,true,false,2), ended=yaw(false,true,false,3);
    printf("swim leg %.2f stale %.2f ended %.2f\n",leg,stale,ended);
    return !(a>93 && a<98 && b<-120 && c<-120 && d<-120 && leg>89 && leg<91 &&
             stale<-89 && ended<-89 && yaw(false,true,true,1)<-89 && yaw(false,false,false,1)<-89);
}
"""
out = root / "units/boarding-look"
out.mkdir(parents=True, exist_ok=True)
unit = out / "boarding.cpp"
unit.write_text(source.replace("@WRITE@", write).replace("@DECISION@", decision).replace("@ROUTE@", route).replace("@MATCH@", match),
                encoding="utf-8")
subprocess.run(["cl", "/nologo", "/std:c++17", "/EHsc", "/I", str(root / "Code"), unit.name],
               cwd=out, check=True)
subprocess.run([str(out / "boarding.exe")], cwd=out, check=True)
