// DS-048 #3: engine side of the PS-1 capture goal. Supplies the live capture points (entity id, owner team,
// value, position) to the engine-free BotPSCapture planner.
#pragma once
#include "CryGame/Bots/BotPSCapture.h"
#include "CryGame/Bots/BotNavMeshCore.h"
#include "CryCommon/CryMath/Cry_Math.h"
#include <vector>

class CGameRules;

namespace WarsBots {
struct TeamOrder;
// Mark an existing slot even when death and wave both fall between roster polls.
void PSOrderDeath(unsigned actor, int team);
// Spawn group for a dead bot: its team's captured bunker when the walk to its order target is shorter than from the base,
// else the team base. 0: no base group.
unsigned PSForwardSpawn(unsigned actor, int team, CGameRules& rules);
// SPEC-005 stage 1 (wb_bot_ps_squads 1): the commander task of this bot, or null (dead, not in a team, no navmesh).
// Ticks the team commander (4 Hz, plans every 5 s and on events); BotPSCapture.cpp.
const TeamOrder* PSTeamOrder(unsigned actor, int team, CGameRules& rules);
// Nearest living teammate that attacks the same target.
bool PSPartner(unsigned actor, int team, int target, const Vec3& from, Vec3& at);
// SPEC-005b (wb_bot_ps_hold 1): what a defender of `target` (owned by `team`) needs from the commander.
struct PsHoldInfo
{
	bool approach = false; float ax = 0, ay = 0, az = 0;   // nearest enemy point by cached path, else the enemy base
	bool contested = false;                                 // a living enemy is inside the native capture area
};
bool PSReserveBase(int team, float* out);
bool PSBothTeamsInside(int target);
bool PSInsideCapture(const PsCapturePoint& point, const Vec3& pos);
bool PSHoldInfo(int team, int target, PsHoldInfo& out);
// Defender positions of the team (p. 3 spacing): claim/clear this bot's position, read the others'.
void PSHoldClaim(int team, unsigned bot, const float* pos);
void PSHoldOthers(int team, unsigned bot, std::vector<float>& xyz);
void PSCaptureSnapshot(std::vector<PsCapturePoint>& out, CGameRules& rules,const float* from, const NavQueryBounds* startBounds = nullptr);
}
