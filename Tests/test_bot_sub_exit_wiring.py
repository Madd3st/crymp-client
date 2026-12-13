"""SPEC-006a wiring guard (engine-free source checks): the ladder queue and the no-penalty rule run only under
wb_bot_sub_exit 1, the memory filter only reads (no file rewrite), the queue mutes the SPEC-004 sensor and never moves
the bot by SetPos/impulse. BotLadderTests.cpp covers the helpers. Not a game test.
"""
from brain_sources import brain_source
from pathlib import Path
import re

root = Path(__file__).resolve().parents[1]
rd = lambda p: (root / p).read_text(encoding='utf-8-sig')
cfg_h, cfg_c, brain, nav, core = (rd('Code/CryGame/Bots/BotConfig.h'), rd('Code/CryGame/Bots/BotConfig.cpp'),
    brain_source(rd), rd('Code/CryGame/Bots/BotNavMesh.cpp'), rd('Code/CryGame/Bots/BotNavMeshCore.cpp'))
mgr = rd('Code/CryGame/Bots/BotManager.cpp')
loco, player, intent_h = rd('Code/CryGame/Bots/BotLocomotion.cpp'), rd('Code/CryGame/Actors/Player/Player.cpp'), rd('Code/CryGame/Bots/BotIntent.h')
checks = []
def check(name, ok): checks.append((name, bool(ok)))
def body(src, sig):
    s = src[src.index(sig):]; return s[:s.index('\n}\n') if '\n}\n' in s else len(s)]

check('flag default OFF', 'int subExit=0;' in cfg_h)
check('cvar wb_bot_sub_exit bound', '{"wb_bot_sub_exit",&BotConfig::subExit,' in cfg_c)
ex = body(brain, 'bool BotBrain::ApplyLadderExecutor(')
check('queue only under the flag, before the 2 m gate',
      ex.find('BotConfig::Get().subExit==1 && UpdateLadderQueue(') >= 0 and ex.find('UpdateLadderQueue(') < ex.find('if (dist2>4.0f'))
q = body(brain, 'bool BotBrain::UpdateLadderQueue(')
check('queue only for slow ladders', 'SlowLadderLink(true,l.a,l.b)' in q)
check('queue mutes the SPEC-004 sensor', 'm_unstickSensor.Reset();' in q)
check('queue timeout replans and cools down', 'LadderQueueTimedOut(m_subQueueSince,m_now)' in q and 'm_nextRepath=m_minRepath=0' in q and 'm_subQueueCooldown=m_now+10.0f' in q)
check('no SetPos/impulse in the queue', not re.search(r'SetPos|AddImpulse|SetWorldTM', q))
check('SUB QUEUE log fields', 'SUB QUEUE slot=%.1f ladder=%llu ahead=%d waited=%.1f' in q and 'SUB QUEUE timeout ladder=%llu waited=%.1f' in q)
at = body(brain, 'bool BotBrain::UnstickAtSlowLadder(')
check('no-penalty rule only under the flag', 'BotConfig::Get().subExit!=1' in at)
check('back-off ban skipped at a slow ladder start', 'if (UnstickAtSlowLadder(mesh)) {' in brain and brain.index('if (UnstickAtSlowLadder(mesh)) {') < brain.index('NavCostBlock b;'))
check('memory not recorded at a slow ladder start (both calls)', brain.count('&& !UnstickAtSlowLadder(mesh))') == 2)
check('memory filter is read-only and follows the flag', nav.count('SetLadderMemoryFilter(BotConfig::Get().subExit == 1)') == 2 and 'SaveUnstickMemory' not in body(core, 'void NavMeshCore::SetTransitionMemory('))
check('filter applied when reading memory', 'm_ladderMemoryFilter && NearSlowLadderStart(to)' in core)
check('spread ignores allies in a ladder queue', 'if (brain.LadderQueued()) continue;' in mgr)

# SPEC-006a p. 4 (D-058): swim-out under the hull
st = body(brain, 'Vec3 BotBrain::Steer(')
check('swim starts only with the flag, swimming, a Detour start failure, solid above and open water found',
      "BotConfig::Get().subExit == 1 && !m_subSwim" in st and 'm_blackboard.swimming' in st and '!std::strncmp(detourReason, "start_", 6)' in st
      and 'mesh->SolidAbove(p) && mesh->NearestOpenWater(p, 40.f, w)' in st)
check('swim success is the path found again (physical), not a timer', 'if (found && m_subSwim)' in st and 'SUB SWIM done' in st)
sw = body(brain, 'Vec3 BotBrain::SubSwimStep(')
tk, cn, rs = body(brain, 'void BotBrain::TickSubSwim('), body(brain, 'void BotBrain::CancelSubSwim('), body(brain, 'bool BotBrain::SubSwimRescue(')
check('swim ends on flag OFF / leaving water / 45 s every tick (TickSubSwim), single cancel with replan and cooldown',
      'BotConfig::Get().subExit != 1' in tk and '!m_blackboard.swimming' in tk and 'm_now - m_subSwimSince > 45.f' in tk
      and 'm_subSwimCooldown = m_now + 30.f' in cn and 'actor.SetWarsBotSwimDown(false);' in cn)
up = body(brain, 'void BotBrain::Update(')
check('Codex #41: own swim dispatch every decision tick before weapon/PS/roam/combat',
      0 < up.find('TickSubSwim(actor,feet);') < up.find('if (SubSwimRescue(actor,decisionTime,feet)) return;') < up.find('UpdateWeaponSeek(')
      and up.find('if(UpdateTest(actor,decisionTime))return;') < up.find('TickSubSwim(actor,feet);'))
check('Codex #41: death / ResetLife pending clear the native bit on the owned update',
      'if ((m_subSwim && actor.GetHealth()<=0) || m_subSwimClear) CancelSubSwim(actor,"death"' in up
      and up.find('CancelSubSwim(actor,"death"') < up.find('if(UpdateDead(bot,actor,dt))return;')
      and 'if (m_subSwim) m_subSwimClear=true;' in body(brain, 'void BotBrain::ResetLife('))
check('Codex #41: rescue starts only with the flag, swimming, solid above, open water and no reach; success is reach',
      "if (BotConfig::Get().subExit != 1 || !m_blackboard.swimming) return false;" in rs and '!mesh->SolidAbove(p) || !mesh->NearestOpenWater(p, 40.f, w)' in rs
      and 'if (mesh->Reachable(p, w, 2.6f, waterStart ? &water : nullptr)) return false;' in rs and 'SUB SWIM done' in rs and 'ExecuteIntent(actor, decisionTime);' in rs)
check('Codex #41: Stop clears the native bit', 'actor.SetWarsBotSwimDown(false);' in body(loco, 'void BotLocomotion::Stop(')
      and 'm_subSwim=false; m_subSwimDown=false; m_subSwimUp=false; m_subSwimClear=false;' in body(brain, 'void BotBrain::Stop('))
check('no SetPos/impulse in the swim', not re.search(r'SetPos|AddImpulse|SetWorldTM', sw + tk + cn + rs))
check('swim target comes from the navmesh, no coordinates', not re.search(r'21[01]\d\.|18[89]\d\.', sw + st[st.find('SUB SWIM start')-400:st.find('SUB SWIM start')]))
subswim_h = rd('Code/CryGame/Bots/BotSubSwim.h')
check('Codex #41 re-review: vertical control from the pure SubSwimVertical (descend under a solid, ascend with open sky to 1.5 m under the surface)',
      'const int vertical = SubSwimVertical(mesh->SolidAbove(p), surface, feet.z);' in sw and 'm_subSwimDown = vertical < 0; m_subSwimUp = vertical > 0;' in sw
      and 'if (solidAbove) return -1;' in subswim_h and 'return surfaceZ - feetZ > surfaceGap ? 1 : 0;' in subswim_h and 'float surfaceGap = 1.5f' in subswim_h
      and 'm_blackboard.waterValid ? m_blackboard.waterZ : m_subSwimTarget.z' in sw and 'SUB SWIM ascend t=%.1f pos=(%.1f,%.1f,%.1f) surface=%.1f' in sw)
check('ascent requested only while swimming out, flag ON, never together with the descent',
      'm_intent.swimUp = SubSwimAscending();' in brain and 'return m_subSwim && m_subSwimUp && !m_subSwimDown && m_blackboard.swimming && BotConfig::Get().subExit == 1;' in body(brain, 'bool BotBrain::SubSwimAscending(')
      and 'bool swimUp = false;' in intent_h)
check('swim descent is the native ACTION_CROUCH, not a pitched aim/target',
      'm_subSwimDown = vertical < 0;' in sw and 'return Vec3(m_subSwimTarget.x, m_subSwimTarget.y, feet.z);' in sw and '-2.3f' not in sw)
check('descent requested only while swimming out, flag ON',
      'm_intent.swimDown = SubSwimDescending();' in brain and 'return m_subSwim && m_subSwimDown && m_blackboard.swimming && BotConfig::Get().subExit == 1;' in body(brain, 'bool BotBrain::SubSwimDescending(')
      and 'm_intent.swimDown = SubSwimDescending();\n\tm_intent.swimUp = SubSwimAscending();\n\tif (BotConfig::Get().botTurnCap==1)' in brain)
check('descent default off in the intent', 'bool swimDown = false;' in intent_h)
check('locomotion sets/clears the descent every tick, only in water, before the canMove refusal',
      'actor.SetWarsBotSwimVertical(state.waterMovement ? (intent.swimDown ? -1 : intent.swimUp ? 1 : 0) : 0);' in loco
      and loco.index('SetWarsBotSwimVertical(state.waterMovement') < loco.index('if (!state.canMove)')
      and 'actor.SetWarsBotSwimDown(false);' in body(loco, 'bool BotLocomotion::ExecuteLadder('))
sd = body(player, 'void CPlayer::SetWarsBotSwimVertical(')
check('SetWarsBotSwimVertical is server-side and owned-bot only, touches only its own ACTION_CROUCH/ACTION_JUMP bit',
      "if (!gEnv->bServer || !g_pGame->GetBotManager().Owns(GetEntityId())) return;" in sd
      and 'const int want = vertical < 0 ? int(ACTION_CROUCH) : vertical > 0 ? int(ACTION_JUMP) : 0;' in sd
      and 'm_actions &= ~(m_warsBotSwimBits & ~want);' in sd and not re.search(r'SetPos|AddImpulse|Physics|m_stance|m_velocity', sd)
      and 'SetWarsBotSwimVertical(down ? -1 : 0);' in body(player, 'void CPlayer::SetWarsBotSwimDown('))
check('descent cleared on swim end and reset', brain.count('m_subSwimDown = false') >= 2 and 'm_subSwim=false; m_subSwimDown=false;' in brain)
for name, ok in checks: print(('PASS ' if ok else 'FAIL ') + name)
print('%d/%d' % (sum(ok for _, ok in checks), len(checks)))
raise SystemExit(0 if all(ok for _, ok in checks) else 1)
