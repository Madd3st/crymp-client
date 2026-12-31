#include "PortIncludes.h"
#define WB_BRAIN_BASE 0
#include "BotBrainInternal.h"

namespace WarsBots
{
namespace
{
const char* NameOf(BotBrain::State state)
{
	switch (state)
	{
	case BotBrain::State::SPAWNING: return "SPAWNING";
	case BotBrain::State::SEEKING_WEAPON: return "SEEKING_WEAPON";
	case BotBrain::State::MOVING_TO_WEAPON: return "MOVING_TO_WEAPON";
	case BotBrain::State::SEARCHING_ENEMY: return "SEARCHING_ENEMY";
	case BotBrain::State::CHASING_ENEMY: return "CHASING_ENEMY";
	case BotBrain::State::ATTACKING: return "ATTACKING";
	case BotBrain::State::DEAD: return "DEAD";
	case BotBrain::State::RESPAWNING: return "RESPAWNING";
	}
	return "UNKNOWN";
}
}

DecisionState BotBrain::ToCommit(State s)
{
	switch (s)
	{
	case State::SPAWNING: return DecisionState::Spawning;
	case State::SEEKING_WEAPON: return DecisionState::SeekWeapon;
	case State::MOVING_TO_WEAPON: return DecisionState::MoveToWeapon;
	case State::SEARCHING_ENEMY: return DecisionState::Search;
	case State::CHASING_ENEMY: return DecisionState::Chase;
	case State::ATTACKING: return DecisionState::Attack;
	case State::DEAD: return DecisionState::Dead;
	case State::RESPAWNING: return DecisionState::Respawn;
	}
	return DecisionState::Search;
}

bool BotBrain::IsUrgentCommit(State s) const
{
	// Death/respawn must never wait for a dwell; a visible target may enter ATTACKING at once.
	return s == State::DEAD || s == State::RESPAWNING || s == State::SPAWNING ||
		(s == State::ATTACKING && m_combat.Target() != 0);
}

DecisionOwner BotBrain::OwnerOf(State s) const
{
	switch (s)
	{
	case State::SEEKING_WEAPON:
	case State::MOVING_TO_WEAPON: return DecisionOwner::Upgrade;
	case State::SEARCHING_ENEMY: return DecisionOwner::Roam;
	case State::CHASING_ENEMY:
	case State::ATTACKING: return DecisionOwner::Combat;
	default: return DecisionOwner::Arbiter;
	}
}

void BotBrain::Change(State state,bool initialize,DecisionOwner owner)
{
	// Preserve Start's former silent initialization; normal transitions keep their exact effects.
	if(initialize)
	{
		m_state=state;
		m_commit.Reset(); m_move.Reset(); m_moveOwner=DecisionOwner::Arbiter;
		m_commit.BeginTick(m_decisionSerial,m_now);
		return;
	}
	if (m_state == state) return;
	if (BotConfig::Get().stateCommit>=2)
	{
		const DecisionOwner who = owner==DecisionOwner::Arbiter ? OwnerOf(state) : owner;
		if (!m_commit.Offer(who,ToCommit(state),m_now,IsUrgentCommit(state)))
		{
			if (m_commit.ShouldLogConflict(m_now))
				WB_LOG(1,"[WarsBots] #%d STATE CONFLICT first=%s second=%s owner=%d actor=%u.",
					m_number,NameOf(m_state),NameOf(state),int(who),m_actorId);
			return;
		}
		m_move.Reset(); m_moveOwner=who;
	}
	m_state = state;
	m_stateTime = m_now;
	WB_LOG(2, "[WarsBots] #%d AI state=%s.", m_number, NameOf(state));
}

const char* BotBrain::StateName() const { return NameOf(m_state); }

float BotBrain::Rand01()
{
	m_rng = m_rng * 1664525u + 1013904223u;
	return float(m_rng >> 8) / float(1u << 24);
}

void BotBrain::Configure(const BotProfile& profile, int number)
{
	m_profile = profile;
	m_number = number;
	// Golden-ratio phase: distinct, deterministic per slot. Drives aim noise, strafe and patrol
	// offsets so bots created in the same frame never share timers or "random" sequences.
	m_phase = float(number) * 1.6180339f;
	m_patrolStep = unsigned(number) * 7u;
	m_rng = 0x9E3779B9u * unsigned(number + 1);
	m_combat.Configure(profile);
	m_traits = MakeTraits(int(profile.skill), int(profile.style), unsigned(number)); // T-8
}

void BotBrain::SetProfile(const BotProfile& profile)
{
	m_profile = profile;
	m_combat.Configure(profile);
	m_traits = MakeTraits(int(profile.skill), int(profile.style), unsigned(m_number));
	m_aimModelInit = false; // rebuilt with the new skill at the next aim
}

void BotBrain::ResetLife()
{
    m_ride={}; m_nextVehicle=0; m_nextBoatTrace=0; m_boatOpening={};
	m_travel.Reset();
	m_lastMoveTrace = {};
	m_trap.Reset(); m_trapResort.Reset(); m_trapStepUntil=0; m_trapJumpAttempted=false; m_escapeUntil=0; m_trackedTarget=0; m_trackedSelection=-1;
	m_trafficRetry = {};
	m_unstickSensor.Reset(); m_unstickSteps.Reset(); m_unstickStuck=false; m_unstickPoints.clear(); m_unstickPointsUntil=0;   // SPEC-004
	m_subQueueRef=0; m_subQueueAt=-1e9f; m_subQueueCooldown=0; m_subQueueSlot=-1; m_subQueueStanding=false;   // SPEC-006a
	if (m_subSwim) m_subSwimClear=true;   // the native bit is cleared on the next owned update (no actor here)
	m_subSwim=false; m_subSwimDown=false; m_subSwimCooldown=0; m_subSwimProbeAt=0;   // SPEC-006a p. 4
	m_unstickHasStall=false; m_unstickBackTried=false;
	m_unstickBlocks.erase(std::remove_if(m_unstickBlocks.begin(),m_unstickBlocks.end(),[this](const NavCostBlock& b){return b.until>=0.f && m_now>=b.until;}),m_unstickBlocks.end());
	m_locomotion.Reset();
	m_suit.Reset(); m_blackboard=BotBlackboard(); m_intent=BotIntent();
	m_testJump=BotJump::None; m_testGait=m_testMode=-1; m_testUntil=m_testModeUntil=m_testJumpAt=0;
	m_combat.Reset();
	m_weaponTarget = 0;
	m_patrolUntil = 0;
	m_detour = false; m_blockedSince = 0; m_chaseBlockedSince = 0; m_shotBlockedSince = 0;
	m_path.clear(); m_pathIndex = 0; m_cornerFor = size_t(-1); m_cornerSlow = false; m_nextRepath = 0; m_minRepath = 0; m_meshPathActive = false; m_pathLinks.clear(); m_link.Reset();
	if (m_ladder.Active() || m_ladderNativeLocked) m_ladderCancelPending = true;
	m_ladder.Reset(); m_ladderNativeLocked = false;
	m_vantage.Reset(CurrentVantage(),m_number);
	m_hold.Reset(); m_lastFightTarget = 0; m_lootUntil = 0;
	m_upgradeTracked = 0; m_upgradeBest = 1e9f; m_upgradeBestAt = m_now;   // DS-005
	m_withdrawUntil=m_nextWithdraw=0; m_withdrawCoverValid=false;
	m_psCapture.Reset(); m_psHoldTarget=0; m_psHoldTimer.Reset(); m_psHoldHistory={}; m_psHoldHas=m_psHoldCapture=m_psHoldBack=false; m_psTarget=0; m_psOrderKind=-1; m_psFight=false; m_psSeenMark=0; m_nextPsCapture=0; m_psPoints.clear(); m_psBought=false; m_psBuys=0; m_lifeStartedAt=m_now; m_nextAliveBuy=0; m_doorUsed.clear();
	m_speedTravel = false; m_nextTravelJump = m_now + 3.0f; m_nextDodge = 0; m_lastHitSeen = 0;
	m_upgradeTarget = 0; m_nextUpgradeSearch = 0; m_stuckReported = false; m_upgradeSince = 0;
	ReleaseClaims(); // death or a new level: the item is free for the others at once
	++m_life;
	m_testStrafe=0; m_strafeSide=((m_life+unsigned(m_number))&1)?1:-1; m_nextStrafe=m_now+0.37f*float(m_number%5);
	m_fallbackGiven = false;
	m_retreating = false;
	m_look.Reset(); m_lookValid = false; m_arbiter.Reset(); m_nextRangeSelect = 0; m_nextIdleSelect = 0; m_highUntil = 0; m_nextHighRoll = 0; m_highHolding = false; m_aimModelInit = false; m_aimModelTarget = 0; m_suitPolicy.Reset();
	m_weaponSearchStarted = m_now;
	m_nextSearch = m_now;
	m_deadTime = 0;
	m_psReviveLogged = false;
}

bool BotBrain::Start(BotInstance& bot)
{
	if (m_running || !bot.CanRunLocalIA() || !bot.GetActor())
	{
		WB_LOG(0, "[WarsBots] #%d AI start refused: already running, no owned actor or local IA gate closed.", m_number);
		return false;
	}
	WB_LOG(2, "[WarsBots] #%d AI state=SPAWNING (explicit server start) profile=%s/%s.", m_number,
		BotProfile::StyleName(m_profile.style), BotProfile::SkillName(m_profile.skill));
	m_running = true;
	// Only Start rewinds the local clock. ResetLife on respawn keeps live deadlines.
	// Ladder/jump avoidance uses engine time and must survive a local restart.
	m_now = 0;
    m_rangeStarted=m_rangeDone=false; m_rangeTrace=m_rangeStopped=0;
    m_motionPhase=0;
	m_unstickSteps.ResetClock();
	m_unstickBlocks.erase(std::remove_if(m_unstickBlocks.begin(),m_unstickBlocks.end(),
		[](const NavCostBlock& b){ return b.until >= 0.f; }),m_unstickBlocks.end());
	m_unstickLast = -100.f;
	m_unstickMuteUntil = m_unstickNextTrodden = m_unstickNextAlly = 0;
	m_nextDoorUse = m_nextVehicle = 0;
	m_nextGlance = m_nextLookDiagnostic = m_nextWithdrawPick = 0;
	m_glanceUntil = -1.f;
	for (BadItem& item : m_badItems) item = {};
	// Stagger 10 Hz decision frames across bots instead of running all on one frame.
	m_tick = 0.1f * float(m_number % 10) / 10.0f;
	m_nextTelemetry = 0;
	Change(State::SPAWNING,true);
	ResetLife();
	bot.GetActor()->GetGameObject()->EnablePrePhysicsUpdate(ePPU_Always);
	Change(State::SEEKING_WEAPON);
	return true;
}

void BotBrain::Stop(BotInstance& bot)
{
	ReleaseClaims(); // stop/removal: before the running check, a stopped bot must never keep an item (PR #17 review)
	if (!m_running) return;
	m_ride={};
    m_running = false; // Cancel respawn/re-entry before any native ladder, entity or weapon callback.
	m_trap.Reset(); m_trapResort.Reset(); m_trapStepUntil=0;
	// DS-107: one owned cancellation path clears native ladder mode as a failure (never route success).
	if (CActor* actor = bot.GetActor()) CancelLadder(static_cast<CPlayer&>(*actor), "stop", false);
	else { m_ladder.Reset(); m_ladderNativeLocked = false; }
	m_combat.Reset();
    if (m_tank.actor) EndHqTank(static_cast<CPlayer*>(bot.GetActor()),"stop");
	if (CActor* actor = bot.GetActor())
	{
		m_blackboard.Sample(static_cast<CPlayer&>(*actor),m_now);
		if (m_blackboard.canMove && m_blackboard.suitActive)
			m_suit.Apply(static_cast<CPlayer&>(*actor),NANOMODE_DEFENSE,m_blackboard,m_now);
		m_subSwim=false; m_subSwimDown=false; m_subSwimUp=false; m_subSwimClear=false;   // SPEC-006a p. 4; the bit: BotLocomotion::Stop
		m_locomotion.Stop(static_cast<CPlayer&>(*actor));
		m_testJump=BotJump::None; m_testGait=m_testMode=-1; m_testUntil=m_testModeUntil=m_testJumpAt=0;
		m_testStrafe=0;
		actor->GetGameObject()->EnablePrePhysicsUpdate(ePPU_WhenAIActivated);
	}
	m_intent=BotIntent(); m_blackboard.nextJump=m_blackboard.nextSuitChange=0; m_suit.Reset();
	WB_LOG(2, "[WarsBots] #%d AI stopped; automatic respawn cancelled.", m_number);
}

void BotBrain::Status() const
{
	WB_LOG(0, "[WarsBots] #%d AI running=%d state=%s target=%u weaponTarget=%u verbose=%d.",
		m_number, m_running ? 1 : 0, NameOf(m_state), m_combat.Target(), m_weaponTarget, m_verbose ? 1 : 0);
}

void BotBrain::Update(BotInstance& bot, float dt)
{
	if (!m_running) return;
	if (!bot.CanRunLocalIA() || !bot.GetActor()) { Stop(bot); return; }
	dt = clamp_tpl(dt, 0.0f, 0.25f);
	m_now += dt;
	CPlayer& actor = static_cast<CPlayer&>(*bot.GetActor());
    m_actorId=actor.GetEntityId();
	m_blackboard.Sample(actor,m_now);
	m_locomotion.Observe(actor,m_blackboard,m_now);
    // DS-107: ResetLife cannot touch the actor; perform its native-ladder cleanup on the next owned update.
    if (m_ladderCancelPending) CancelLadder(actor,"reset",false);
    ReleaseLadderBans();   // SPEC-009: lift level bans whose time is over (wb_bot_ladder_ban 1)
    NoteLiveBot(m_number,actor.GetHealth()>0,actor.GetEntity()->GetWorldPos(),gEnv->pTimer->GetCurrTime());
    UpdateTelemetry(actor);
    // DS-107: death/stop must clear the native ladder mode through the single cancellation path.
    if (actor.GetHealth()<=0 && (m_ladder.Active() || m_ladderNativeLocked)) CancelLadder(actor,"death",false);
    // SPEC-006a p. 4 (Codex #41): death or a ResetLife without the actor clears the swim-out and its native bit here
    if ((m_subSwim && actor.GetHealth()<=0) || m_subSwimClear) CancelSubSwim(actor,"death",actor.GetEntity()->GetWorldPos());
    if (m_tank.actor && actor.GetHealth()<=0)
    {
        // Keep polling a paid job and the factory lock during the revive wave.
        // ResetLife clears the walking path, so also recalculate the pad approach.
        m_tank.routed=m_tank.leading=m_tank.direct=false;
        m_tank.route=0;
        UpdateHqTank(actor,dt);
    }
    if(UpdateDead(bot,actor,dt))return;
	if (BotConfig::Get().botTurnCap==1) UpdateTurnCap(actor,dt); // C-044: per-frame capped view toward the decided look point
	m_tick += dt;
	if (m_tick < 0.1f) return; // Bound entity searches, raycasts and decisions to 10 Hz.
	const float decisionTime = m_tick;
    ++m_decisionSerial;
	m_tick = 0;
	if (BotConfig::Get().stateCommit>=2) m_commit.BeginTick(m_decisionSerial,m_now);
	if (m_state == State::DEAD || m_state == State::RESPAWNING) { ResetLife(); Change(State::SEEKING_WEAPON); }

    // A real scan logs each candidate itself. Otherwise sample the actual
    // reason for returning early, including decisions outside PS capture.
    struct TraceSkippedScan
    {
        BotBrain& brain;
        CPlayer& actor;
        ~TraceSkippedScan() {
            if (brain.m_boatGate && brain.m_now>=brain.m_nextBoatTrace)
                brain.TraceNearbyBoat(actor);
        }
    } traceSkipped{*this,actor};
    m_boatGate=BotConfig::Get().moveTrace && BotConfig::Get().psVehicles==1 && m_blackboard.swimming &&
        !actor.GetLinkedVehicle() && !m_ride.vehicle ? "before_try" : nullptr;
	m_intent=BotIntent();
	BeginTickSight(m_blackboard.visible,m_blackboard.distance); // audit 14.11 p. 5: no stale sight on ticks the fight does not own
	WBI(aim,actor.GetEntity()->GetWorldPos()+actor.GetBaseQuat().GetColumn1()*10.0f+Vec3(0,0,1.4f));
	// DS-107: a gate turned OFF mid-climb must still clean the native mode; when ON the ladder owns the tick.
	if (BotConfig::Get().ladder!=1 && (m_ladder.Active() || m_ladderNativeLocked)) CancelLadder(actor,"gate_off",false);
	if (BotConfig::Get().ladder==1 && m_ladder.Active()) { UpdateLadder(actor,decisionTime); return; }
    if (!BotConfig::Get().qaDrive96 && (m_rangeStarted || m_rangeDone))
    {
        m_rangeStarted=m_rangeDone=false;
        m_rangeTrace=m_rangeStopped=0;
        if (!actor.GetLinkedVehicle()) { m_ride={}; m_nextVehicle=0; }
    }
    if (m_ride.vehicle && DriveRide(actor)) return;
    if ((m_tank.actor || BotConfig::Get().qaHqTank==1 || BotConfig::Get().EarnTacTank()) && UpdateHqTank(actor,decisionTime)) return;
    if (BotConfig::Get().qaMotion && !BotConfig::Get().qaDrive96 && MotionRange(actor,decisionTime)) return;
    if (BotConfig::Get().qaDrive96 && DriveRange(actor,decisionTime)) return;
    if(UpdateTest(actor,decisionTime))return;
    {   // SPEC-006a p. 4 (Codex #41): the swim-out owns the tick before weapon/PS hold/unreachable/roam/combat
        const Vec3 feet=actor.GetEntity()->GetWorldPos();
        TickSubSwim(actor,feet);
        if (m_boatGate) m_boatGate="sub_swim";
        if (SubSwimRescue(actor,decisionTime,feet)) return;
        if (m_boatGate) m_boatGate="before_try";
    }
    const int& qaWeapon=BotConfig::Get().qaSocomOnly;
    const bool socomQA=qaWeapon==1 && bot.CanRunLocalIA();
    if(UpdateWeaponSeek(actor,decisionTime,socomQA))return;
	const bool contested = m_psTarget && BotConfig::Get().psHold==1 && PSBothTeamsInside(m_psTarget);
	IActor* enemy = m_combat.FindEnemy(actor, m_now, m_verbose, contested);
	UpdateLauncher(actor,enemy);
	if (!enemy && BotConfig::Get().EarnTacTank())
	{
		auto* rules=g_pGame->GetGameRules();
		const auto* plan=rules ? g_pGame->GetBotManager().TankPlan(rules->GetTeam(m_actorId)) : nullptr;
		if (plan && plan->Guard(m_actorId) &&
			(UpdatePSDoors(bot,actor,decisionTime) || UpdatePSCapture(bot,actor,decisionTime))) return;
	}
	// DS-044 #1 (wb_bot_first_primary): a spawn pistol is not a plan. Go to a rifle before roam/fight unless an enemy
	// is within 10 m; the candidate is scored by navmesh walk length, not straight distance (UpdateUpgrade pathCost).
	{
		const float enemyD = enemy ? (m_combat.LastPosition()-actor.GetEntity()->GetWorldPos()).GetLength() : 1e9f;
		const float seenAge = enemy && m_combat.LastSeen()>0.0f ? m_now-m_combat.LastSeen() : 1e9f;
		const bool urgentFight = enemy && FirstPrimaryCombatUrgent(m_blackboard.damagedUntil-m_now>2.4f,
			m_combat.Visible(),seenAge);
		if (m_now>=m_escapeUntil && m_now>=m_withdrawUntil &&
			ShouldSeekFirstPrimary(BotConfig::Get().firstPrimary==1,BotWeapons::HasPrimary(actor),enemyD,socomQA,urgentFight) &&
			UpdateUpgrade(bot,actor,enemy,decisionTime,socomQA,true)) return;
	}
	if (enemy && !m_ride.boarded) m_ride={};
    if (m_lastFightTarget)
	{
		// the fight target died (or left): its dropped weapon / ammo is worth a look for a few seconds (tactics), and a
		// sniper counts the kill toward relocating (DS-005: BotVantage::OnKill was never called)
		IActor* last=g_pGame->GetIGameFramework()->GetIActorSystem()->GetActor(m_lastFightTarget);
		if (!last || last->GetHealth()<=0)
		{
			if (BotConfig::Get().tactics==1) { m_lootPos=m_lastFightPos; m_lootUntil=m_now+12.0f; }
			if (last && m_vantage.Phase()==VantagePhase::Hold) m_vantage.OnKill();
			m_lastFightTarget=0; m_hold.Reset();
		}
	}
	if (m_now<m_escapeUntil) enemy=nullptr; // A short, sensed-but-not-pursued local escape leg.
    if(BotConfig::Get().goalArbiter==1 && !socomQA && UpdateArbitrated(bot,actor,enemy,decisionTime,socomQA))return; // C-032
    if(UpdateUpgrade(bot,actor,enemy,decisionTime,socomQA))return;
    if(!enemy){
        // between fights a player tops the clip up (wb_bot_difficulty: N 40 %, V 50 %, E 60 %; Beginner waits for empty)
        if(m_profile.reloadAt>0.0f && m_now-m_combat.LastSeen()>2.0f) BotWeapons::TacticalReload(actor,m_profile.reloadAt);
        UpdateRoam(bot,actor,decisionTime);return;}
    if (m_boatGate) m_boatGate="combat";
    UpdateCombat(bot,actor,decisionTime);
}

void BotBrain::UpdateTelemetry(CPlayer& actor)
{
	if (m_verbose && m_now >= m_nextTelemetry)
	{
		const Vec3 position = actor.GetEntity()->GetWorldPos();
		IWeapon* weapon = BotWeapons::Current(actor);
		IFireMode* mode = weapon ? weapon->GetFireMode(weapon->GetCurrentFireMode()) : nullptr;
		WB_LOG(2, "[WarsBots] AI telemetry EntityId=%u state=%s pos=(%.2f, %.2f, %.2f) health=%d weapon=%u ammo=%d target=%u.",
			actor.GetEntityId(), NameOf(m_state), position.x, position.y, position.z, actor.GetHealth(),
			actor.GetCurrentItem() ? actor.GetCurrentItem()->GetEntityId() : 0, mode ? mode->GetAmmoCount() : -1, m_combat.Target());
		WB_LOG(2,"[WarsBots] TACTIC SAMPLE actor=%u skill=%s style=%s weapon=%s suit=%d distance=%.2f action=%s target=%u visible=%d.",
			actor.GetEntityId(),BotProfile::SkillName(m_profile.skill),BotProfile::StyleName(m_profile.style),
			actor.GetCurrentItem()?actor.GetCurrentItem()->GetEntity()->GetClass()->GetName():"none",int(m_blackboard.mode),
			(m_combat.Target()?(m_combat.LastPosition()-position).GetLength():0.0f),m_now<m_escapeUntil?"escape":m_now<m_withdrawUntil?"withdraw":NameOf(m_state),m_combat.Target(),m_combat.Visible()?1:0);
		WB_LOG(2, "[WarsBots] AI decision target=%u visible=%d sample=%.2f age=%.2f (cached decision; muzzle checked separately).",
			m_combat.Target(), m_combat.Visible()?1:0, m_combat.SampleTime(), m_now-m_combat.SampleTime());
		const Vec3 heading = actor.GetEntity()->GetWorldRotation().GetColumn1();
		pe_status_dynamics dynamics;
		const bool physical = actor.GetEntity()->GetPhysics() && actor.GetEntity()->GetPhysics()->GetStatus(&dynamics);
		WB_LOG(2, "[WarsBots] Motion heading=(%.2f,%.2f) physicalSpeed=%.2f.",heading.x,heading.y,physical?dynamics.v.GetLength2D():-1.0f);
		int clients=0;
		IActorIteratorPtr connected=g_pGame->GetIGameFramework()->GetIActorSystem()->CreateActorIterator();
		while (IActor* client=connected->Next())
			if (client->GetChannelId() && g_pGame->GetIGameFramework()->GetNetChannel(client->GetChannelId())) ++clients;
		WB_LOG(2, "[WarsBots] ABILITY PHYSICS: speed=%.2f vz=%.2f grounded=%d sprint=%d mode=%d energy=%.1f active=%d clients=%d.",
			m_blackboard.velocity.GetLength2D(),m_blackboard.velocity.z,m_blackboard.grounded?1:0,
			static_cast<const SPlayerStats*>(actor.GetActorStats())->bSprinting?1:0,int(m_blackboard.mode),m_blackboard.energy,m_blackboard.suitActive?1:0,clients);
		Vec3 sight=m_intent.aim-position; sight.z=0; sight.NormalizeSafe(FORWARD_DIRECTION);
        const Vec3 right(sight.y,-sight.x,0);
        WB_LOG(2, "[WarsBots] MOTION INTENT: gait=%d strafe=%d requestedBase=%.2f actual=%.2f lateral=%.2f facingDot=%.2f blocked=%d.",
            int(m_intent.gait),m_intent.strafe?1:0,m_intent.move?(m_intent.gait==BotGait::Walk?1.3f:2.5f):0.0f,
            m_blackboard.velocity.GetLength2D(),m_blackboard.velocity.Dot(right),heading.Dot(sight),m_blackboard.blocked?1:0);
        m_nextTelemetry = m_now + 2.0f;
	}

}

bool BotBrain::UpdateDead(BotInstance& bot,CPlayer& actor,float dt)
{
	if (actor.GetHealth() <= 0)
	{
		m_trap.Reset(); m_trapResort.Reset(); m_trapStepUntil=0;
		m_combat.StopFire();
		m_locomotion.Stop(actor);
		m_testJump=BotJump::None; m_testGait=m_testMode=-1; m_testUntil=m_testModeUntil=m_testJumpAt=0;
		CGameRules* rules = g_pGame ? g_pGame->GetGameRules() : nullptr;
		BotGameModePolicy mode;
		if (rules) mode = BotMatch::Mode(*rules).Policy();
		const bool ps = mode.waveRevive;
		if (m_state != State::DEAD)
		{
			if (rules && ps && BotConfig::Get().psSquads == 1)
				PSOrderDeath(m_actorId, rules->GetTeam(m_actorId));
			ReleaseClaims(); // a dead bot walks to nothing: the item is free for the others now, not at revive
			Change(State::DEAD); m_deadTime=0; m_intent=BotIntent();
			m_blackboard.nextJump=m_blackboard.nextSuitChange=0; m_suit.Reset();
		}
		m_deadTime += dt;
		// DS-043: in PowerStruggle the PS revive wave owns the respawn; the 5 s self-revive double-revived a bot that
		// the wave then revived again. Keep a 30 s fallback so a broken queue cannot leave a bot dead for the match.
		if (ps && mode.reviveBuy && BotConfig::Get().psBuy==1 && !m_psBought && m_deadTime>=2.0f) { m_psBought=true; PSTryBuy(bot,actor); }
		if (ps && !m_psReviveLogged && m_deadTime >= 5.0f)
		{
			m_psReviveLogged = true;
			WB_LOG(1, "[WarsBots] #%d PS revive delegated to the wave (5 s self-revive skipped, fallback 30 s) actor=%u.", m_number, m_actorId);
		}
		if (rules && ps && BotConfig::Get().psForwardSpawn == 1 && BotConfig::Get().psSquads == 1)
		{
			// Every frame: the wave may come at any moment and a lost bunker must not stay selected.
			// The last seconds before the fallback revive use the base, which always has room.
			const int team = rules->GetTeam(m_actorId);
			const EntityId group = m_deadTime < 25.0f ? EntityId(PSForwardSpawn(m_actorId, team, *rules)) : rules->GetTeamDefaultSpawnGroup(team);
			if (group && group != rules->GetPlayerSpawnGroup(&actor))
			{
				rules->SetPlayerSpawnGroup(m_actorId, group);
				WB_LOG(1, "[WarsBots] #%d PS SPAWN CHOICE actor=%u team=%d group=%u base=%d.", m_number, m_actorId, team, unsigned(group),
					group == rules->GetTeamDefaultSpawnGroup(team) ? 1 : 0);
			}
		}
		if (m_deadTime >= (ps ? 30.0f : 5.0f))
		{
			Change(State::RESPAWNING);
			const bool revived = bot.Revive();
			if (ps) WB_LOG(1, "[WarsBots] #%d PS fallback revive after %.1f s: %s.", m_number, m_deadTime, revived ? "ok" : "refused"); // C-121
			if (revived)
			{
				ResetLife();
				actor.GetGameObject()->EnablePrePhysicsUpdate(ePPU_Always);
				Change(State::SEEKING_WEAPON);
			}
			else { Change(State::DEAD); m_deadTime = 0; }
		}
		return true;
	}

    return false;
}

// C-032 goal arbiter (BotGoalArbiter.h): one decision per tick with commitment windows, so CHASING_ENEMY and
// MOVING_TO_WEAPON no longer flip on instantaneous visibility (14.9 decision flips per bot-minute in the baseline demo).
bool BotBrain::UpdateArbitrated(BotInstance& bot,CPlayer& actor,IActor* enemy,float decisionTime,bool socomQA)
{
	const Vec3 feet=actor.GetEntity()->GetWorldPos();
	const bool hasPrimary=BotWeapons::HasPrimary(actor);
	const bool ranked=BotConfig::Get().weaponRank==1;
	// DS-097: same single writer and 3 s throttle as UpdateUpgrade. This call only keeps the arbiter's candidate view;
	// it does not start the budget, so a goal the arbiter scores but does not chase cannot time out into a false ban.
	if (!hasPrimary || ranked) TryAcquireUpgradeGoal(actor);
	if (m_upgradeTarget && !BotWeapons::AvailableForPickup(actor,m_upgradeTarget)) SetUpgradeTarget(0);
	IEntity* item=m_upgradeTarget ? gEnv->pEntitySystem->GetEntity(m_upgradeTarget) : nullptr;
	ArbiterInput in;
	in.now=m_now;
	in.hasPrimary=hasPrimary;
	in.enemyVisible=enemy && m_combat.Visible();
	in.enemyDistance=enemy ? (m_combat.LastPosition()-feet).GetLength() : 1e9f;
	in.lastSeenAge=(enemy && m_combat.LastSeen()>0) ? m_now-m_combat.LastSeen() : 1e9f;
	in.engageRange=m_profile.engageRange;
	in.damagedRecently=m_blackboard.damagedUntil-m_now>2.4f;
	in.weaponGoalAvailable=item!=nullptr;
	in.weaponGoalDistance=item ? (item->GetWorldPos()-feet).GetLength() : 1e9f;
	in.weaponGoalValue=item ? FightValue(item->GetClass()->GetName(),PickupRange()) : 0.0f;
	in.heldWeaponValue=BotWeapons::HeldValue(actor,PickupRange());
	// Inventory may improve outside this pursuit (PS buy, script grant, another pickup). A worthless goal is gone,
	// not merely a low score that commitment can keep alive. Temporary combat suppression below is not cancellation.
	if (m_upgradeTarget && m_arbiter.Current()==ArbiterGoal::Weapon && !m_arbiter.WeaponGoalWorthwhile(in))
	{ SetUpgradeTarget(0); in.weaponGoalAvailable=false; in.weaponGoalValue=0.0f; }
	// DS-040: never shop for a gun while a visible enemy is inside the hold range; that was the 19.6 s sidearm gap.
	if (BotConfig::Get().proFire==1 && in.enemyVisible && in.enemyDistance<=m_profile.holdRange) { in.weaponGoalAvailable=false; in.weaponGoalValue=0.0f; }
	const ArbiterDecision d=m_arbiter.Update(in);
	if (d.switched)
		WB_LOG(2,"[WarsBots] #%d ARBITER goal=%s reason=%s score=%.2f actor=%u.",m_number,GoalArbiter::GoalName(d.goal),
			GoalArbiter::ReasonName(d.reason),d.score,actor.GetEntityId());
	if (d.goal==ArbiterGoal::Weapon && item && UpdateUpgrade(bot,actor,enemy,decisionTime,socomQA,true)) return true;
	if ((d.goal==ArbiterGoal::Fight || d.goal==ArbiterGoal::Hunt) && enemy) { UpdateCombat(bot,actor,decisionTime); return true; }
	// Goal without an executable target this tick (item gone, target forgotten): the old order decides.
	if (enemy) { UpdateCombat(bot,actor,decisionTime); return true; }
	UpdateRoam(bot,actor,decisionTime);
	return true;
}

void BotBrain::AbilityCommand(BotInstance& bot, IConsoleCmdArgs* args)
{
	const char* command=args->GetArg(0);
	const char* value=args->GetArgCount()>=2?args->GetArg(1):"";
	CPlayer* actor=static_cast<CPlayer*>(bot.GetActor());
	if (!actor) return;
	if (!strcmp(command,"wb_bot_abilities"))
	{
		m_blackboard.Sample(*actor,m_now);
		WB_LOG(2, "[WarsBots] ABILITIES health=%d grounded=%d speed=%.2f vz=%.2f mode=%d energy=%.1f active=%d jumpCooldown=%.2f suitCooldown=%.2f.",
			m_blackboard.health,m_blackboard.grounded?1:0,m_blackboard.velocity.GetLength2D(),m_blackboard.velocity.z,
			int(m_blackboard.mode),m_blackboard.energy,m_blackboard.suitActive?1:0,
			max(0.0f,m_blackboard.nextJump-m_now),max(0.0f,m_blackboard.nextSuitChange-m_now));
		return;
	}
	if (actor->GetHealth()<=0) { WB_LOG(2, "[WarsBots] ACTION REFUSED: dead actor."); return; }
	if (!strcmp(command,"wb_bot_jump") && args->GetArgCount()<=3 &&
		(args->GetArgCount()==1 || !strcmp(value,"normal") || !strcmp(value,"strength")))
	{
		if (m_testJump!=BotJump::None) { WB_LOG(2, "[WarsBots] ACTION REFUSED: jump command already queued."); return; }
		float delay=0;
		if (args->GetArgCount()==3)
		{
			char* end=nullptr; delay=strtof(args->GetArg(2),&end);
			if (!end || end==args->GetArg(2) || *end || !std::isfinite(delay) || delay<0 || delay>30)
			{ WB_LOG(2, "[WarsBots] ACTION REFUSED: jump delay must be 0..30 seconds."); return; }
		}
		m_testJump=!strcmp(value,"strength")?BotJump::Strength:BotJump::Normal;
		m_testJumpAt=m_now+delay; m_testGait=-1; m_testStrafe=0; m_testUntil=m_testJumpAt+6.0f;
		return;
	}
	if (!strcmp(command,"wb_bot_strafe"))
    {
        if (!strcmp(value,"auto")) { m_testStrafe=0; m_testUntil=0; m_testGait=-1; return; }
        if (!strcmp(value,"left")) m_testStrafe=-1;
        else if (!strcmp(value,"right")) m_testStrafe=1;
        else { WB_LOG(0, "[WarsBots] Usage: wb_bot_strafe left|right|auto."); return; }
        m_testGait=int(BotGait::Run);
        m_testJump=BotJump::None;
        m_testGoal=actor->GetEntity()->GetWorldPos()+actor->GetBaseQuat().GetColumn0()*float(m_testStrafe)*12.0f;
        m_testLook=actor->GetEntity()->GetWorldPos()+actor->GetBaseQuat().GetColumn1()*20.0f+Vec3(0,0,1.4f);
        m_testUntil=m_now+6.0f; return;
    }
    if (!strcmp(command,"wb_bot_gait"))
	{
		m_testStrafe=0; m_testJump=BotJump::None;
		if (!strcmp(value,"auto")) { m_testUntil=0; m_testGait=-1; return; }
		if (!strcmp(value,"walk")) m_testGait=int(BotGait::Walk);
		else if (!strcmp(value,"run")) m_testGait=int(BotGait::Run);
		else if (!strcmp(value,"sprint")) m_testGait=int(BotGait::Sprint);
		else { WB_LOG(0, "[WarsBots] Usage: wb_bot_gait walk|run|sprint|auto."); return; }
		m_testGoal=actor->GetEntity()->GetWorldPos()+actor->GetBaseQuat().GetColumn1()*25.0f;
		m_testUntil=m_now+6.0f; return;
	}
	if (!strcmp(command,"wb_bot_suit"))
	{
		if (!strcmp(value,"auto")) { m_testMode=-1; m_testModeUntil=0; return; }
		if (!strcmp(value,"defense")) m_testMode=NANOMODE_DEFENSE;
		else if (!strcmp(value,"speed")) m_testMode=NANOMODE_SPEED;
		else if (!strcmp(value,"strength")) m_testMode=NANOMODE_STRENGTH;
		else if (!strcmp(value,"cloak")) m_testMode=NANOMODE_CLOAK;
		else { WB_LOG(0, "[WarsBots] Usage: wb_bot_suit defense|speed|strength|cloak|auto."); return; }
		m_testModeUntil=m_now+8.0f; return;
	}
	WB_LOG(0, "[WarsBots] Usage: wb_bot_jump [normal|strength] [delaySeconds].");
}

static_assert(__LINE__ < 3000, "Brain telemetry range exhausted");
}
