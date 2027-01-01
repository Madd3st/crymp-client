#pragma once
#include "CryGame/Bots/BotLocomotion.h"
#include "CryGame/Bots/BotSuit.h"
#include "CryGame/Bots/BotCombat.h"
#include "CryGame/Bots/BotProfile.h"
#include <vector>
#include <unordered_map>
#include "CryGame/Bots/BotTrapWatchdog.h"
#include "CryGame/Bots/BotLookPolicy.h"
#include "CryGame/Bots/BotGoalArbiter.h"
#include "CryGame/Bots/BotAimModel.h"
#include "CryGame/Bots/BotSuitPolicy.h"
#include "CryGame/Bots/BotJumpLink.h"
#include "CryGame/Bots/BotLadder.h"
#include "CryGame/Bots/BotVantage.h"
#include "CryGame/Bots/BotTactics.h"
#include "CryGame/Bots/BotTraits.h"
#include "CryGame/Bots/BotNavMeshCore.h"
#include "CryGame/Bots/BotLadderBan.h"
#include "CryGame/Bots/BotUnstick.h"
#include "CryGame/Bots/BotTravelTasks.h"
#include "CryGame/Bots/BotTransport.h"
#include "CryGame/Bots/BotHqTank.h"
#include <string>
#include "CryGame/Bots/BotCorners.h"
#include "CryGame/Bots/BotDecisionCommit.h"
#include "CryGame/Bots/BotPSCapture.h"
#include "CryGame/Bots/BotPSBuy.h"
#include "CryGame/Bots/BotPsHold.h"
struct IConsoleCmdArgs;
class CPlayer;
class CGameRules;
struct IActor;
namespace WarsBots
{
class BotInstance;
class BotBrain
{
public:
	enum class State { SPAWNING, SEEKING_WEAPON, MOVING_TO_WEAPON, SEARCHING_ENEMY,
		CHASING_ENEMY, ATTACKING, DEAD, RESPAWNING };
	// Per-instance tuning and de-synchronisation phase; call once before Start.
	void Configure(const BotProfile& profile, int number);
	void SetProfile(const BotProfile& profile); // a new skill for a living bot
	// Requires an existing owned actor; BotManager creates actors.
	bool Start(BotInstance& bot);
	void Stop(BotInstance& bot);
	void Update(BotInstance& bot, float dt);
	static void PlanHqTanks(HqTank::Plan&,int team,float now);
	void Status() const;
	void NotifyDamage(EntityId shooter) { m_combat.NotifyDamage(shooter,m_now); }
	void AbilityCommand(BotInstance& bot, IConsoleCmdArgs* args);
	bool Running() const { return m_running; }
    bool RequestsMovement() const { return m_running && m_intent.move; }
	void SetVerbose(bool enabled) { m_verbose = enabled; }
	const char* StateName() const;
	int PSBuys() const { return m_psBuys; }
	EntityId Target() const { return m_combat.Target(); }
	bool YieldLadderTo(unsigned long long ref, const Vec3& a, float myDist2, int myNumber) const;
	bool LadderQueuedAhead(unsigned long long ref, const Vec3& a, float myDist2, int myNumber) const; // SPEC-006a
	// SPEC-006a: queued only while the flag is on and the queue was refreshed this decision (Codex #38: a stale ref after
	// ON->OFF or an interruption must not hide the bot from spread or count it ahead).
	bool LadderQueued() const;
	void CancelLadderQueue(const char* why);
	Vec3 SubSwimStep(const Vec3& feet);   // SPEC-006a p. 4
	void TickSubSwim(CPlayer& actor, const Vec3& feet);   // every decision tick: flag OFF / left water / timeout -> cancel
	bool SubSwimRescue(CPlayer& actor, float decisionTime, const Vec3& feet);   // own dispatch before every task
	void CancelSubSwim(CPlayer& actor, const char* why, const Vec3& feet);      // the single cancel (native bit cleared)
	bool SubSwimDescending() const;
	bool SubSwimAscending() const;   // Codex #41 re-review: controlled ascent with open sky
	BotTravelTasks m_travel;
	bool m_subSwimClear=false; float m_subSwimProbeAt=0;
	bool m_subSwim=false, m_subSwimDown=false, m_subSwimUp=false; float m_subSwimSince=0, m_subSwimCooldown=0; Vec3 m_subSwimTarget=Vec3(0,0,0);
	bool UnstickAtSlowLadder(const NavMeshCore* mesh) const; // SPEC-006a
    // Read-only diagnostic snapshot, consumed after this instance's decision tick.
    unsigned DecisionSerial()const{return m_decisionSerial;}
    const BotIntent& Intent()const{return m_intent;}
    const BotCombat& Combat()const{return m_combat;}
    Vec3 NextCorner()const{return m_pathIndex<m_path.size()?m_path[m_pathIndex]:m_intent.destination;}
    // SPEC-004: read by the other bots (crowd rule of the memory, spread around a standing ally)
    bool UnstickStuck()const{return m_running && m_unstickStuck;}
    bool UnstickStanding()const{return m_running && m_intent.move && m_blackboard.velocity.GetLength2D()<0.5f;}
    Vec3 FeetPosition()const{return m_blackboard.position;}
    const char* DecisionReason()const{return m_now<m_testUntil?"manual_ability":m_unstickSteps.Step()!=UnstickStep::None?"unstick":m_now<m_trapStepUntil?"trap_recovery":m_now<m_escapeUntil?"escape":m_now<m_withdrawUntil?"withdraw":StateName();}
	// wb_bot_tactics level boundary: drop every bot's loot claim (BotManager::EndLevel; the game timer may not go back).
	static void ClearAllClaims();
	static void ClearLadderBans();   // SPEC-009 (wb_bot_ladder_ban): no failure/ban survives the level; shared bans are lifted

private:
    unsigned m_lookDiagnostics=0;float m_nextLookDiagnostic=0; // <=128 rows per instance, opt-in MOVE TRACE only
	void Change(State state,bool initialize=false,DecisionOwner owner=DecisionOwner::Arbiter);
	static DecisionState ToCommit(State s);
	bool IsUrgentCommit(State s) const;
	DecisionOwner OwnerOf(State s) const;
    void UpdateTelemetry(CPlayer& actor);
    bool UpdateDead(BotInstance& bot,CPlayer& actor,float dt);
    bool UpdateTest(CPlayer& actor,float decisionTime);
    bool UpdateWeaponSeek(CPlayer& actor,float decisionTime,bool socomQA);
    bool UpdateUpgrade(BotInstance& bot,CPlayer& actor,IActor* enemy,float decisionTime,bool socomQA,bool force=false);
    void UpdateRoam(BotInstance& bot,CPlayer& actor,float decisionTime);
	bool UpdatePSCapture(BotInstance& bot,CPlayer& actor,float decisionTime); // DS-048 #3
	bool UpdatePSSquad(CPlayer& actor,float decisionTime,CGameRules& rules,int team,const Vec3& feet); // SPEC-005
	bool UpdatePSHold(CPlayer& actor,const PsCapturePoint& point,int team,const Vec3& feet); // SPEC-005b
	void ResetPSHold(int team);
	bool UpdatePSDoors(BotInstance& bot,CPlayer& actor,float decisionTime); // DS-067d: doors before capture
	RideState m_ride;
    struct TankTask {
        EntityId actor=0, factory=0, hq=0, vehicle=0, gun=0;
        int team=0, shots=0, retries=0, path=0, blocker=0;
        float check=0, until=0, progress=0, gap=0, reverse=0, lastShot=0, hold=0, open=0, route=0;
        bool grant=false, boarded=false, driving=false, aiming=false;
        bool routed=false, leading=false, direct=false;
        RidePoint via={};
        std::vector<RidePoint> failedApproaches; // on foot, this buyer life only
        std::vector<RidePoint> rejected;
        HqTank::Search search;
        std::vector<EntityId> turrets;

        // A chain may have begun on an older path or a different floor.
        bool RejectApproach(EntityId owner,const Vec3& goal,const Vec3& corner)
        {
            if (!leading || boarded || !vehicle || actor!=owner ||
                via!=RidePoint{goal.x,goal.y,goal.z} || !HqTank::SamePadSpot(via,{corner.x,corner.y,corner.z}))
                return false;
            failedApproaches.push_back(via);
            leading=routed=false;
            return true;
        }
    } m_tank;
    bool UpdateHqTank(CPlayer&,float);
    void EndHqTank(CPlayer*,const char*);
    bool TryRide(CPlayer&,CGameRules&,const PsCapturePoint&,float,bool range=false);
    bool DriveRide(CPlayer&);
    bool DriveRange(CPlayer&,float);
    bool MotionRange(CPlayer&,float);
    int m_motionPhase=0;
    bool m_rangeStarted=false, m_rangeDone=false;
    float m_rangeTrace=0, m_rangeStopped=0;
	bool PSTryBuy(BotInstance& bot,CPlayer& actor); // DS-049 #3; C-139: true when the primary was bought
    void UpdateCombat(BotInstance& bot,CPlayer& actor,float decisionTime);
    bool TryVantageCombat(BotInstance& bot,CPlayer& actor,const Vec3& aim,float distance,bool visible,float decisionTime);
    void UpdateAttacking(CPlayer& actor,const Vec3& destination,const Vec3& aim,float distance,float desiredRange);
    void UpdateChasing(CPlayer& actor,const Vec3& destination,const Vec3& aim,float distance,bool visible);
    void UpdateCombatPost(BotInstance& bot,CPlayer& actor,float decisionTime);

	void ResetLife();
	void ExecuteIntent(CPlayer& actor, float dt);
	// Sprint C-047 (all default OFF): C-033 look policy, C-044 turn cap, C-032 goal arbiter, C-022 weapon rank.
	void ApplyLookPolicy(CPlayer& actor);
	void UpdateTurnCap(CPlayer& actor, float dt);
	Vec3 CappedLook(CPlayer& actor) const;
	float TurnRate() const;
	bool EyeRayClear(CPlayer& actor, const Vec3& from, const Vec3& to) const;
	bool UpdateArbitrated(BotInstance& bot, CPlayer& actor, IActor* enemy, float decisionTime, bool socomQA);
	EntityId UpgradeCandidate(CPlayer& actor, bool anyHeld, bool pathCost = false, bool sniperOnly = false);
	// DS-097: the single writer of the weapon goal. The pure rules live in BotWeaponGoal.h; both callers only ask here.
	bool TryAcquireUpgradeGoal(CPlayer& actor);
	void SetUpgradeTarget(EntityId id);
	// wb_bot_tactics: one bot per item (BotLootClaim.h); false when another bot holds it. Always true when OFF.
	bool ClaimUpgrade(EntityId id);
	void ReleaseClaims();
	BotLookPolicy m_look;
	Vec3 m_lookDir = Vec3(0,1,0);
	bool m_lookValid = false;
	GoalArbiter m_arbiter;
	float m_nextRangeSelect = 0;
	float m_hullLogged = -1.f; // wb_bot_launcher diagnostics
	EntityId m_rideSeen = 0;
	EntityId m_hunt = 0;       // enemy tank on the map this bot walks to
	Vec3 m_huntGoal = Vec3(0,0,0);
	bool m_huntReach = false;
	float m_nextHunt = 0;
	float m_nextIdleSelect = 0;
	float m_highUntil = 0, m_nextHighRoll = 0;   // wb_bot_high_ground session
	bool m_highHolding = false;    // DS-026: idle sniper re-select, separate from the fight timer
	float m_nextGlance = 0, m_glanceUntil = -1.0f; Vec3 m_glancePt = Vec3(0,0,0); // wb_bot_threat_scan
	BotSuitPolicy m_suitPolicy;
	void ApplySuitPolicy(CPlayer& actor);
	BotAimModel m_aimModel;
	bool m_aimModelInit = false;
	EntityId m_aimModelTarget = 0;
	float m_prevTargetYaw = 0, m_prevTargetPitch = 0;
	Vec3 AimModelPoint(CPlayer& actor, const Vec3& observed, float distance, float dt);
    bool RecoverTrap(CPlayer& actor);
    bool RunTrapResort(CPlayer& actor, const Vec3& p);
    BotTrapWatchdog m_trap;
    TrapLastResort m_trapResort;     // D-064: jumps and navmesh steps before the TRAP4 self-kill
    Vec3 m_trapStepGoal=Vec3(0,0,0); // fixed endpoint validated at step start
    bool m_trapResortJump=false;     // a series jump requested, not yet started (grounded, defense, cooldown)
    Vec3 m_trapDirection=Vec3(0,1,0);
    float m_trapStepUntil=0;
    bool m_trapJumpAttempted=false;
    // SPEC-004 (wb_bot_unstick, BotUnstick.h)
    void UpdateUnstick(CPlayer& actor);
    UnstickSensor m_unstickSensor;
    UnstickSteps m_unstickSteps;
    std::vector<NavCostBlock> m_unstickBlocks;   // this bot's uphill blocks (back-off 30 s, failed Strength: permanent)
    std::vector<NavCostPoint> m_unstickPoints;   // standing/stuck allies on the path ahead, for the next repath
    Vec3 m_unstickFrom=Vec3(0,0,0), m_unstickTo=Vec3(0,0,0), m_unstickWait=Vec3(0,0,0), m_unstickBack=Vec3(0,0,0);
    Vec3 m_unstickNext=Vec3(0,0,0); bool m_unstickHasNext=false;
    Vec3 m_unstickStall=Vec3(0,0,0); bool m_unstickHasStall=false, m_unstickBackTried=false;   // stall circle, a back-off spot used   // the path point after m_unstickTo (UnstickEscaped)
    float m_unstickLast=-100.f, m_unstickMuteUntil=0, m_unstickNextTrodden=0, m_unstickNextAlly=0, m_unstickPointsUntil=0;
    bool m_unstickJumped=false, m_unstickStuck=false;
    std::string m_unstickHash;
	float m_escapeUntil=0;
	BotBlackboard m_blackboard;
	BotIntent m_intent;
	struct MoveTraceState
	{
		const char* action = nullptr;
		int target = 0, owner = -1, writer = 0;
		bool move = false, replaced = false;
		Vec3 goal = Vec3(0,0,0);
	} m_lastMoveTrace;
	void TraceSquadMove(int requestedWriter, bool requestedMove);
	BotSuit m_suit;
	BotJump m_testJump = BotJump::None;
	int m_testGait = -1, m_testMode = -1;
	float m_testUntil = 0, m_testModeUntil = 0, m_testJumpAt = 0;
	Vec3 m_testGoal = Vec3(0,0,0), m_testLook = Vec3(0,0,0);
	int m_testStrafe = 0, m_strafeSide = 1;
	float m_nextStrafe = 0;
	bool m_running = false;
	bool m_verbose = false;
	bool m_fallbackGiven = false;
	bool m_retreating = false;
	State m_state = State::SPAWNING;
	DecisionCommit m_commit;              // DS-043 P1: one state change per decision serial
	MoveCommit m_move;                    // DS-043 P1: hold a destination inside one state
	DecisionOwner m_moveOwner = DecisionOwner::Arbiter;
	float m_now = 0, m_tick = 0, m_stateTime = 0, m_weaponSearchStarted = 0, m_nextSearch = 0, m_deadTime = 0;
	bool m_psReviveLogged = false;   // DS-043: PS revive wave owns the respawn
	float m_nextTelemetry = 0;
    Vec3 m_trackedAim=Vec3(0,0,0);
    EntityId m_trackedTarget=0;
    float m_trackedSelection=-1;
	EntityId m_weaponTarget = 0;
	Vec3 m_patrolGoal = Vec3(0,0,0);
	float m_patrolUntil = 0, m_blockedSince = 0, m_chaseBlockedSince = 0, m_shotBlockedSince = 0;
	// Path following on the shared BotNav graph.
	Vec3 SteerCorners(NavMeshCore& mesh, const Vec3& feet); // wb_bot_corners v2
	Vec3 Steer(const Vec3& feet, const Vec3& goal, int squadTarget = 0);
	std::vector<Vec3> m_path;
	bool m_meshPathActive = false; // m_path came from the Detour navmesh
	size_t m_pathIndex = 0;
	size_t m_cornerFor = size_t(-1); CornerPlan m_cornerPlan; Vec3 m_pathStart = Vec3(0, 0, 0); bool m_cornerSlow = false; // wb_bot_corners v2
	std::vector<NavPathLink> m_pathLinks; // C-036: links on m_path (corner = take-off index)
	BotJumpLink m_link;
	NavPathLink m_linkNow;
	void ApplyLinkExecutor(CPlayer& actor);
	// DS-107: native ladder edge (wb_bot_ladder). The policy is pure; the adapter performs the native calls.
	BotLadder m_ladder;
	NavPathLink m_ladderNow;
	unsigned long long m_ladderAvoidRef = 0; float m_ladderAvoidUntil = 0.f;   // SPEC-009: personal avoidance after a failure
	unsigned long long m_jumpAvoidRef = 0; float m_jumpAvoidUntil = 0.f;       // Codex 15.11 #52: same rule for jump links
	unsigned m_navTopology = 0;   // mesh TopologyVersion this bot's path was planned on (replan after a ban/unban)
	bool LadderAvoidActive() const;
	LadderBanDecision SharedLinkFailure(NavMeshCore& mesh, unsigned long long ref);   // owner 15.11: keeps the only exit
	void ReleaseLadderBans();
	bool m_ladderNativeLocked = false;
	bool m_ladderCancelPending = false; // ResetLife saw an active climb; next Update clears native mode
	bool ApplyLadderExecutor(CPlayer& actor);
	LadderTraffic LadderAhead(CPlayer& actor, const NavPathLink& link, bool attached) const;
	bool UpdateLadderQueue(CPlayer& actor,const NavPathLink& l,const Vec3& a,const Vec3& feet,float dist2); // SPEC-006a
	unsigned long long m_subQueueRef=0; float m_subQueueSince=0, m_subQueueCooldown=0, m_subQueueAt=-1e9f; int m_subQueueSlot=-1; bool m_subQueueStanding=false;
	void UpdateLadder(CPlayer& actor, float dt);
	void CancelLadder(CPlayer& actor, const char* why, bool ban);
	BotVantage m_vantage;            // owner 25.10 sniper spots (wb_bot_vantage)
	// wb_bot_tactics (BotTactics.h): angle hold from cover, jump-strafe, loot after a kill
	BotAngleHold m_hold;
	BotTraits m_traits;
	ENanoMode m_lastSuitRequest = NANOMODE_DEFENSE;   // T-1 step 1: INTENT WHY log on change
	EntityId m_upgradeTracked = 0; float m_upgradeBest = 1e9f, m_upgradeBestAt = 0, m_upgradePathSig = 0;   // weapon-goal progress              // T-8 character traits (presets per skill/style + per-bot jitter)
	BotJumpStrafe m_jumpStrafe;
	EntityId m_lastFightTarget = 0;
	Vec3 m_lastFightPos = Vec3(0,0,0), m_lootPos = Vec3(0,0,0);
	float m_lootUntil = 0;
	void UpdateLauncher(CPlayer& actor,IActor* enemy);
	bool UpdateTankHunt(CPlayer& actor,float decisionTime);
	bool UpdateHoldAngle(BotInstance& bot,CPlayer& actor,const Vec3& threat,float distance,float desiredRange,float decisionTime);
	bool UpdateVantage(CPlayer& actor,const Vec3& feet,float decisionTime);
	// typical fight distance for judging pickups: Marksmen with wb_bot_vantage think at sniper range
	float PickupRange() const;
	const NavPathLink* LinkAtCorner(size_t corner) const
	{ for (const NavPathLink& l : m_pathLinks) if (size_t(l.corner)==corner) return &l; return nullptr; }
	TrafficRetry m_trafficRetry;
	Vec3 m_pathGoal = Vec3(0,0,0);
	float m_nextRepath = 0, m_minRepath = 0;
	// Movement abilities and weapon upgrades.
	void TravelGait(float distance);
	float Rand01();
	unsigned m_rng = 1;
	bool m_speedTravel = false;
	float m_withdrawUntil=0, m_nextWithdraw=0, m_nextWithdrawPick=0;
	Vec3 m_withdrawCover=Vec3(0,0,0);
	bool m_withdrawCoverValid=false;
	int m_psHoldTarget=0; HoldTimer m_psHoldTimer; HoldHistory m_psHoldHistory; Vec3 m_psHoldPos{0,0,0}; bool m_psHoldHas=false, m_psHoldCapture=false, m_psHoldBack=false; float m_psHoldDir[2]={1,0}; // SPEC-005b
	int m_psOrderKind=-1; bool m_psFight=false; float m_psSeenMark=0;   // SPEC-005 commander task (UpdatePSSquad)
	BotPSCapture m_psCapture; std::vector<PsCapturePoint> m_psPoints; float m_nextPsCapture=0; int m_psTarget=0; bool m_psBought=false; int m_psBuys=0; float m_nextAliveBuy=0, m_lifeStartedAt=0; float m_nextDoorUse=0, m_nextVehicle=0; std::unordered_map<EntityId,float> m_doorUsed;
	float m_nextTravelJump = 0, m_nextDodge = 0, m_lastHitSeen = 0, m_nextUpgradeSearch = 0;
	EntityId m_upgradeTarget = 0;
	float m_upgradeSince = 0;
	// Items that could not be reached/picked recently: skipped for a while.
	struct BadItem { EntityId id; float until; };
	BadItem m_badItems[8] = {};
	bool IsBadItem(EntityId id) const;
	void MarkBadItem(EntityId id);
	bool m_stuckReported = false;
	bool m_detour = false;
	unsigned m_life = 0, m_patrolStep = 0;
	IEntityClass* m_previousWeaponClass = nullptr;
	BotProfile m_profile;
	int m_number = 0;
    unsigned m_decisionSerial=0;
    EntityId m_actorId=0;
	float m_phase = 0;
	BotLocomotion m_locomotion;
	BotCombat m_combat;
};
}
