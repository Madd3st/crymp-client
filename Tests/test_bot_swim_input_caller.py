"""Replay the native controller cutoff and swimming input conversion without the engine."""
from pathlib import Path
import subprocess

root = Path(__file__).resolve().parents[1]
player = root / "Code/CryGame/Actors/Player"


def fragment(file, start, end):
    text = (player / file).read_text(encoding="utf-8-sig")
    i = text.index(start)
    return text[i:text.index(end, i)]


controller = fragment("PlayerMovementController.cpp", "float stanceSpeed = m_pPlayer->GetStanceMaxSpeed",
                      "NETINPUT_TRACE(m_pPlayer->GetEntityId(), desiredSpeed);")
swim = fragment("PlayerMovement.cpp", "Vec3 swimInput =", "// AI can set a custom sprint")
source = r"""
#include <cassert>
#include <cstdio>
enum { STANCE_STAND, STANCE_RELAXED, STANCE_SWIM, ACTION_MOVE=4, ACTION_JUMP=8, ACTION_CROUCH=16 };
struct Vec3 { float x=0,y=0,z=0; };
struct Rotation {
    float c=1,s=0;
    Rotation GetInverted() const { return {c,-s}; }
    Vec3 operator*(Vec3 a) const { return {c*a.x-s*a.y,s*a.x+c*a.y,a.z}; }
};
struct Actor {
    bool bot=true, water=true, owned=true;
    int current=STANCE_RELAXED;
    float scale=1;
    Rotation rot;
    bool IsWarsBotActor() const { return bot; }
    bool ShouldSwim() const { return water; }
    int GetStance() const { return current; }
    float GetStanceMaxSpeed(int s) const { return scale*(s==STANCE_SWIM?2.5f:s==STANCE_RELAXED?.001f:4.f); }
    Actor* GetEntity() { return this; }
    Rotation GetWorldRotation() const { return rot; }
} m_player, *m_pPlayer=&m_player;
struct State {
    int stance=STANCE_SWIM;
    bool HasStance() const { return stance>=0; }
    int GetStance() const { return stance; }
} m_state;
namespace WarsBots {
    struct BotConfig {
        int subExit=1,physicsDiagnostics=0,qaMotion=0;
        static BotConfig& Get(){ static BotConfig cfg; return cfg; }
    };
    bool BotWaterAllowedFor(const Actor& a) { return a.owned; }
}
#define WB_LOG(...) ((void)0)
float speed() {
    @CONTROLLER@
    return stanceSpeed;
}
Vec3 input(Vec3 local,int m_actions=ACTION_MOVE) {
    struct { Vec3 desiredVelocity; } m_movement{local};
    struct Cvars { float pl_swimSideSpeedMul=.75f,pl_swimBackSpeedMul=.5f; } cfg,*g_pGameCVars=&cfg;
    Rotation m_viewQuat{0,1}; // actor faces north, view faces west
    Vec3 desiredLocalNormalizedVelocity;
    @SWIM@
    return m_viewQuat*desiredLocalNormalizedVelocity;
}
int main() {
    auto& gate=WarsBots::BotConfig::Get().subExit;
    Vec3 north{0,1,0};
    printf("relaxed cap %.3f world %.2f %.2f\n",speed(),input(north).x,input(north).y);
#ifdef WARSBOTS_EXPERIMENTAL_SPAWNER
    assert(speed()==2.5f && input(north).x==0 && input(north).y==.75f);
    assert(input({1,0,0}).x==.5f && input({}).y==0);
    assert(input(north,ACTION_MOVE|ACTION_CROUCH).x==-1);
    m_player.rot={0,1}; assert(input(north).x==-1); m_player.rot={};
    m_player.scale=0; assert(speed()==0); m_player.scale=1;
    m_state.stance=-1; assert(speed()==.001f);
    m_state.stance=STANCE_STAND; assert(speed()==.001f); m_state.stance=STANCE_SWIM;
    m_player.current=STANCE_STAND; assert(speed()==4); m_player.current=STANCE_RELAXED;
    m_player.water=false; assert(speed()==.001f); m_player.water=true;
    m_player.owned=false; assert(speed()==.001f && input(north).x==-1); m_player.owned=true;
    m_player.bot=false; assert(speed()==.001f && input(north).x==-1); m_player.bot=true;
    gate=0;
#endif
    assert(speed()==.001f && input(north).x==-1);
}
"""
out = root / "units/swim-input"
out.mkdir(parents=True, exist_ok=True)
(out / "input.cpp").write_text(source.replace("@CONTROLLER@", controller).replace("@SWIM@", swim),
                              encoding="utf-8")
for flags in ([], ["/DWARSBOTS_EXPERIMENTAL_SPAWNER"]):
    subprocess.run(["cl", "/nologo", "/std:c++17", "/EHsc", *flags, "input.cpp"], cwd=out, check=True)
    subprocess.run([str(out / "input.exe")], cwd=out, check=True)
