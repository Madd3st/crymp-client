#pragma once

#include <algorithm>
#include <cstring>
#include <chrono>
#include "BotConfig.h"
#include "CryGame/Bots/BotDifficulty.h"
#include "CryGame/Bots/BotThreatScan.h"
#include "CryGame/Bots/BotLog.h"
#include "CryGame/Bots/BotPace.h"
#include "CryGame/Bots/BotBrain.h"
#include "CryGame/Bots/BotCorners.h"
#include "CryGame/Bots/BotAimControl.h"
#include "CryCommon/CryAction/IMovementController.h"
#include "CryGame/Bots/BotInstance.h"
#include "CryGame/Bots/BotManager.h"
#include "CryGame/Bots/BotMatch.h"
#include "CryGame/Bots/BotWeapons.h"
#include "CryGame/Bots/BotWeaponRank.h"
#include "CryGame/Bots/BotUpgradeGate.h"
#include "CryGame/Bots/BotVehicleTarget.h"
#include "CryGame/Bots/BotDoorPath.h"
#include "CryGame/Bots/BotLootClaim.h"
#include "CryGame/Bots/BotWeaponGoal.h"
#include "CryGame/Bots/BotAuditFixes.h"
#include "CryGame/Bots/BotNavMesh.h"
#include "CryGame/Bots/BotNavMeshCore.h"
#include "CryGame/Bots/BotLadderBan.h"
#include "CryGame/Bots/BotSubSwim.h"
#include "CryGame/Bots/BotRoamFallback.h"
#include "CryGame/Bots/BotPSCaptureRuntime.h"
#include "CryGame/Bots/BotTeamOrders.h"
#include "CryGame/Bots/BotPSBuy.h"
#include "CryCommon/CryScriptSystem/IScriptSystem.h"
#include "CryCommon/CryEntitySystem/IEntityProxy.h"
#include "CryCommon/CryAction/IVehicleSystem.h"
#include "CryGame/Game.h"
#include "CryGame/GameRules.h"
#include "CryGame/Actors/Actor.h"
#include "CryGame/Actors/Player/Player.h"
#include "CryCommon/CryAction/IWeapon.h"
#include "CryCommon/CrySystem/ITimer.h"
#include <cmath>
#include <cstdlib>

// Module-specific offsets keep INTENT WHY references unique in the existing short fields.
#define WB_BRAIN_LINE short(WB_BRAIN_BASE + __LINE__)
#define WBI(field,value) (m_intent.field=(value), m_intent.why.field=WB_BRAIN_LINE)
#define WBI_MOVETO(...) (m_intent.MoveTo(__VA_ARGS__), m_intent.why.move=WB_BRAIN_LINE, m_intent.why.aim=WB_BRAIN_LINE)

namespace WarsBots
{
bool LocalShoreRange();
bool DriverAllowed(CGameRules& rules, IEntity& e, EntityId id);
bool DriveTo(IVehicle& v,const RidePoint& goal,float speed);
void NoteLiveBot(int number, bool alive, const Vec3& feet, float now);
// DS-089: bounded water start for the path/reach/ray queries of a native swimmer. Sized from the measured
// feet->native-plane offset (C147: 1.18..2.31 m), so a fixed 2.0 m box no longer loses the deep-float rows; the box
// is still bounded (WaterQueryBounds clamps to 2.8 m) and the core accepts it only on a baked water polygon. Dry
// callers (`waterMovement` false, sentinel plane, feet at/above the plane) get no bounds and keep the old box.
inline bool WaterStartBounds(const BotBlackboard& bb, float feetZ, NavQueryBounds& out)
{
	if (!bb.waterMovement || !bb.waterValid) return false;
	const float lift = bb.waterZ - feetZ;
	if (!(lift > 0.05f)) return false;
	out = WaterQueryBounds(lift);
	return true;
}
}
