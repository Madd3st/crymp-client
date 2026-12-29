#pragma once
#include "CryCommon/CryMath/Cry_Math.h"
#include "CryCommon/CryAISystem/IAgent.h"
#include "CryCommon/CryCore/CrySizer.h"
struct IGameFramework;
#include "CryGame/Actors/Player/NanoSuit.h"

namespace WarsBots
{
enum class BotGait { Walk, Run, Sprint };
enum class BotJump { None, Normal, Strength };
enum class BotCombatIntent { None, Aim, Fire };

// A value describing a decision; no physics or entity mutations here.
struct BotIntent
{
	bool move = false;
	// Diagnostic context for the current squad decision only (reset with the intent).
	const char* psAction = nullptr;
	Vec3 psGoal = Vec3(0,0,0);
	int psOwner = -1;
	bool strafe = false; // Face aim independently of world-space movement.
	Vec3 destination = Vec3(0,0,0), aim = Vec3(0,0,0);
	BotGait gait = BotGait::Run;
	BotJump jump = BotJump::None;
	EStance stance = STANCE_STAND;
	ENanoMode suitMode = NANOMODE_DEFENSE;
	BotCombatIntent combat = BotCombatIntent::None;
	bool linkJump = false; // C-036: jump on a baked navmesh link (arc checked offline) - skip the local JumpSpace probe
	float linkProbe = 0.f; // positive only on a directed Strength take-off leg
	bool unstickStrength = false; // SPEC-004 Strength exit step: keep the Strength suit (no policy override); JumpSpace still checked
	bool unstickClimb = false;    // SPEC-004 Jump/Strength exit steps: JumpSpace accepts an uphill landing on a slope
	bool meshPath = false;
	bool trapStep = false; // validated TRAP4 leg, never a jump or ordinary avoidance
	bool swimToBoard = false; // direct approach to a boat, independent of the cached objective path
	bool queueAlign = false; // short step in from the edge, never steer away from the deck
	bool swimDown = false;        // SPEC-006a p. 4: native swim descent (ACTION_CROUCH) while swimming out under a hull
	bool swimUp = false;          // SPEC-006a p. 4 (Codex #41): native controlled ascent (ACTION_JUMP) once the sky is open
	float arrive = 0.8f; // BotMovement stops this close to destination; corner following (wb_bot_corners) owns arrival
	// T-1: source line (BotBrain.cpp) of the last write per channel this tick; 0 = default
	struct Why { short suitMode = 0, jump = 0, gait = 0, aim = 0, move = 0; } why; // destination is a Detour corner (wb_bot_navmesh): stairs are walkable, skip the knee ray
	void MoveTo(const Vec3& point, const Vec3& look, bool boardingSwim=false) { move = true; destination = point; aim = look; swimToBoard=boardingSwim; queueAlign=false; }
	void AimAt(const Vec3& look) { move = false; aim = look; combat = BotCombatIntent::Aim; }
};
}
