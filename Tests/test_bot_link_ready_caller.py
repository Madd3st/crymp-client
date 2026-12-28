"""Use the actual route, link, and suit callers with a fake actor and mesh boundary."""
from pathlib import Path
import subprocess
from test_bot_shore_ladder_queue_caller import method

ROOT = Path(__file__).resolve().parents[1]
BOTS = ROOT / 'Code/CryGame/Bots'

CPP = r'''
#include "CryGame/Bots/BotJumpLink.h"
#include "CryGame/Bots/BotLadderBan.h"
#include <algorithm>
#include <vector>
#include <cstdio>
#include <cassert>
using namespace WarsBots;
using std::max;
#define WB_LOG(...) ((void)0)
#define WBI(field,value) (m_intent.field=(value))
float fabs_tpl(float v) { return std::fabs(v); }
struct Vec3 {
    float x=0,y=0,z=0;
    Vec3()=default;
    Vec3(float a,float b,float c):x(a),y(b),z(c) {}
    Vec3 operator-(Vec3 o) const { return {x-o.x,y-o.y,z-o.z}; }
    float GetLengthSquared2D() const { return x*x+y*y; }
    float GetLengthSquared() const { return GetLengthSquared2D()+z*z; }
    float GetLength2D() const { return std::sqrt(GetLengthSquared2D()); }
    float GetLength() const { return std::sqrt(GetLengthSquared()); }
};
enum ENanoMode { NANOMODE_SPEED, NANOMODE_STRENGTH, NANOMODE_CLOAK, NANOMODE_DEFENSE };
struct CNanoSuit {
    ENanoMode mode=NANOMODE_DEFENSE;
    bool IsActive() {return true;}
    bool IsModeActive(ENanoMode) {return true;}
    ENanoMode GetMode() {return mode;}
    bool SetMode(ENanoMode m) {mode=m;return true;}
};
struct CPlayer {
    CNanoSuit suit;
    CNanoSuit* GetNanoSuit() {return &suit;}
};
bool BotPaceEnabled() {return true;}
struct BotBlackboard {
    int health=100;
    bool grounded=true, suitActive=true, canMove=true, waterMovement=false, visible=false;
    float energy=160, nextSuitChange=0, damagedUntil=0;
    Vec3 position{-4,0,0}, velocity{5,0,0};
    ENanoMode mode=NANOMODE_DEFENSE;
};
struct BotSuit {
    float m_nextLog=0;
    bool Apply(CPlayer&,ENanoMode,BotBlackboard&,float,bool=false,bool=false);
};
@SUIT@
enum class BotJump {None, Normal, Strength};
enum class BotCombatIntent {None, Aim, Fire};
enum class BotGait {Walk, Run, Sprint};
enum class UnstickStep {None};
struct Intent {
    bool move=true, meshPath=true, strafe=false, queueAlign=false, unstickStrength=false, linkJump=false;
    float arrive=.8f;
    Vec3 destination{-2,0,0};
    BotCombatIntent combat=BotCombatIntent::None;
    BotJump jump=BotJump::None;
    BotGait gait=BotGait::Sprint;
    ENanoMode suitMode=NANOMODE_SPEED;
};
struct BotConfig {
    int linkReady=0,jumpLinks=1,ladderBan=0;
    static BotConfig& Get() {static BotConfig c; return c;}
};
enum {NavLinkDrop,NavLinkJump,NavLinkStrength,NavLinkLadder};
struct NavPathLink {int corner,kind; float a[3],b[3]; unsigned long long ref;};
struct NavMeshCore {
    bool clear=true;
    bool Project(const float* p,float* q,float,float,float) {std::copy(p,p+3,q);return true;}
    bool RayClear(const float*,const float*) {return clear;}
    void BanLink(unsigned long long) {assert(false);}
    bool NoteLinkFailure(unsigned long long) {assert(false);return false;}
} mesh;
NavMeshCore* CurrentNavMesh(){return &mesh;}
struct BotBrain {
    BotBlackboard m_blackboard;
    Intent m_intent;
    BotJumpLink m_link;
    NavPathLink m_linkNow{};
    std::vector<Vec3> m_path{{-2,0,0},{0,0,0},{4,0,3}};
    std::vector<NavPathLink> m_pathLinks{{1,NavLinkStrength,{0,0,0},{4,0,3},77}};
    size_t m_pathIndex=0, m_cornerFor=0;
    bool m_meshPathActive=true,m_speedTravel=true;
    float m_now=10,m_escapeUntil=0,m_withdrawUntil=0,m_testModeUntil=0;
    float m_linkPrepSince=0,m_linkPrepLast=0,m_nextRepath=0,m_minRepath=0,m_jumpAvoidUntil=0;
    unsigned long long m_linkPrepRef=0,m_jumpAvoidRef=0;
    struct Idle {
        bool Active() const {return false;}
        int Level() const {return 0;}
        bool Visible() const {return false;}
        bool DamageMemory(float) const {return false;}
        UnstickStep Step() const {return UnstickStep::None;}
    } m_trap,m_trapResort,m_unstickSteps,m_ladder,m_combat;
    LadderBanDecision SharedLinkFailure(NavMeshCore&,unsigned long long) {assert(false);return {};}
    const NavPathLink* LinkAtCorner(size_t corner) const {
        for (const auto& l:m_pathLinks) if (size_t(l.corner)==corner) return &l;
        return nullptr;
    }
    void PrepareLinkSuit();
    void ApplyLinkExecutor(CPlayer&);
};
@PREP@
@LINK@
int main() {
    BotBrain b; BotSuit suit; CPlayer actor;
    auto& bb=b.m_blackboard;
    auto& i=b.m_intent;
    b.PrepareLinkSuit();
    assert(!b.m_linkPrepRef && i.suitMode==NANOMODE_SPEED);
    auto& cfg=BotConfig::Get(); cfg.linkReady=1;
    b.m_path[0]=i.destination={-3,15,0}; b.PrepareLinkSuit();
    assert(!b.m_linkPrepRef && i.suitMode==NANOMODE_SPEED); // close by XY, far along route
    b.m_path[0]=i.destination={-2,0,0};
    b.m_pathLinks.insert(b.m_pathLinks.begin(),{0,NavLinkLadder,{},{},12});
    b.PrepareLinkSuit(); assert(!b.m_linkPrepRef); b.m_pathLinks.erase(b.m_pathLinks.begin());
    bb.nextSuitChange=10.4f;
    b.PrepareLinkSuit();
    assert(b.m_linkPrepRef==77 && i.suitMode==NANOMODE_DEFENSE);
    assert(!suit.Apply(actor,NANOMODE_STRENGTH,bb,b.m_now));
    b.m_now=10.41f; i=Intent{}; b.PrepareLinkSuit();
    assert(i.suitMode==NANOMODE_STRENGTH && suit.Apply(actor,i.suitMode,bb,b.m_now));
    for (int reason=0;reason<7;++reason) {
        auto test=b; auto p=actor;
        auto& intent=test.m_intent; intent=Intent{};
        switch(reason) {
        case 0: intent.combat=BotCombatIntent::Fire; break;
        case 1: test.m_blackboard.damagedUntil=13; break;
        case 2: test.m_pathLinks.clear(); break;
        case 3: test.m_pathLinks[0].ref++; break;
        case 4: test.m_blackboard.energy=89; break;
        case 5: intent.strafe=true; break;
        case 6: test.m_meshPathActive=false; break;
        }
        test.PrepareLinkSuit();
        assert(!test.m_linkPrepRef && intent.suitMode==NANOMODE_DEFENSE);
        assert(suit.Apply(p,intent.suitMode,test.m_blackboard,test.m_now));
        assert(p.suit.mode==NANOMODE_DEFENSE);
    }
    BotBrain low; low.m_blackboard.energy=89; low.PrepareLinkSuit();
    assert(!low.m_linkPrepRef && low.m_intent.suitMode!=NANOMODE_STRENGTH);
    auto stalled=b; stalled.m_now+=2.5f; stalled.m_intent=Intent{}; stalled.PrepareLinkSuit();
    assert(stalled.m_intent.suitMode==NANOMODE_DEFENSE);
    stalled.m_intent=Intent{}; stalled.m_now+=.12f; stalled.PrepareLinkSuit();
    assert(stalled.m_intent.suitMode==NANOMODE_SPEED);
    auto dodge=b; dodge.m_intent.jump=BotJump::Strength; dodge.PrepareLinkSuit();
    assert(!dodge.m_linkPrepRef && dodge.m_intent.suitMode==NANOMODE_STRENGTH);
    auto disabled=b; cfg.linkReady=0; disabled.PrepareLinkSuit();
    assert(!disabled.m_linkPrepRef && disabled.m_intent.suitMode==NANOMODE_DEFENSE);
    cfg.linkReady=1;
    b.m_pathIndex=1; bb.position={-.4f,0,0};
    auto reverse=b, side=b;
    b.ApplyLinkExecutor(actor); b.PrepareLinkSuit();
    assert(!b.m_linkPrepRef && i.linkJump && i.jump==BotJump::Strength && b.m_link.Phase()==LinkPhase::Act);
    reverse.m_blackboard.velocity={-5,0,0};
    reverse.ApplyLinkExecutor(actor);
    assert(reverse.m_link.Phase()==LinkPhase::RunUp && !reverse.m_intent.linkJump);
    assert(reverse.m_intent.arrive<.7f && reverse.m_intent.destination.x< -2.f);
    side.m_blackboard.position={0,-1.7f,0}; side.m_blackboard.velocity={0,5,0};
    mesh.clear=false; side.ApplyLinkExecutor(actor);
    assert(side.m_link.Phase()==LinkPhase::Approach);
    mesh.clear=true; side.ApplyLinkExecutor(actor);
    assert(side.m_link.Phase()==LinkPhase::RunUp && !side.m_intent.linkJump);
    side.m_blackboard.velocity={-4,2,0}; side.ApplyLinkExecutor(actor);
    assert(side.m_intent.gait==BotGait::Sprint);
    side.m_blackboard.position={-1,0,0}; side.ApplyLinkExecutor(actor);
    assert(side.m_intent.gait==BotGait::Run);
    side.m_blackboard.position={-2,0,0}; side.ApplyLinkExecutor(actor);
    assert(side.m_link.Phase()==LinkPhase::Act && !side.m_intent.linkJump);
    side.m_blackboard.position={-.5f,0,0}; side.m_blackboard.velocity={5,0,0};
    side.ApplyLinkExecutor(actor); assert(side.m_intent.linkJump);
    std::puts("Strength link ready caller PASS");
}
'''

if __name__ == '__main__':
    traversal = (BOTS / 'BotBrainTraversal.cpp').read_text(encoding='utf-8-sig')
    control = (BOTS / 'BotBrainControl.cpp').read_text(encoding='utf-8-sig')
    suit = (BOTS / 'BotSuit.cpp').read_text(encoding='utf-8-sig')
    assert control.index('ApplySuitPolicy(actor)') < control.index('PrepareLinkSuit()') < control.index('m_suit.Apply(')
    src = CPP.replace('@SUIT@', method(suit, 'bool BotSuit::Apply('))
    src = src.replace('@PREP@', method(traversal, 'void BotBrain::PrepareLinkSuit('))
    src = src.replace('@LINK@', method(traversal, 'void BotBrain::ApplyLinkExecutor('))
    out = ROOT / 'units/link-ready'
    out.mkdir(parents=True, exist_ok=True)
    (out / 'caller.cpp').write_text(src, encoding='utf-8')
    subprocess.run(['cl', '/nologo', '/std:c++17', '/EHsc', '/I', str(ROOT / 'Code'),
                    'caller.cpp', '/Fe:caller.exe'], check=True, cwd=out)
    subprocess.run([str(out / 'caller.exe')], check=True, cwd=out)
