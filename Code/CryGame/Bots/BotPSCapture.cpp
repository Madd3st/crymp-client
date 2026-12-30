// DS-048 #3: PS-1 capture goal data. Caches the capturable entities once per level (class, index, capture time,
// destination) and refreshes only their owner team, which changes during the match.
//
// DS-072: Properties.captureAreaId is a LOCAL area number (1), not an entity id. The linked shape is found from the
// level's mission_mission0.xml: an AreaShape entity whose <Area Id> equals captureAreaId AND whose <Entities> list
// contains this capturable entity id. Several shapes may bind one factory (Shore 344 -> 323+330). The destination is
// the most interior sample of the live native area that is on the navmesh; the entity pivot is never a destination.
#include "PortIncludes.h"
#include "CryGame/Bots/BotPSCaptureRuntime.h"
#include "CryGame/Bots/BotCaptureArea.h"
#include "CryGame/Bots/BotNavMesh.h"
#include "CryGame/Bots/BotNavMeshCore.h"
#include "CryGame/Bots/BotLog.h"
#include "CryGame/Bots/BotConfig.h"
#include "CryGame/Bots/BotTeamOrders.h"
#include "CryGame/Bots/BotStickyOrders.h"
#include "CryGame/Bots/BotManager.h"
#include "CryGame/Bots/BotInstance.h"
#include "CryGame/Actors/Actor.h"
#include "CryGame/Game.h"
#include "CryGame/GameRules.h"
#include "CryCommon/CryAction/ILevelSystem.h"
#include "CryCommon/CryAction/IActorSystem.h"
#include "CryCommon/CryAction/IItemSystem.h"
#include "CryCommon/CryEntitySystem/IEntityProxy.h"
#include "CryCommon/CryEntitySystem/IEntitySystem.h"
#include "CryCommon/CryScriptSystem/IScriptSystem.h"
#include "CryCommon/CrySystem/ISystem.h"
#include "CryCommon/CrySystem/IXml.h"
#include <algorithm>
#include <chrono>
#include <map>
#include <set>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <string>
#include <vector>

namespace WarsBots {
namespace {

struct AreaShapeInfo
{
 int entityId=0,localId=0;
 Vec3 pos=Vec3(0,0,0);
 std::vector<int> targets;
};

const std::vector<AreaShapeInfo>& LevelAreaShapes()
{
 static std::string cachedLevel;
 static std::vector<AreaShapeInfo> shapes;
 if(!g_pGame||!g_pGame->GetIGameFramework()||!gEnv||!gEnv->pSystem)return shapes;
 ILevel* level=g_pGame->GetIGameFramework()->GetILevelSystem()->GetCurrentLevel();
 const ILevelInfo* info=level?level->GetLevelInfo():nullptr;
 if(!info||!info->GetPath())return shapes;
 const std::string name=info->GetName()?info->GetName():"";
 if(cachedLevel==name&&!shapes.empty())return shapes;
 cachedLevel=name;shapes.clear();
 const ILevelInfo::TGameTypeInfo* mission=info->GetDefaultGameType();
 std::string file=info->GetPath();if(!file.empty()&&file.back()!='/')file+='/';
 file+=mission&&!mission->xmlFile.empty()?mission->xmlFile.c_str():"mission_mission0.xml";
 // Use the engine XML reader through mounted CryPak: no private XML grammar or absolute install path.
 XmlNodeRef root=gEnv->pSystem->LoadXmlFile(file.c_str());
 XmlNodeRef objects=root?root->findChild("Objects"):XmlNodeRef();
 if(!objects){WB_LOG(0,"[WarsBots] PS CAPTURE no mission Objects in %s.",file.c_str());return shapes;}
 for(int i=0;i<objects->getChildCount();++i){
  XmlNodeRef entity=objects->getChild(i);
  if(std::strcmp(entity->getTag(),"Entity")||std::strcmp(entity->getAttr("EntityClass"),"AreaShape"))continue;
  XmlNodeRef area=entity->findChild("Area");if(!area)continue;
  AreaShapeInfo binding;entity->getAttr("EntityId",binding.entityId);entity->getAttr("Pos",binding.pos);area->getAttr("Id",binding.localId);
  XmlNodeRef targets=area->findChild("Entities");if(!targets)continue;
  for(int j=0;j<targets->getChildCount();++j){int id=0;XmlNodeRef target=targets->getChild(j);if(!std::strcmp(target->getTag(),"Entity")&&target->getAttr("Id",id)&&id)binding.targets.push_back(id);}
  if(binding.entityId&&binding.localId&&!binding.targets.empty())shapes.push_back(std::move(binding));
 }
 WB_LOG(0,"[WarsBots] PS CAPTURE %d AreaShape bindings for %s.",int(shapes.size()),name.c_str());
 return shapes;
}

// DS-072: pick a destination inside one of the shapes bound to this capturable entity. The capturable pivot can sit
// outside the area (Shore 579 is 13.3 m away), so every sample is checked against the live native area and the world
// polygon; the most interior sample wins and a navmesh landing is preferred. No map-specific coordinates.
// wb_bot_ps_reach_dest 1 (playtest 09.11): 'anchors' are the snapped team bases; the destination is then the most
// interior sample with a path from every anchor (PickReachableCandidate), else the old most interior one. *reach says
// which: "off" (flag OFF or no anchors), "bases" or "interior_fallback".
bool AreaDestination(int capturableId, int localAreaId, Vec3& out, int& areaEntityId, const char** why,
	const std::vector<Vec3>& anchors, const char** reach, int* rank, std::vector<int>& boundAreas)
{
	*reach = "off"; *rank = 0;
	std::vector<float> candXyz, candEdge; std::vector<int> candEntity;   // only filled when anchors are given
	*why = "no_binding";
	const std::vector<AreaShapeInfo>& shapes = LevelAreaShapes();
	NavMeshCore* mesh = CurrentNavMesh();
	if(!mesh||!mesh->Ready()){*why="navmesh_unavailable";return false;}
	float bestEdge = -1.f;
	Vec3 best;
	int bestEntity = 0;
	bool matched = false;
	for (const AreaShapeInfo& s : shapes)
	{
		const CaptureShapeBinding binding = { s.entityId, s.localId, s.targets.data(), int(s.targets.size()) };
		if (!CaptureShapeBinds(binding, capturableId, localAreaId)) continue;
		matched = true;
		IEntity* e = gEnv->pEntitySystem->GetEntity(EntityId(s.entityId));
		if (!e) continue;
		const char* cls = e->GetClass() ? e->GetClass()->GetName() : nullptr;
		if (!cls || std::strcmp(cls, "AreaShape")) continue;             // stale XML entity id
		if ((e->GetWorldPos() - s.pos).GetLengthSquared() > 1.0f) continue; // map id resolved to a different entity
		IEntityAreaProxy* proxy = static_cast<IEntityAreaProxy*>(e->GetProxy(ENTITY_PROXY_AREA));
		if (!proxy || proxy->GetAreaType() != ENTITY_AREA_TYPE_SHAPE) continue;
		if (proxy->GetID() != localAreaId) continue; // cross-check the local number of the live shape
		const int n = proxy->GetPointsCount();
		const Vec3* pts = proxy->GetPoints();
		if (!pts || n < 3) continue;
		boundAreas.push_back(s.entityId);

		const Matrix34 transform=e->GetWorldTM();
		std::vector<float> poly;
		poly.reserve(size_t(n) * 2);
		float minx = 1e30f, maxx = -1e30f, miny = 1e30f, maxy = -1e30f, bottom = 1e30f, top = -1e30f;
		for (int i = 0; i < n; ++i)
		{
			const Vec3 w = transform.TransformPoint(pts[i]);
			poly.push_back(w.x); poly.push_back(w.y);
			minx = std::min(minx, w.x); maxx = std::max(maxx, w.x);
			miny = std::min(miny, w.y); maxy = std::max(maxy, w.y);
			bottom = std::min(bottom, w.z); top = std::max(top, w.z);
		}
		const float height = proxy->GetHeight();
		if (height > 0.f) top = bottom + height * transform.GetColumn2().GetLength();

		CaptureAreaPoly shape;
		shape.xy = poly.data(); shape.count = n; shape.bottom = bottom; shape.top = top;

		const float step = 1.0f;
		int samples=0;
		for (float x = minx; x <= maxx + 1e-3f && samples<250000; x += step)
		for (float y = miny; y <= maxy + 1e-3f && samples<250000; y += step)
		for (float z = bottom; z <= top + 1e-3f && samples<250000; z += step)
		{
			++samples;
			if (!CaptureAreaInside(shape, x, y, z)) continue;
			if (!proxy->IsPointWithin(Vec3(x, y, z))) continue;
			Vec3 p(x, y, z);
			if (mesh)
			{
				const float in[3] = { x, y, z }; float snap[3];
				if (!mesh->Project(in, snap)) continue; // fail closed: off-mesh interior is not a goal
				p = Vec3(snap[0], snap[1], snap[2]);
				if (!proxy->IsPointWithin(p)) continue; // the landing must still be inside the area
			}
			const float edge = CaptureAreaEdgeDistance(shape, p.x, p.y);
			if (edge > bestEdge) { bestEdge = edge; best = p; bestEntity = s.entityId; }
			if (!anchors.empty() && candEdge.size() < 20000)
			{ candXyz.push_back(p.x); candXyz.push_back(p.y); candXyz.push_back(p.z); candEdge.push_back(edge); candEntity.push_back(s.entityId); }
		}
	}
	if (!matched) return false;
	if (bestEdge < 0.f) { *why = "no_interior_sample"; return false; }
	if (bestEdge < 0.25f) { *why = "thin_area"; return false; }
	out = best;
	areaEntityId = bestEntity;
	if (!anchors.empty())
	{
		int tests = 0;
		const int pick = PickReachableCandidate(candXyz.data(), candEdge.data(), int(candEdge.size()), 0.25f, 32, 1.0f,
			[&](float x, float y, float z) {
				++tests; const float goal[3] = { x, y, z };
				for (const Vec3& a : anchors) { const float start[3] = { a.x, a.y, a.z }; if (!mesh->Reachable(start, goal)) return false; }
				return true; });
		*rank = tests;
		if (pick >= 0) { out = Vec3(candXyz[pick * 3], candXyz[pick * 3 + 1], candXyz[pick * 3 + 2]); areaEntityId = candEntity[pick]; *reach = "bases"; }
		else *reach = "interior_fallback";
	}
	return true;
}

const std::vector<PsCapturePoint>& BasePoints()
{
	static std::string levelName;
	static std::vector<PsCapturePoint> points;
	static NavMeshCore* cachedMesh=nullptr;
	static unsigned cachedTopology=0;   // Codex 15.11 #52: Reachable destinations follow link bans/unbans
	static int cachedSquads=-1;   // SPEC-005: bunkers join the targets only with wb_bot_ps_squads 1
	static int cachedReach=-1;    // wb_bot_ps_reach_dest: destinations change with the flag
	if (!g_pGame || !g_pGame->GetIGameFramework()) return points;
	ILevel* level = g_pGame->GetIGameFramework()->GetILevelSystem()->GetCurrentLevel();
	const char* name = level && level->GetLevelInfo() ? level->GetLevelInfo()->GetName() : nullptr;
	const std::string current = name ? name : "";
	NavMeshCore* mesh=CurrentNavMesh();
	const int squads=BotConfig::Get().psSquads==1?1:0;
	const int reachDest=BotConfig::Get().psReachDest==1?1:0;
	const unsigned topology=mesh?mesh->TopologyVersion():0u;
	if (current == levelName && mesh==cachedMesh && topology==cachedTopology && squads==cachedSquads && reachDest==cachedReach && !points.empty()) return points;
	cachedMesh=mesh; cachedTopology=topology; cachedSquads=squads; cachedReach=reachDest;
	levelName = current;
	points.clear();
	if (!gEnv || !gEnv->pEntitySystem) return points;

	IEntityClass* energy = gEnv->pEntitySystem->GetClassRegistry()->FindClass("AlienEnergyPoint");
	IEntityClass* factory = gEnv->pEntitySystem->GetClassRegistry()->FindClass("Factory");
	IEntityClass* spawnGroup = squads ? gEnv->pEntitySystem->GetClassRegistry()->FindClass("SpawnGroup") : nullptr;
	// wb_bot_ps_reach_dest 1: the non-capturable SpawnGroups (team bases) snapped like BuildCache does; the team id is
	// not needed here, so this works before the rules hand out the bases.
	std::vector<Vec3> anchors;
	if (reachDest && mesh && mesh->Ready())
	{
		IEntityClass* groupClass = gEnv->pEntitySystem->GetClassRegistry()->FindClass("SpawnGroup");
		IEntityItPtr bases = gEnv->pEntitySystem->GetEntityIterator();
		while (IEntity* e = bases->Next())
		{
			if (!groupClass || e->GetClass() != groupClass) continue;
			IScriptTable* table = e->GetScriptTable(); SmartScriptTable props; int capturable = 0;
			if (!table || !table->GetValue("Properties", props)) continue;
			props->GetValue("bCapturable", capturable);
			if (capturable) continue;
			const Vec3 p = e->GetWorldPos(); const float q[3] = { p.x, p.y, p.z }; float snapped[3];
			if (mesh->Project(q, snapped, 8.f, 3.f, 10.f)) anchors.push_back(Vec3(snapped[0], snapped[1], snapped[2]));
		}
		WB_LOG(0, "[WarsBots] PS CAPTURE reach_dest bases=%d.", int(anchors.size()));
	}
	IEntityItPtr it = gEnv->pEntitySystem->GetEntityIterator();
	while (IEntity* entity = it->Next())
	{
		IEntityClass* cls = entity->GetClass();
		const bool isEnergy = cls && cls == energy;
		const bool isFactory = cls && cls == factory;
		const bool isBunker = cls && spawnGroup && cls == spawnGroup;   // SpawnGroup.lua:149 MakeCapturable, bCapturable below
		if (!isEnergy && !isFactory && !isBunker) continue;
		IScriptTable* table = entity->GetScriptTable();
		if (!table) continue;
		SmartScriptTable props;
		if (!table->GetValue("Properties", props)) continue;
		int capturable = 0, index = 1;
		float captureTime = 15.f;
		props->GetValue("bCapturable", capturable);
		if (!capturable) continue;
		props->GetValue("nCaptureIndex", index);
		props->GetValue("captureTime", captureTime);

		int localAreaId = 0; // local area number from the map, never an EntityId
		props->GetValue("captureAreaId", localAreaId);
		Vec3 destination(0,0,0);
		int areaEntityId = 0;
		const char* why = "no_area_id";
		const char* reach = "off"; int reachTests = 0;
		PsCapturePoint point;
		const bool validDestination=localAreaId && AreaDestination(int(entity->GetId()), localAreaId, destination, areaEntityId, &why, anchors, &reach, &reachTests, point.boundAreas);
		if (!validDestination)
		{
			WB_LOG(0, "[WarsBots] PS CAPTURE skip id=%u area=%d reason=%s.", unsigned(entity->GetId()), localAreaId, why);
			// Keep native metadata for the summary. hasDestination=false keeps this out of the planner.
		}
		point.id = int(entity->GetId());
		point.areaId = areaEntityId;
		point.areaLocalId = localAreaId;
		point.hasDestination = validDestination;
		point.validAreaGoal = validDestination;
		point.value = index > 0 ? index : 1;
		point.captureSeconds = int(captureTime);
		point.power = isEnergy;
		point.kind = isEnergy ? int(PsKind::Energy) : isBunker ? int(PsKind::Bunker) : int(PsKind::Factory);
		if (isFactory)
		{
			const char* label = nullptr;   // Shore 344 Prototype-Factory6: Properties.szName = "prototype"
			if (props->GetValue("szName", label) && label && !_stricmp(label, "prototype")) point.kind = int(PsKind::Prototype);
		}
		point.x = destination.x; point.y = destination.y; point.z = destination.z;
		if(validDestination) WB_LOG(0, "[WarsBots] PS CAPTURE dest id=%u area=%d shape=%d pos=(%.2f,%.2f,%.2f) reach=%s tests=%d.",
			unsigned(entity->GetId()), localAreaId, areaEntityId, destination.x, destination.y, destination.z, reach, reachTests);
		points.push_back(point);
	}
	WB_LOG(0, "[WarsBots] PS CAPTURE %d capturable points for %s.", int(points.size()), current.c_str());
	return points;
}

} // namespace

bool PSInsideCapture(const PsCapturePoint& point, const Vec3& pos)
{
	bool inside=false;
	point.ForEachArea([&](int id) {
		if (inside) return;
		if (IEntity* area=gEnv->pEntitySystem->GetEntity(EntityId(id)))
			if (auto* proxy=static_cast<IEntityAreaProxy*>(area->GetProxy(ENTITY_PROXY_AREA)))
				inside=proxy->IsPointWithin(pos);
	});
	return inside;
}

void PSCaptureSnapshot(std::vector<PsCapturePoint>& out, CGameRules& rules,const float* from, const NavQueryBounds* startBounds)
{
	out = BasePoints();
	NavMeshCore* mesh=CurrentNavMesh();
	for(PsCapturePoint& point:out){point.ownerTeam=rules.GetTeam(EntityId(point.id));
	 const float goal[3]={point.x,point.y,point.z};
	 if(from&&(!mesh||!mesh->Reachable(from,goal,2.6f,startBounds)))point.hasDestination=false;
	}
}


// ---------------------------------------------------------------------------------------------------------------
// SPEC-005 stage 1: team commander runtime (wb_bot_ps_squads 1). Pure planning lives in BotStickyOrders.h; here: the
// path-length cache built once per level/navmesh, ownership/energy/roster/respawn events, PS ORDER and PS OWN logs.
namespace {

float PathLength(NavMeshCore& mesh, const Vec3& a, const Vec3& b, bool& found)
{
	std::vector<float> xyz; std::vector<NavPathLink> links; const char* why = "navmesh";
	const float s[3] = {a.x, a.y, a.z}, g[3] = {b.x, b.y, b.z};
	found = mesh.FindPathLinks(s, g, xyz, links, &why, nullptr);
	if (!found) return 1e9f;
	float len = 0.f; Vec3 prev = a;
	for (size_t i = 0; i + 2 < xyz.size(); i += 3) { const Vec3 p(xyz[i], xyz[i + 1], xyz[i + 2]); len += (p - prev).GetLength(); prev = p; }
	return len;
}

struct TeamRuntime
{
	std::vector<TeamOrder> orders;
	float nextPlan = 0.f, nextCheck = 0.f;
	TeamEvent pending = TeamEvent::None;
	std::set<unsigned> roster;
	std::map<unsigned, bool> alive;
	std::map<int, bool> reach;           // last logged reachability per target (PS ORDER reason=unreachable once)
	std::map<int, float> ownedSec;       // PS OWN
	std::map<int, int> lost, recaptured;
	std::map<int, float> lastEnemy;      // D-059: last time an enemy was within 40 m of the team's point (capture counts)
	bool alarm = false;                  // wb_bot_tank_alarm
	bool tac = false;                    // D-059: a living team member has had a TACGun (native inventory, sticky for the level)
	std::map<unsigned, Vec3> holdPos;    // SPEC-005b p. 3: defender positions
};

struct Commander
{
	std::string level; NavMeshCore* mesh = nullptr; bool cacheBuilt = false; int cacheTries = 0; float nextCacheTry = 0.f;
	unsigned topology = 0;   // mesh TopologyVersion the cache was built on (Codex 15.11 #52)
	bool baseFound[3] = {false, false, false};
	Vec3 basePos[3];                                   // SPEC-005b: the team base (approach fallback)
	std::vector<PsCapturePoint> points;                // last snapshot (SPEC-005b approach/contested)
	std::map<int, int> contested;                      // target -> occupied team bits, no actor positions
	struct AreaTrace { int target, owner, inside, teams; bool hold; float at; };
	std::map<std::pair<unsigned,int>,AreaTrace> areaTrace;
	float nextHoldScan = 0.f;
	std::map<int, float> fromBase[3];                  // target -> path length from the team base (absent: no path)
	std::map<std::pair<int, int>, float> between;      // (from target, to target) -> path length (absent: no path)
	std::map<int, int> owner;                          // last seen owner per target
	TeamRuntime teams[3];
	float lastTick = 0.f, nextOwnLog = 0.f;
};

Commander& Cmd() { static Commander c; return c; }

void BuildCache(Commander& c, NavMeshCore& mesh, const std::vector<PsCapturePoint>& points, CGameRules& rules)
{
	const auto start = std::chrono::steady_clock::now();
	IEntityClass* spawnGroup = gEnv->pEntitySystem->GetClassRegistry()->FindClass("SpawnGroup");
	Vec3 base[3]; int found = 0;
	IEntityItPtr it = gEnv->pEntitySystem->GetEntityIterator();
	while (IEntity* e = it->Next())
	{
		if (!spawnGroup || e->GetClass() != spawnGroup) continue;
		IScriptTable* table = e->GetScriptTable(); SmartScriptTable props; int capturable = 0;
		if (table && table->GetValue("Properties", props)) props->GetValue("bCapturable", capturable);
		const int team = rules.GetTeam(e->GetId());
		if (capturable || team < 1 || team > 2 || c.baseFound[team]) continue;   // the team's own non-capturable base
		const Vec3 p = e->GetWorldPos(); const float q[3] = {p.x, p.y, p.z}; float snapped[3];
		if (!mesh.Project(q, snapped, 8.f, 3.f, 10.f)) { WB_LOG(0, "[WarsBots] PS ORDER cache team=%d base=%u pos=(%.1f,%.1f,%.1f) off_mesh.", team, unsigned(e->GetId()), p.x, p.y, p.z); continue; }
		base[team] = Vec3(snapped[0], snapped[1], snapped[2]); c.baseFound[team] = true; c.basePos[team] = base[team]; ++found;
		WB_LOG(0, "[WarsBots] PS ORDER cache team=%d base=%u pos=(%.1f,%.1f,%.1f) snapped=(%.1f,%.1f,%.1f).", team, unsigned(e->GetId()), p.x, p.y, p.z, snapped[0], snapped[1], snapped[2]);
	}
	int paths = 0, ok = 0;
	for (int team = 1; team <= 2; ++team)
	{
		if (!c.baseFound[team]) continue;
		int reachable = 0;
		for (const PsCapturePoint& p : points)
		{
			if (!p.hasDestination) continue;
			bool f = false; const float len = PathLength(mesh, base[team], Vec3(p.x, p.y, p.z), f); ++paths;
			if (f) { c.fromBase[team][p.id] = len; ++reachable; ++ok; }
		}
		WB_LOG(0, "[WarsBots] PS ORDER cache team=%d reachable=%d/%d from base.", team, reachable, int(points.size()));
	}
	for (const PsCapturePoint& a : points)
		for (const PsCapturePoint& b : points)
		{
			if (a.id == b.id || !a.hasDestination || !b.hasDestination) continue;
			bool f = false; const float len = PathLength(mesh, Vec3(a.x, a.y, a.z), Vec3(b.x, b.y, b.z), f); ++paths;
			if (f) { c.between[std::make_pair(a.id, b.id)] = len; ++ok; }
		}
	const float ms = std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - start).count();
	WB_LOG(0, "[WarsBots] PS ORDER cache targets=%d bases=%d paths=%d found=%d ms=%.1f.", int(points.size()), found, paths, ok, ms);
	// Base teams are set by the rules at match start; retry a few times if one base was not found yet.
	c.cacheBuilt = found == 2 || ++c.cacheTries >= 6;
}

// SPEC-005b (wb_bot_ps_hold 1), 2 Hz: which owned points have a living enemy inside their native capture area (p. 7,
// the native capture needs presence). TAC per team comes from D059Scan (D-059, PS ORDER tac).
void HoldScan(Commander& c, CGameRules& rules, float now)
{
	c.nextHoldScan = now + 0.5f;
	c.contested.clear();
	IActorSystem* actors = g_pGame->GetIGameFramework()->GetIActorSystem();
	if (!actors) return;
	struct Live { unsigned id; int team; Vec3 p; };
	std::vector<Live> live;
	IActorIteratorPtr it = actors->CreateActorIterator();
	while (IActor* a = it->Next())
	{
		if (!a || a->GetHealth() <= 0 || !a->GetEntity()) continue;
		const int team = rules.GetTeam(a->GetEntityId());
		if (team < 1 || team > 2) continue;
		live.push_back(Live{unsigned(a->GetEntityId()), team, a->GetEntity()->GetWorldPos()});
	}
	const bool trace=BotConfig::Get().pathTrace==1;
	struct Reading { unsigned actor; int shape, inside; bool hold; };
	std::vector<Reading> readings;
	for (const PsCapturePoint& p : c.points)
	{
		readings.clear();
		int teams=0;
		p.ForEachArea([&](int id) {
			IEntity* area = gEnv->pEntitySystem->GetEntity(EntityId(id));
			auto* proxy = area ? static_cast<IEntityAreaProxy*>(area->GetProxy(ENTITY_PROXY_AREA)) : nullptr;
			for (const Live& l : live)
			{
				const int inside=proxy ? int(proxy->IsPointWithin(l.p)) : -1;
				if (inside==1) teams |= 1 << (l.team - 1);
				if (!trace) continue;
				const TeamOrder* order=TeamOrdersDetail::FindPrev(c.teams[l.team].orders,l.id);
				if (order && order->target==p.id)
					readings.push_back({l.id,id,inside,order->hold});
			}
		});
		if (teams) c.contested[p.id]=teams;
		// Record per-shape transitions, plus a heartbeat for missing log detection.
		// The combined team mask is shared. No enemy position reaches a bot.
		for (const auto& r : readings)
		{
			auto& last=c.areaTrace[{r.actor,r.shape}];
			if (last.target==p.id && last.owner==p.ownerTeam && last.inside==r.inside &&
				last.teams==teams && last.hold==r.hold && now-last.at<5.f) continue;
			last={p.id,p.ownerTeam,r.inside,teams,r.hold,now};
			WB_LOG(2,"[WarsBots] PS AREA actor=%u target=%d role=%s shape=%d inside=%d owner=%d teams=%d",
				r.actor,p.id,r.hold?"hold":"capture",r.shape,r.inside,p.ownerTeam,teams);
		}
	}
}

// D-059 (wb_bot_ps_hold 1), 4 Hz: an enemy (bot or player, alive, team 1/2) within 40 m of a team's point, and the
// native TAC signal - a living team member with a TACGun in the inventory (bought at the prototype or picked up),
// sticky for the level (TeamRuntime is reset with the level).
void D059Scan(Commander& c, CGameRules& rules, const std::vector<PsCapturePoint>& points, float now)
{
	std::vector<std::pair<int, Vec3>> alive;
	IActorIteratorPtr actors = g_pGame->GetIGameFramework()->GetIActorSystem()->CreateActorIterator();
	while (IActor* a = actors->Next())
	{
		if (a->GetHealth() <= 0 || !a->GetEntity()) continue;
		const int t = rules.GetTeam(a->GetEntityId());
		if (t != 1 && t != 2) continue;
		alive.push_back(std::make_pair(t, a->GetEntity()->GetWorldPos()));
		IInventory* inv = a->GetInventory();
		if (!c.teams[t].tac && inv && inv->GetCountOfClass("TACGun") > 0)
		{
			c.teams[t].tac = true;
			WB_LOG(1, "[WarsBots] PS ORDER tac team=%d by=%u t=%.1f.", t, unsigned(a->GetEntityId()), now);
		}
	}
	for (const PsCapturePoint& p : points)
	{
		if (p.ownerTeam < 1 || p.ownerTeam > 2 || !p.hasDestination) continue;
		const Vec3 at(p.x, p.y, p.z);
		for (const auto& a : alive)
			if (a.first != p.ownerTeam && (a.second - at).GetLengthSquared() < 40.f * 40.f) { c.teams[p.ownerTeam].lastEnemy[p.id] = now; break; }
	}
}

// The commander config of one team plan: TAC from D059Scan.
TeamPlanConfig PlanConfig(const TeamRuntime& tr)
{
	TeamPlanConfig cfg;
	cfg.teamHasTac = tr.tac;
	cfg.tankAlarm = tr.alarm;
	return cfg;
}

// The same numbers the HUD shows both teams (GetTeamStatus); the game announces 90 and 100 energy to everybody.
bool EnemyTankNear(CGameRules& rules, int team, const std::vector<TeamTarget>& targets)
{
	const int enemy = 3 - team;
	const TSynchedKey key = TSynchedKey(300 + enemy);
	float power = 0.f;
	if (rules.GetSynchedGlobalValueType(key) == SynchedValueType::Int) { int p = 0; rules.GetSynchedGlobalValue(key, p); power = float(p); }
	else rules.GetSynchedGlobalValue(key, power);
	return TankAlarm(targets, team, power);
}

// Use the same native area as capture, both for guard handover and the order timeout.
bool InsideOrderedArea(const Vec3& pos, int team, const TeamOrder* previous,
                       const std::vector<PsCapturePoint>& points, bool teamHasTac)
{
	if (!previous || previous->hold || previous->kind == PsKind::Spawn) return false;
	for (const PsCapturePoint& p : points)
	{
		if (p.id != previous->target || !p.areaId) continue;
		const bool handover = p.ownerTeam == team;
		if (handover && (teamHasTac || previous->kind != PsKind::Prototype)) return false;
		const bool inside = PSInsideCapture(p,pos);
		if (handover)
			WB_LOG(2, "[WarsBots] PS GUARD team=%d candidate=%u target=%d inside=%d", team,
				previous->bot, p.id, int(inside));
		return inside;
	}
	return false;
}

// How far a bot is from a target. No path query: straight to the nearest known place (own base or any
// point), then the cached walk from there. Unknown bot or no cached walk: huge, the planner falls back to TeamTarget::path.
float TravelCost(const Commander& c, int team, const std::vector<PsCapturePoint>& points, const std::map<unsigned, Vec3>& where,
	unsigned bot, int target)
{
	const auto pos = where.find(bot);
	if (pos == where.end()) return 1e9f;
	float best = 1e9f, nearest = 1e9f;
	auto from = [&](const Vec3& anchor, float walk)
	{
		const float d = (anchor - pos->second).GetLength();
		if (d < nearest) { nearest = d; best = d + walk; }
	};
	const auto base = c.fromBase[team].find(target);
	if (c.baseFound[team] && base != c.fromBase[team].end()) from(c.basePos[team], base->second);
	for (const PsCapturePoint& p : points)
	{
		if (!p.hasDestination) continue;
		const auto walk = c.between.find(std::make_pair(p.id, target));
		if (p.id == target) from(Vec3(p.x, p.y, p.z), 0.f);
		else if (walk != c.between.end()) from(Vec3(p.x, p.y, p.z), walk->second);
	}
	return best;
}

bool Tick(Commander& c, CGameRules& rules, float now, int respawnTeam)
{
	ILevel* level = g_pGame->GetIGameFramework()->GetILevelSystem()->GetCurrentLevel();
	const char* name = level && level->GetLevelInfo() ? level->GetLevelInfo()->GetName() : "";
	NavMeshCore* mesh = CurrentNavMesh();
	if (c.level != (name ? name : "") || c.mesh != mesh || now < c.lastTick - 1.f)
	{
		c = Commander(); c.level = name ? name : ""; c.mesh = mesh;   // new level, navmesh or a restarted clock
	}
	if (!mesh || !mesh->Ready()) return false;
	// A living caller with a frozen slot needs the wave's plan before its first decision.
	if (!respawnTeam && c.lastTick > 0.f && now - c.lastTick < 0.25f) return true;
	const float dt = c.lastTick > 0.f ? std::min(now - c.lastTick, 1.f) : 0.f;
	c.lastTick = now;
	std::vector<PsCapturePoint> points;
	PSCaptureSnapshot(points, rules, nullptr);
	if (c.cacheBuilt && c.topology != mesh->TopologyVersion())
	{   // Codex 15.11 #52: a link ban/unban on the same mesh changed reachability; the old fromBase/between are stale
		WB_LOG(0, "[WarsBots] PS ORDER cache topology %u -> %u, rebuild.", c.topology, mesh->TopologyVersion());
		c.cacheBuilt = false; c.cacheTries = 0; c.nextCacheTry = now;
	}
	if (!c.cacheBuilt && now >= c.nextCacheTry)
	{
		c.nextCacheTry = now + 10.f;
		c.topology = mesh->TopologyVersion();
		for (int team = 0; team < 3; ++team) { c.baseFound[team] = false; c.fromBase[team].clear(); }
		c.between.clear();
		BuildCache(c, *mesh, points, rules);
	}

	c.points = points;
	if (BotConfig::Get().psHold == 1 && now >= c.nextHoldScan) HoldScan(c, rules, now);

	// ownership events and PS OWN bookkeeping
	for (const PsCapturePoint& p : points)
	{
		auto o = c.owner.find(p.id);
		const int was = o == c.owner.end() ? -1 : o->second;
		if (was != p.ownerTeam && BotConfig::Get().pathTrace == 1)
			WB_LOG(2, "[WarsBots] PS OWNER target=%d previous=%d owner=%d", p.id, was, p.ownerTeam);
		if (was >= 0 && was != p.ownerTeam)
		{
			for (int team = 1; team <= 2; ++team)
			{
				if (p.ownerTeam == team) { c.teams[team].pending = StrongerEvent(c.teams[team].pending, TeamEvent::Captured); if (c.teams[team].lost[p.id] > 0) ++c.teams[team].recaptured[p.id]; c.teams[team].lastEnemy[p.id] = now; }
				if (was == team) { c.teams[team].pending = StrongerEvent(c.teams[team].pending, TeamEvent::Lost); ++c.teams[team].lost[p.id]; }
			}
		}
		c.owner[p.id] = p.ownerTeam;
		if (p.ownerTeam >= 1 && p.ownerTeam <= 2) c.teams[p.ownerTeam].ownedSec[p.id] += dt;
	}
	if (now >= c.nextOwnLog)
	{
		if (c.nextOwnLog > 0.f)
			for (int team = 1; team <= 2; ++team)
				for (const PsCapturePoint& p : points)
					WB_LOG(1, "[WarsBots] PS OWN team=%d target=%d kind=%s owned=%.0f lost=%d recaptured=%d t=%.0f.", team, p.id, PsKindName(PsKind(p.kind)),
						c.teams[team].ownedSec[p.id], c.teams[team].lost[p.id], c.teams[team].recaptured[p.id], now);
		c.nextOwnLog = now + 60.f;
	}

	D059Scan(c, rules, points, now);

	for (int team = 1; team <= 2; ++team)
	{
		TeamRuntime& tr = c.teams[team];
		if (team != respawnTeam && now < tr.nextCheck && tr.pending == TeamEvent::None) continue;
		tr.nextCheck = now + 0.5f;
		// targets with cache reachability: from the base, or from one of the team's own points
		std::vector<TeamTarget> targets;
		for (const PsCapturePoint& p : points)
		{
			TeamTarget t; t.id = p.id; t.kind = PsKind(p.kind); t.owner = p.ownerTeam;
			{ auto e = tr.lastEnemy.find(p.id); if (e != tr.lastEnemy.end()) t.quiet = now - e->second; }   // D-059
			auto b = c.fromBase[team].find(p.id);
			if (p.hasDestination && b != c.fromBase[team].end()) { t.reachable = true; t.path = b->second; }
			for (const PsCapturePoint& own : points)
			{
				if (!p.hasDestination || own.ownerTeam != team || own.id == p.id) continue;
				auto w = c.between.find(std::make_pair(own.id, p.id));
				if (w != c.between.end()) { t.reachable = true; t.path = std::min(t.path, w->second); }
			}
			if (p.ownerTeam == team && p.hasDestination) t.reachable = true;   // the team got there: it can defend it
			auto r = tr.reach.find(p.id);
			if (r == tr.reach.end() || r->second != t.reachable)
			{
				if (!t.reachable) WB_LOG(1, "[WarsBots] PS ORDER team=%d target=%d kind=%s reason=unreachable.", team, p.id, PsKindName(t.kind));
				if (r != tr.reach.end() && !t.reachable) tr.pending = StrongerEvent(tr.pending, TeamEvent::Unreachable);
				tr.reach[p.id] = t.reachable;
			}
			targets.push_back(t);
		}
		// the team's bots: AI running, alive or waiting for the respawn; respawn and roster events
		std::vector<TeamBot> bots; std::set<unsigned> roster; std::map<unsigned, Vec3> where;
		const auto* tank = g_pGame->GetBotManager().TankPlan(team);
		// A fixed factory has no capture area. Only its own team can defend it.
		if (tank && tank->fallback && tank->crew)
			targets.push_back({int(tank->factory),PsKind::Prototype,team,true});
		g_pGame->GetBotManager().ForEachBot([&](const BotInstance& inst)
		{
			CActor* a = inst.GetActor();
			if (!a || !inst.AIEnabled() || rules.GetTeam(a->GetEntityId()) != team) return;
			const unsigned id = unsigned(a->GetEntityId());
			const bool isAlive = a->GetHealth() > 0;
			const auto was = tr.alive.find(id);
			const bool respawned = isAlive && was != tr.alive.end() && !was->second;
			tr.alive[id] = isAlive;
			if (!isAlive || respawned) tr.holdPos.erase(id); // keep the order slot, release the physical position
			// audit 14.11 p. 2: the roster is the team's members, alive or dead. A death is no Roster event and the dead
			// bot keeps its slot in the plan, so only that bot is replanned (on its respawn)
			roster.insert(id);
			TeamBot b; b.id = id; b.skill = int(inst.Profile().skill); b.respawned = respawned; b.alive = isAlive;
			b.tankGuard = tank ? tank->Guard(id) : 0;
			const auto* prev = TeamOrdersDetail::FindPrev(tr.orders, id);
			if (b.tankGuard && (!prev || !prev->hold || prev->target != b.tankGuard)) tr.nextPlan = 0;
			b.riding = isAlive && !respawned && BotConfig::Get().psVehicles == 1 && a->GetLinkedVehicle() != nullptr;
			if (isAlive && a->GetEntity()) where[id] = a->GetEntity()->GetWorldPos();
			bots.push_back(b);
		});
		bool anyRespawn = false; for (const TeamBot& b : bots) anyRespawn |= b.respawned;
		if (roster != tr.roster && !tr.roster.empty()) tr.pending = StrongerEvent(tr.pending, TeamEvent::Roster);
		tr.roster = roster;
		for (auto h = tr.holdPos.begin(); h != tr.holdPos.end();) h = roster.count(h->first) ? std::next(h) : tr.holdPos.erase(h);
		if (now < tr.nextPlan && tr.pending == TeamEvent::None && !anyRespawn) continue;
		tr.nextPlan = now + 5.f;
		const bool alarm = BotConfig::Get().tankAlarm == 1 && EnemyTankNear(rules, team, targets);
		if (alarm != tr.alarm) WB_LOG(1, "[WarsBots] PS ALARM team=%d on=%d t=%.1f.", team, alarm ? 1 : 0, now);
		tr.alarm = alarm;
		for (TeamBot& b : bots)
		{
			const auto pos = where.find(b.id);
			if (pos == where.end() || b.respawned) continue;
			b.insideCapture = InsideOrderedArea(pos->second, team, TeamOrdersDetail::FindPrev(tr.orders, b.id), points, tr.tac);
		}
		std::vector<TeamOrder> next = PlanStickyOrders(targets, bots, team, now, tr.pending, tr.orders, PlanConfig(tr),
			[&](unsigned bot, int target) { return TravelCost(c, team, points, where, bot, target); });
		for (const TeamOrder& o : next)
		{
			if (o.since != now) continue;   // unchanged task: no line
			WB_LOG(1, "[WarsBots] PS ORDER team=%d bot=%u target=%d kind=%s role=%s pair=%d reason=%s t=%.1f.", team, o.bot, o.target,
				PsKindName(o.kind), o.hold ? "hold" : "capture", o.pair, o.reason, now);
		}
		tr.orders.swap(next);
		tr.pending = TeamEvent::None;
	}
	return true;
}

} // namespace

void PSOrderDeath(unsigned actor, int team)
{
	if (team < 1 || team > 2) return;
	TeamRuntime& tr = Cmd().teams[team];
	auto it = tr.alive.find(actor);
	if (it == tr.alive.end()) return;
	it->second = false;
	tr.holdPos.erase(actor);
	auto& trace=Cmd().areaTrace;
	for (auto r=trace.begin(); r!=trace.end(); )
		if (r->first.first==actor) r=trace.erase(r); else ++r;
}

const TeamOrder* PSTeamOrder(unsigned actor, int team, CGameRules& rules)
{
	if (team < 1 || team > 2 || !gEnv || !gEnv->pTimer || !g_pGame) return nullptr;
	Commander& c = Cmd();
	const TeamRuntime& tr = c.teams[team];
	const auto was = tr.alive.find(actor);
	const bool returning = was != tr.alive.end() && !was->second;
	if (!Tick(c, rules, gEnv->pTimer->GetCurrTime(), returning ? team : 0)) return nullptr;
	const auto current = tr.alive.find(actor);
	if (current == tr.alive.end() || !current->second || !tr.roster.count(actor)) return nullptr;
	for (const TeamOrder& o : tr.orders) if (o.bot == actor) return &o;
	return nullptr;
}

bool PSReserveBase(int team, float* out)
{
    const Commander& c = Cmd();
    if (team < 1 || team > 2 || !c.baseFound[team]) return false;
    const Vec3& p = c.basePos[team];
    out[0]=p.x; out[1]=p.y; out[2]=p.z;
    return true;
}

unsigned PSForwardSpawn(unsigned actor, int team, CGameRules& rules)
{
	if (team < 1 || team > 2) return 0;
	const unsigned base = unsigned(rules.GetTeamDefaultSpawnGroup(team));
	const Commander& c = Cmd();
	const TeamOrder* order = nullptr;
	for (const TeamOrder& o : c.teams[team].orders) if (o.bot == actor) { order = &o; break; }
	if (!order) return base;
	const auto home = c.fromBase[team].find(order->target);
	float best = home != c.fromBase[team].end() ? home->second : 1e9f;
	unsigned group = base;
	for (const PsCapturePoint& p : c.points)
	{
		// The owner is read live: the snapshot can be older than the capture that took the bunker away.
		if (PsKind(p.kind) != PsKind::Bunker || !p.hasDestination || rules.GetTeam(EntityId(p.id)) != team || !rules.IsSpawnGroup(EntityId(p.id))) continue;
		const auto walk = c.between.find(std::make_pair(p.id, order->target));
		const float cost = p.id == order->target ? 0.f : walk != c.between.end() ? walk->second : 1e9f;
		if (cost < best) { best = cost; group = unsigned(p.id); }
	}
	return group;
}

bool PSBothTeamsInside(int target)
{
    const auto& occupied = Cmd().contested;
    auto it = occupied.find(target);
    return it != occupied.end() && it->second == 3;
}

bool PSHoldInfo(int team, int target, PsHoldInfo& out)
{
	out = PsHoldInfo();
	if (team < 1 || team > 2) return false;
	Commander& c = Cmd();
	const PsCapturePoint* self = nullptr;
	for (const PsCapturePoint& p : c.points) if (p.id == target) { self = &p; break; }
	if (!self) return false;
	const int enemy = 3 - team;
	float best = 1e9f;
	for (const PsCapturePoint& p : c.points)   // nearest enemy point by cached path
	{
		if (p.id == target || p.ownerTeam != enemy || !p.hasDestination) continue;
		auto w = c.between.find(std::make_pair(target, p.id));
		if (w != c.between.end() && w->second < best) { best = w->second; out.approach = true; out.ax = p.x; out.ay = p.y; out.az = p.z; }
	}
	if (!out.approach && c.baseFound[enemy]) { out.approach = true; out.ax = c.basePos[enemy].x; out.ay = c.basePos[enemy].y; out.az = c.basePos[enemy].z; }
	auto k = c.contested.find(target);
	out.contested = k != c.contested.end() && (k->second & (1 << (enemy - 1))) != 0;
	return true;
}

void PSHoldClaim(int team, unsigned bot, const float* pos)
{
	if (team < 1 || team > 2) return;
	std::map<unsigned, Vec3>& m = Cmd().teams[team].holdPos;
	if (pos) m[bot] = Vec3(pos[0], pos[1], pos[2]); else m.erase(bot);
}

void PSHoldOthers(int team, unsigned bot, std::vector<float>& xyz)
{
	xyz.clear();
	if (team < 1 || team > 2) return;
	for (const auto& h : Cmd().teams[team].holdPos)
		if (h.first != bot) { xyz.push_back(h.second.x); xyz.push_back(h.second.y); xyz.push_back(h.second.z); }
}

} // namespace WarsBots
