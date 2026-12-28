"""Run TryRide's step choice and ApplyLookPolicy's path selection without an engine."""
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
source = r"""
#include "CryGame/Bots/BotLookPolicy.h"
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

float yaw(bool boat,bool swimming,bool overrideStep) {
    // boardC0 #4, MOVE DECISION 9884 and LOOK TRACE 9953.
    std::vector<Vec3> m_path={{2045.074f,1873.466f,98.188f}};
    size_t m_pathIndex=0;
    const Vec3 feet(2047.589f,1875.102f,98.096f),pos=feet,p(2081.84f,1871.61f,99.51f);
    const float b[]={p.x,p.y,p.z};
    struct { bool swimming; } m_blackboard{swimming};
    struct { struct { bool boat; } plan; } m_ride{{boat}};
    auto Steer=[&](Vec3,Vec3){return m_path[0];};
    Intent m_intent;
    @DECISION@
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
    return !(a>93 && a<98 && b<-120 && c<-120 && d<-120);
}
"""
out = root / "units/boarding-look"
out.mkdir(parents=True, exist_ok=True)
unit = out / "boarding.cpp"
unit.write_text(source.replace("@WRITE@", write).replace("@DECISION@", decision).replace("@ROUTE@", route),
                encoding="utf-8")
subprocess.run(["cl", "/nologo", "/std:c++17", "/EHsc", "/I", str(root / "Code"), unit.name],
               cwd=out, check=True)
subprocess.run([str(out / "boarding.exe")], cwd=out, check=True)
