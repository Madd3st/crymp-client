"""Exercise native occupancy, the two real queue gates and attached control together."""
from pathlib import Path
from test_bot_sub_exit_queue_caller import MAIN, build

SCENARIO = MAIN[:MAIN.index('int main()')] + r'''
#include <cassert>
int main() {
    const NavPathLink link{0,NavLinkLadder,{0,0,10},{1,0,20},42};
    BotBrain bots[5];
    CPlayer players[5];
    auto& cfg = BotConfig::Get();
    cfg.subExit = 1;
    for (int i=0; i<5; ++i) {
        Reg(i+1,i+1,bots[i],players[i],Vec3(-.2f-1.5f*i,0,10),link);
        auto& p=players[i];
        p.st.ladderBottom={0,0,10}; p.st.ladderTop={0,0,20}; p.st.ladderOrientation={-1,0,0};
        p.ladderUsable=true;
        g_game.players.push_back(&p);
    }
    auto gate=[&](int i) {
        auto& b=bots[i]; b.m_intent.move=true; b.m_now+=.12f;
        b.ApplyLadderExecutor(players[i]);
        return b.m_ladder.Active();
    };
    auto tick=[&](int i) {
        bots[i].m_now+=.12f;
        bots[i].UpdateLadder(players[i],.12f);
    };
    auto attach=[&](int i) {
        players[i].e.p=bots[i].m_blackboard.position=Vec3(0,0,10);
        tick(i); tick(i); tick(i);
        assert(players[i].grabs==1 && bots[i].m_ladder.Phase()==LadderPhase::Climb);
    };
    assert(gate(0)); attach(0);
    auto& leader=players[0];
    leader.st.velocity.z=.9f;
    leader.e.p.z=14;
    assert(!gate(1)); // flag off, exclusive even after four metres
    cfg.ladderFollow=1;
    assert(LadderSpacing()>=2.5f && LadderSpacing()<=3.f);
    leader.e.p.z=10+LadderSpacing()-.01f;
    for (int i=1;i<5;++i) {
        assert(!gate(i));
        assert(bots[i].m_subQueueSlot==i);
    }
    leader.e.p.z+=.02f; leader.st.velocity.z=0;
    assert(!gate(1));
    leader.st.velocity.z=.9f;
    assert(!gate(4) && !gate(3) && !gate(2) && gate(1));
    assert(!gate(2)); // approach/grab still reserves the gate
    attach(1);
    auto& b=bots[1]; auto& p=players[1];
    const int moves=b.m_locomotion.ladderExecutes;
    p.e.p.z=10.2f; tick(1);
    assert(b.m_ladder.Waiting() && b.m_locomotion.ladderExecutes==moves);
    leader.e.p.z=15; leader.st.velocity.z=0; tick(1);
    assert(b.m_ladder.Waiting() && b.m_locomotion.stops>=2);
    b.m_now+=25; tick(1);
    assert(b.m_ladder.Active() && !b.cancelCount);
    leader.st.velocity.z=.9f; tick(1);
    assert(!b.m_ladder.Waiting() && b.m_locomotion.ladderExecutes==moves+1);
    leader.st.isExitingLadder=true; tick(1); assert(b.m_ladder.Waiting());
    leader.st.velocity.z=1.6f; tick(1); assert(!b.m_ladder.Waiting());
    leader.st.velocity.z=0; tick(1); assert(b.m_ladder.Waiting());
    leader.health=0; tick(1);
    assert(!b.m_ladder.Waiting() && b.m_ladder.Active() && p.leaves==0);
    // A real player outside the bot registry is still an occupant.
    CPlayer human; human.id=21; human.st=p.st; human.e.p={0,0,14};
    g_game.players.push_back(&human);
    tick(1); assert(b.m_ladder.Waiting() && b.m_ladder.Leader()==21);
    human.st.isOnLadder=false; tick(1);
    assert(!b.m_ladder.Active() && b.lastCancelReason=="leader_lost" && !b.lastCancelBan);
    assert(p.leaves==1 && !p.st.isOnLadder.Value() && !b.m_ladder.Leader());
    // Downward movement or cancellation before grab cannot consume a failure/ban.
    g_game.mgr.m_bots.clear();
    human.st.isOnLadder=true; human.st.velocity.z=-.8f;
    players[2].e.p=bots[2].m_blackboard.position=Vec3(0,0,10);
    assert(!gate(2));
    human.st.velocity.z=.8f; assert(gate(2));
    human.st.velocity.z=0; tick(2);
    assert(bots[2].m_ladder.Waiting() && players[2].grabs==0);
    human.e.p.z=12; tick(2);
    assert(!bots[2].m_ladder.Active() && players[2].grabs==0 && !bots[2].lastCancelBan);
    human.st.velocity.z=.8f; human.e.p.z=14;
    players[3].e.p=bots[3].m_blackboard.position=Vec3(0,0,10);
    assert(gate(3)); attach(3);
    cfg.ladderFollow=0; human.st.velocity.z=-.8f; tick(3);
    assert(players[3].leaves==1 && !bots[3].lastCancelBan && g_mesh.bans==0);
    cfg.ladderFollow=1; human.st.velocity.z=.8f;
    players[4].e.p=bots[4].m_blackboard.position=Vec3(0,0,10);
    assert(gate(4)); attach(4);
    human.st.velocity.z=0; tick(4);
    bots[4].m_now+=51; tick(4);
    assert(players[4].leaves==1 && bots[4].lastCancelReason=="traffic_timeout" && g_mesh.bans==0);
    std::puts("Ladder follow caller PASS");
}
'''

if __name__ == '__main__':
    root = Path(__file__).resolve().parents[1]
    raise SystemExit(build(root, root / 'units/ladder-follow', SCENARIO))
