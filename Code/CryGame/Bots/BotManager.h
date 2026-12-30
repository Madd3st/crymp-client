// WarsBots project addition. See LICENSE.txt for SDK usage terms.
#pragma once

struct IGameFramework;
#if defined(WARSBOTS_EXPERIMENTAL_SPAWNER)
#include "CryCommon/CryAction/IGameFramework.h"
#include "CryCommon/CryAction/ILevelSystem.h"
#include "CryCommon/CryEntitySystem/IEntitySystem.h"
#include "CryGame/Bots/BotInstance.h"
#include "CryGame/Bots/BotNav.h"
#include "CryGame/Bots/BotMoveTrace.h"
#include "CryGame/Bots/BotDemoRecorder.h"
#include "CryGame/Bots/BotConfig.h"
#include "CryGame/Bots/BotProbeRunner.h"
#include "CryGame/Bots/BotRemovalPolicy.h"
#include "CryGame/Bots/BotAdmin.h"
#include "CryGame/Bots/BotPanel.h"
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

struct IConsoleCmdArgs;
struct HitInfo;
struct IWeapon;
#endif

namespace WarsBots
{
#if defined(WARSBOTS_EXPERIMENTAL_SPAWNER)
// Registry of independent bots keyed by EntityId. Owns listeners, console commands and
// lifecycle. Each BotInstance owns its own brain/combat/locomotion/suit state.
class BotManager final : public ILevelSystemListener,
                         public IEntitySystemSink,
                         public IGameFrameworkListener
{
public:
	static constexpr int kHardLimit = 16;

	void Initialize(IGameFramework* framework);
	void Shutdown();

	// Registry queries used by scoped Player/GameRules/ShotValidator hooks.
	bool Owns(EntityId id) const;
	BotInstance* Find(EntityId id) const;
	bool AIEnabled(EntityId id) const;
	bool ShouldYieldLadder(unsigned long long ref, const Vec3& a, float myDist2, int myNumber) const;
	int LadderQueueAhead(unsigned long long ref, const Vec3& a, float myDist2, int myNumber) const; // SPEC-006a
	// SPEC-004: other live bots within `radius` of p of the same non-zero team (none in IA). Returns how many are stuck; fills
	// `standing` with the positions of those stuck or standing while asking to move.
	int UnstickAllies(const Vec3& p, float radius, EntityId me, std::vector<Vec3>* standing, std::vector<Vec3>* all = nullptr) const;
	bool IsCreatingActor(const char* entityName) const;
	bool IsOwnedProjectileHit(const HitInfo& hit) const;
	void TraceHit(const char* phase, const HitInfo& hit);
    void TraceShot(EntityId weaponId, EntityId shooter, EntityId projectile);
	void TraceKill(EntityId targetId, EntityId shooterId, bool killerEventEmitted);

	bool CanRunLocalIA() const;
	bool CanRunLocalExport() const; // offline loopback, IA or PowerStruggle rules: read-only exports only
	IGameFramework* Framework() const { return m_framework; }
    BotDemoRecorder& Demo(){return m_demo;}
	const BotNav& Nav() const { return m_nav; }
	BotNav& Nav() { return m_nav; }
	int Count() const { return int(m_bots.size()); }
	// SPEC-005 commander (BotPSCapture.cpp): read-only walk over the bot instances.
	template<class F> void ForEachBot(F f) const { for (const auto& e : m_bots) if (e.second) f(*e.second); }
	int MaxBots() const;
	BotPanel& Panel() { return m_panel; }
	// Server: a "!wb ..." request of the player on this channel (BotAdmin.h). Checks the rights itself.
	void HandleAdminRequest(int channel, const char* text);
	void OnClientDisconnected(int channel) { m_adminRights.Disconnected(channel); }
	const HqTank::Plan* TankPlan(int team) const
	{
		return m_config.EarnTacTank() && team>=1 && team<=2 ? &m_tankPlans[team] : nullptr;
	}

	// Spawn point selection shared by initial spawn and revive: safe from other Player
	// bodies and level geometry; `avoid` is used only when nothing else passes.
	EntityId ChooseSpawnLocation(EntityId self, EntityId avoid, const std::vector<EntityId>* rejected=nullptr) const;

	// Called by BotInstance::Spawn so ownership is visible during IA registration.
	void Adopt(BotInstance& instance) { m_spawning = &instance; }
	struct CreationScope
	{
		CreationScope(BotManager& m, const char* name) : manager(m) { manager.m_creatingName = name; }
		~CreationScope() { manager.m_creatingName.clear(); }
		BotManager& manager;
	};

	// ILevelSystemListener
	void OnLevelNotFound(const char*) override;
	void OnLoadingStart(ILevelInfo*) override;
	void OnLoadingComplete(ILevel*) override;
	void OnLoadingError(ILevelInfo*, const char*) override;
	void OnLoadingProgress(ILevelInfo*, int) override {}
	// IEntitySystemSink
	bool OnBeforeSpawn(SEntitySpawnParams&) override { return true; }
	void OnSpawn(IEntity*, SEntitySpawnParams&) override {}
	bool OnRemove(IEntity*) override { return true; }
	void OnEvent(IEntity* entity, SEntityEvent& event) override;
	// IGameFrameworkListener
	void OnPostUpdate(float dt) override;
	void OnSaveGame(ISaveGame*) override {}
	void OnLoadGame(ILoadGame*) override;
	void OnLevelEnd(const char*) override;
	void OnActionEvent(const SActionEvent& event) override;

	// DS-047: BotLog feeds every formatted line here; ignored unless a probe scenario is running.
	void ObserveProbeLine(const char* line);

private:
	BotInstance* Add(const Vec3* position, BotSkill skill, const BotStyle* style, bool startAI, int team = 0);
	BotInstance* AddWith(const Vec3* position, const BotProfile& profile, int number, bool startAI);
	void RestoreRoster();
	void RemoveInstance(BotInstance& instance);
	void RemoveAll(const char* reason);
	void Sweep();
	void EndLevel();
	bool CanAccelerate() const;
	void ResetQATime(const char* reason);
	int FreeNumber(int team = 0) const;
	BotInstance* ByNumber(int number) const;
	BotInstance* Selected() const;
	std::vector<BotInstance*> Ordered() const;
	void List() const;
	void StatusReport();
	void UpdateProbe();                  // DS-047
	void PublishAdmin();                 // BotAdmin.h: limit, roster and rights for the panel
	static bool TeamGame();
	static bool LoopbackServer();

	static BotManager* Self();
	static void AddCommand(IConsoleCmdArgs* args);
	static void RemoveCommand(IConsoleCmdArgs* args);
	static void RemoveAllCommand(IConsoleCmdArgs* args);
	static void FillCommand(IConsoleCmdArgs* args);     // QoL: wb_fill <n> [skill] - add or remove bots to n
	static void SkillAllCommand(IConsoleCmdArgs* args); // QoL: wb_skill_all <skill> - re-add every bot at that skill
	static void RulesInfoCommand(IConsoleCmdArgs* args); // C-109: wb_rules_info
	static void MarkCommand(IConsoleCmdArgs* args);     // QoL: wb_mark [text] - owner marks a moment (client or server log)
	static void ListCommand(IConsoleCmdArgs* args);
	static void PanelCommand(IConsoleCmdArgs* args);      // client: wb_panel
	static void AdminLoginCommand(IConsoleCmdArgs* args); // client: wb_admin_login <password>
	static void StatusCommand(IConsoleCmdArgs* args);
	static void DebugCommand(IConsoleCmdArgs* args);
	static void SelectCommand(IConsoleCmdArgs* args);
	static void NavCommand(IConsoleCmdArgs* args);
    static void NavAuditCommand(IConsoleCmdArgs* args);
    static void DemoCommand(IConsoleCmdArgs* args);
    static void QATimeScaleCommand(IConsoleCmdArgs* args);
    static void GeometryExportCommand(IConsoleCmdArgs* args);
    static void NavExportCommand(IConsoleCmdArgs* args);
    static void NavExplainCommand(IConsoleCmdArgs* args);
    static void ReviveAtCommand(IConsoleCmdArgs* args);
    static void SpawnBoxCommand(IConsoleCmdArgs* args);
    static void TeleportCommand(IConsoleCmdArgs* args);
	static void ProbeItemCommand(IConsoleCmdArgs* args); // T-4 probe hook: wb_probe_item <class> x y z
    static void WatchCommand(IConsoleCmdArgs* args);
    static void WatchInfoCommand(IConsoleCmdArgs* args);
    static void WatchCheckCommand(IConsoleCmdArgs* args);
	void ResetNav() { m_nav.Reset(); }
	// Legacy single-bot test commands, now addressed to the selected bot.
	static void PSSummaryCommand(IConsoleCmdArgs* args); // DS-050 #3
	static void ProbeSpawnCommand(IConsoleCmdArgs* args);
	static void ProbeRemoveCommand(IConsoleCmdArgs* args);
	static void ProbeStatusCommand(IConsoleCmdArgs* args);
	static void ProbeReviveCommand(IConsoleCmdArgs* args);
	// DS-047: BotProbeRunner.h host.
	static void ProbeLoadCommand(IConsoleCmdArgs* args);
	static void ProbeStartCommand(IConsoleCmdArgs* args);
	static void ProbeRunCommand(IConsoleCmdArgs* args);
	static void ProbeStopCommand(IConsoleCmdArgs* args);
	static void ProbeRunnerStatusCommand(IConsoleCmdArgs* args);
	static void ProbeGoalCommand(IConsoleCmdArgs* args);
	static void BotStartCommand(IConsoleCmdArgs* args);
	static void BotStopCommand(IConsoleCmdArgs* args);
	static void BotStatusCommand(IConsoleCmdArgs* args);
	static void BotVerboseCommand(IConsoleCmdArgs* args);
	static void BotAbilityCommand(IConsoleCmdArgs* args);

	IGameFramework* m_framework = nullptr;
	bool m_initialized = false;
	bool m_levelReady = false;
    mutable bool m_spawnExcludeLogged=false;
	bool m_defaultVerbose = false;
	int m_selected = 0;
	std::string m_creatingName;
	BotInstance* m_spawning = nullptr;
	// Game-rules restart (PreGame -> InGame) resets entities: bots are re-created with the
	// same numbers/profiles after eAE_resetEnd instead of silently disappearing.
	struct RosterEntry { int number; BotProfile profile; bool ai; float firstFail = -1.f; };
	RestoreSchedule m_restoreSchedule;   // retry pacing (BotRemovalPolicy.h): reset with the clock and the level lifecycle
	std::vector<RosterEntry> m_roster;
	bool m_restorePending = false;
	std::unordered_map<EntityId, std::unique_ptr<BotInstance>> m_bots;
	float m_nextProfileLog = 0;
	static const int kFrameSamples = 1024;            // C-115 frame stats window (10 s)
	float m_frames[kFrameSamples] = {}; int m_frameCount = 0, m_frameNext = 0;
	float m_nextFrameLog = 0, m_aiSeconds = 0; int m_aiFrames = 0;
	float m_clock = 0;
	float m_nextTankPlan = 0;
	HqTank::Plan m_tankPlans[3];
	float m_gameFrames[kFrameSamples] = {};
	BotNav m_nav;
    BotMoveTrace m_moveTrace;
    BotDemoRecorder m_demo;
    BotConfig& m_config=BotConfig::Get();
	Probe::Runtime m_probe;              // DS-047
	bool m_probeGoalDone=false;
	bool m_probeObserving=false;
	float m_probeNextGoalCheck=0;
	BotPanel m_panel;
	Admin::Rights m_adminRights;
	float m_adminWait = 0;
	int m_adminSequence = 0;
};
#endif
}
