#include "CryGame/Bots/BotNavMeshCore.h"
#include "CryGame/Bots/BotSniperReach.h"
#include "CryGame/Bots/BotLadder.h"
#include "CryGame/Bots/BotCornerClearance.h"
#include "DetourNavMesh.h"
#include "DetourNavMeshQuery.h"
#include "DetourCommon.h"
#include "DetourNode.h"
#include "DetourAlloc.h"
#include <cstdio>
#include <cstring>
#include <algorithm>
#include <vector>
#include <cmath>
#include <cstdlib>
#include <sstream>
#include <string>

namespace WarsBots {

namespace {
// Crysis (x, y, z) <-> Recast (x, z, -y)
inline void ToRecast(const float* c, float* r) { r[0] = c[0]; r[1] = c[2]; r[2] = -c[1]; }
inline void ToCrysis(const float* r, float* c) { c[0] = r[0]; c[1] = -r[2]; c[2] = r[1]; }

struct MsetHeader { int magic; int version; int numTiles; dtNavMeshParams params; };
struct TileHeader { dtTileRef tileRef; int dataSize; };
const int kMsetMagic = 'M' << 24 | 'S' << 16 | 'E' << 8 | 'T';
const unsigned char kWaterArea = 4; // DS-062: keep in sync with Tools/RecastBake/recast_bake.cpp
const float kWaterCost = 4.0f;      // navigable, but a land route is cheaper

float SegPointDist2D(const float* a, const float* b, const float* p)
{
	const float vx = b[0] - a[0], vy = b[1] - a[1], l2 = vx * vx + vy * vy;
	float t = l2 > 1e-6f ? ((p[0] - a[0]) * vx + (p[1] - a[1]) * vy) / l2 : 0.f;
	t = t < 0.f ? 0.f : (t > 1.f ? 1.f : t);
	const float dx = a[0] + vx * t - p[0], dy = a[1] + vy * t - p[1];
	return std::sqrt(dx * dx + dy * dy);
}
}

// SPEC-004 (D-042): the derived filter. With DT_VIRTUAL_QUERYFILTER Detour calls this getCost; without a context it
// returns the plain cost, so wb_bot_unstick 0 paths are the old paths.
class NavCostFilter : public dtQueryFilter {
public:
	const NavMeshCore* core = nullptr;
#ifdef DT_VIRTUAL_QUERYFILTER
	float getCost(const float* pa, const float* pb,
		const dtPolyRef prevRef, const dtMeshTile* prevTile, const dtPoly* prevPoly,
		const dtPolyRef curRef, const dtMeshTile* curTile, const dtPoly* curPoly,
		const dtPolyRef nextRef, const dtMeshTile* nextTile, const dtPoly* nextPoly) const override
	{
		const float base = dtQueryFilter::getCost(pa, pb, prevRef, prevTile, prevPoly, curRef, curTile, curPoly, nextRef, nextTile, nextPoly);
		if (!core || !core->CostContext()) return base;
		float a[3], b[3]; ToCrysis(pa, a); ToCrysis(pb, b);
		return base * core->SegmentCostMultiplier(a, b, curRef, curPoly && curPoly->getType() == DT_POLYTYPE_OFFMESH_CONNECTION);
	}
#endif
};

bool NavMeshCore::CostLayerAvailable()
{
#ifdef DT_VIRTUAL_QUERYFILTER
	return true;
#else
	return false;
#endif
}

float NavMeshCore::SegmentCostMultiplier(const float* a, const float* b, unsigned long long cur, bool offMesh) const
{
	const NavCostContext* c = m_cost;
	if (!c) return 1.f;
	float m = 1.f;
	if (!offMesh)   // links (jump/Strength/ladder) have their own executors: no climb or memory cost on them
	{
		if (c->climb) m *= ClimbCostMultiplier(a[0], a[1], a[2], b[0], b[1], b[2]);
		if (!m_penalty.empty())
		{
			auto it = m_penalty.find(cur);
			if (it != m_penalty.end())
				for (const PolyPenalty& p : it->second)
					if (SameDirectedTransition(p.t, a[0], a[1], a[2], b[0], b[1], b[2]))
					{   // decays with the memory clock on every query, not only when the cache is rebuilt
						const float v = c->memoryClock < 0.f ? p.value : (c->memoryClock <= p.t.at ? p.t.value :
							p.t.value * std::pow(0.5f, (c->memoryClock - p.t.at) / m_penaltyHalfLife));
						m *= 1.f + v; break;
					}
		}
		for (int i = 0; i < c->blockCount; ++i)
		{
			const NavCostBlock& k = c->blocks[i];
			if (k.until >= 0.f && c->blockNow >= k.until) continue;
			if (SegPointDist2D(a, b, k.to) > 3.f) continue;
			const TransitionPenalty t{k.from[0], k.from[1], k.from[2], k.to[0], k.to[1], k.to[2], 0.f, 0.f};
			if (SameDirectedTransition(t, a[0], a[1], a[2], b[0], b[1], b[2])) m *= k.mult;
		}
	}
	for (const unsigned long long avoid : c->avoidLinks) if (avoid && cur == avoid) m *= c->avoidMult;   // SPEC-009: also on links (off-mesh)
	for (int i = 0; i < c->pointCount; ++i)
		if (SegPointDist2D(a, b, c->points[i].p) <= c->points[i].radius) m *= c->points[i].mult;
	if (c->trodden) m *= 1.f + c->trodden->Extra(cur, c->now);
	if (c->noise > 0.f) m *= BotCostNoise(c->botSeed, cur, c->noise);
	return m;
}

void NavMeshCore::SetTransitionMemory(const TransitionMemory& memory, float clock)
{
	m_penalty.clear();
	m_penaltyHalfLife = memory.halfLife;
	if (!m_query) return;
	for (const auto& kv : memory.Items())
	{
		const TransitionPenalty& t = kv.second;
		const float value = memory.Decayed(t, clock);
		if (value < 0.02f) continue;
		const float to[3] = {t.tx, t.ty, t.tz};
		if (m_ladderMemoryFilter && NearSlowLadderStart(to)) continue;   // SPEC-006a: a ladder queue is not the place's fault
		const float pts[3][3] = {{t.fx, t.fy, t.fz}, {(t.fx + t.tx) * 0.5f, (t.fy + t.ty) * 0.5f, (t.fz + t.tz) * 0.5f}, {t.tx, t.ty, t.tz}};
		unsigned long long done[3] = {0, 0, 0};
		for (int i = 0; i < 3; ++i)
		{
			const unsigned long long ref = Nearest(pts[i], nullptr, 1.5f, 1.5f, 2.5f);
			if (!ref || ref == done[0] || ref == done[1]) continue;
			done[i] = ref;
			m_penalty[ref].push_back(PolyPenalty{t, value});
		}
	}
}

NavMeshCore::NavMeshCore() {}
NavMeshCore::~NavMeshCore() { Reset(); }

void NavMeshCore::Reset()
{
	if (m_query) { dtFreeNavMeshQuery(m_query); m_query = nullptr; }
	if (m_mesh) { dtFreeNavMesh(m_mesh); m_mesh = nullptr; }
	delete static_cast<NavCostFilter*>(m_filter); m_filter = nullptr; m_penalty.clear(); m_cost = nullptr;
	m_comp.clear(); m_components = 0; m_linkMask = 0; m_links = 0; m_reach.clear(); m_words = 0; m_linkFails.clear(); m_bannedFlags.clear(); m_linkMismatch = 0;
	m_slowLadderStarts.clear(); m_ladderMemoryFilter = false;   // SPEC-006a: never inherit another mesh's ladders (Codex #38)
}

bool NavMeshCore::LoadMemory(const unsigned char* data, size_t size, std::string* error)
{
	Reset();
	auto fail = [&](const char* why) { if (error) *error = why; Reset(); return false; };
	if (!data || size < sizeof(MsetHeader)) return fail("short file");
	MsetHeader h; std::memcpy(&h, data, sizeof h);
	if (h.magic != kMsetMagic || h.version != 1 || h.numTiles <= 0) return fail("not an MSET v1 navmesh");
	m_mesh = dtAllocNavMesh();
	if (!m_mesh || dtStatusFailed(m_mesh->init(&h.params))) return fail("navmesh init failed");
	size_t o = sizeof h;
	for (int i = 0; i < h.numTiles; ++i)
	{
		if (o + sizeof(TileHeader) > size) return fail("truncated tile header");
		TileHeader t; std::memcpy(&t, data + o, sizeof t); o += sizeof t;
		if (t.dataSize <= 0 || o + size_t(t.dataSize) > size) return fail("truncated tile data");
		unsigned char* tile = static_cast<unsigned char*>(dtAlloc(t.dataSize, DT_ALLOC_PERM));
		if (!tile) return fail("out of memory");
		std::memcpy(tile, data + o, t.dataSize); o += t.dataSize;
		if (dtStatusFailed(m_mesh->addTile(tile, t.dataSize, DT_TILE_FREE_DATA, 0, nullptr)))
		{ dtFree(tile); return fail("addTile failed (Detour version/layout mismatch?)"); }
	}
	// C145: 4096/8192 nodes exhausted on connected Shore routes; 16384 reached all three energy objectives.
	m_query = dtAllocNavMeshQuery();
	if (!m_query || dtStatusFailed(m_query->init(m_mesh, 16384))) return fail("query init failed");
	NavCostFilter* filter = new NavCostFilter();
	filter->core = this;
	m_filter = filter;
	m_filter->setExcludeFlags(0);
	m_filter->setAreaCost(kWaterArea, kWaterCost);
	for (int ti = 0; ti < m_mesh->getMaxTiles(); ++ti)
	{
		const dtMeshTile* tile = static_cast<const dtNavMesh*>(m_mesh)->getTile(ti);
		if (tile && tile->header) m_links += tile->header->offMeshConCount;
	}
	SetLinkMask(0);    // walk only until an executor enables kinds
	return true;
}

bool NavMeshCore::LoadFile(const char* path, std::string* error)
{
	FILE* f = std::fopen(path, "rb");
	if (!f) { if (error) *error = "cannot open file"; return false; }
	std::vector<unsigned char> buf;
	unsigned char chunk[1 << 16]; size_t n;
	while ((n = std::fread(chunk, 1, sizeof chunk, f)) > 0) buf.insert(buf.end(), chunk, chunk + n);
	std::fclose(f);
	return LoadMemory(buf.data(), buf.size(), error);
}

void NavMeshCore::BuildComponents()
{
	// Directed reachability (O-026 P1 + c062): strongly connected parts (iterative Tarjan over passing links), then which
	// parts each part can reach through one-way links (drops). Reachable/FindPath answer "can I get there" exactly; a DFS
	// over outgoing links was seed-order dependent, weak parts were optimistic across drops (nav fallbacks 115 -> 689).
	const unsigned short include = m_filter ? m_filter->getIncludeFlags() : 0xffff;
	auto Pass = [include](const dtPoly* p) { return (p->flags & include) != 0; };
	++m_topology;   // Codex 15.11 #52: reachability caches key on this
	m_comp.clear(); m_components = 0; m_reach.clear();
	const dtNavMesh* mesh = m_mesh;
	std::vector<dtPolyRef> refs;
	std::unordered_map<unsigned long long, int> index;
	for (int ti = 0; ti < mesh->getMaxTiles(); ++ti)
	{
		const dtMeshTile* tile = mesh->getTile(ti);
		if (!tile || !tile->header) continue;
		const dtPolyRef base = mesh->getPolyRefBase(tile);
		for (int i = 0; i < tile->header->polyCount; ++i)
			if (Pass(&tile->polys[i])) { index[base | dtPolyRef(i)] = int(refs.size()); refs.push_back(base | dtPolyRef(i)); }
	}
	const int n = int(refs.size());
	std::vector<std::vector<int>> adj(n);
	for (int i = 0; i < n; ++i)
	{
		const dtMeshTile* tile = nullptr; const dtPoly* poly = nullptr;
		if (dtStatusFailed(mesh->getTileAndPolyByRef(refs[i], &tile, &poly))) continue;
		for (unsigned int l = poly->firstLink; l != DT_NULL_LINK; l = tile->links[l].next)
		{
			auto it = index.find(tile->links[l].ref);
			if (it != index.end()) adj[i].push_back(it->second);
		}
	}
	// iterative Tarjan; SCCs come out in reverse topological order (sinks first)
	std::vector<int> num(n, -1), low(n, 0), comp(n, -1), st, edge(n, 0);
	std::vector<char> on(n, 0);
	int counter = 0;
	for (int s0 = 0; s0 < n; ++s0)
	{
		if (num[s0] >= 0) continue;
		std::vector<int> call(1, s0);
		num[s0] = low[s0] = counter++; st.push_back(s0); on[s0] = 1;
		while (!call.empty())
		{
			const int v = call.back();
			if (edge[v] < int(adj[v].size()))
			{
				const int w = adj[v][edge[v]++];
				if (num[w] < 0) { num[w] = low[w] = counter++; st.push_back(w); on[w] = 1; call.push_back(w); }
				else if (on[w] && num[w] < low[v]) low[v] = num[w];
				continue;
			}
			call.pop_back();
			if (!call.empty() && low[v] < low[call.back()]) low[call.back()] = low[v];
			if (low[v] == num[v])
			{
				const int id = m_components++;
				int w;
				do { w = st.back(); st.pop_back(); on[w] = 0; comp[w] = id; } while (w != v);
			}
		}
	}
	// reach[c] = parts reachable from part c (itself included); successors have smaller ids (already complete)
	const int words = (m_components + 63) / 64;
	m_reach.assign(size_t(m_components) * words, 0ull);
	std::vector<std::vector<int>> members(m_components);
	for (int i = 0; i < n; ++i) members[comp[i]].push_back(i);
	for (int c = 0; c < m_components; ++c)
	{
		unsigned long long* r = &m_reach[size_t(c) * words];
		r[c / 64] |= 1ull << (c % 64);
		for (int v : members[c]) for (int w : adj[v])
		{
			const int d = comp[w];
			if (d == c) continue;
			const unsigned long long* q = &m_reach[size_t(d) * words];
			for (int k = 0; k < words; ++k) r[k] |= q[k];
		}
	}
	m_words = words;
	for (int i = 0; i < n; ++i) m_comp[refs[i]] = comp[i];
}

bool NavMeshCore::PartReaches(int from, int to) const
{
	if (from < 0 || to < 0 || from >= m_components || to >= m_components) return false;
	return (m_reach[size_t(from) * m_words + to / 64] >> (to % 64)) & 1ull;
}

unsigned long long NavMeshCore::Nearest(const float* p, float* snapped, float side, float up, float down) const
{
	if (!m_query) return 0;
	float c[3]; ToRecast(p, c);
	// Detour searches a box around the centre: shift the centre so the box spans [p - down, p + up] vertically.
	const float centre[3] = {c[0], c[1] + (up - down) * 0.5f, c[2]};
	const float ext[3] = {side, (up + down) * 0.5f, side};
	dtPolyRef ref = 0; float nearest[3];
	if (dtStatusFailed(m_query->findNearestPoly(centre, ext, m_filter, &ref, nearest)) || !ref) return 0;
	if (snapped) ToCrysis(nearest, snapped);
	return ref;
}

bool NavMeshCore::Project(const float* p, float* out, float side, float up, float down, bool waterOnly) const
{
	const unsigned long long ref = Nearest(p, out, side, up, down);
	if (!ref) return false;
	return !waterOnly || IsWaterPoly(ref);
}

// DS-087: the water query box is accepted only on the baked water surface, never on a dry/stacked floor.
bool NavMeshCore::IsWaterPoly(unsigned long long ref) const
{
	const dtMeshTile* tile = nullptr; const dtPoly* poly = nullptr;
	if (!m_mesh || dtStatusFailed(m_mesh->getTileAndPolyByRef((dtPolyRef)ref, &tile, &poly)) || !poly) return false;
	return poly->getArea() == kWaterArea;
}

// DS-088/089: one start resolution for path, reachability and ray queries. No bounds = the old dry box. A native-water
// start must project to the baked water area; no ref (surface hole) or a non-water ref (dry/seabed/stacked floor)
// fails closed and never falls back to the dry box - the native hand-over is the dry caller once ShouldSwim ends.
unsigned long long NavMeshCore::StartRef(const float* start, float* snapped, const NavQueryBounds* bounds, bool* notWater) const
{
	if (notWater) *notWater = false;
	if (!bounds) return Nearest(start, snapped, 1.5f, 1.0f, 3.0f);
	const unsigned long long ref = Nearest(start, snapped, bounds->side, bounds->up, bounds->down);
	if (!ref) return 0;
	if (!IsWaterPoly(ref)) { if (notWater) *notWater = true; return 0; }
	return ref;
}

// Local surface detour. Reject dry decks, blocked rays and covered endpoints.
bool NavMeshCore::SwimDetour(const float* start, const float* goal, const NavQueryBounds& bounds, bool reverse,
    float* out, bool extended, const SwimClear& clear) const
{
    float a[3];
    if (!StartRef(start, a, &bounds) || SolidAbove(start)) return false;
    const float dx = goal[0]-a[0], dy = goal[1]-a[1];
    const float length = std::hypot(dx, dy);
    if (length < 12.f) return false;
    const NavQueryBounds surface{0.4f, 0.6f, 0.6f};
    // Both diagonals can hit a hull. With live clearance, back out of
    // the berth before trying lateral legs that may just cross the loop.
    struct Probe { float forward, side; };
    constexpr Probe berth[] = {{4,6},{4,-6},{-6,0},{-6,-2},{-6,2},{0,6},{0,-6},{-4,6},{-4,-6}};
    constexpr Probe shortLeg[] = {{4,6},{4,-6},{0,6},{0,-6},{-4,6},{-4,-6}};
    // After a return, exhaust the preferred side before retrying the old one.
    constexpr Probe longLeg[] = {{4,14},{0,14},{-4,14},{4,-14},{0,-14},{-4,-14}};
    const auto tryLegs = [&](const auto& probes) {
        for (const Probe& leg : probes)
        {
            const float side = reverse ? -leg.side : leg.side;
            const float q[3] = {a[0]+(leg.forward*dx-side*dy)/length, a[1]+(leg.forward*dy+side*dx)/length, a[2]};
            float b[3];
            if (!StartRef(q, b, &surface) || SolidAbove(b) || !RayClear(start, b, &bounds)) continue;
            if (std::hypot(b[0]-start[0], b[1]-start[1]) <= 4.f || (clear && !clear(b))) continue;
            if (!Reachable(b, goal, 2.6f, &surface)) continue;
            out[0] = b[0]; out[1] = b[1]; out[2] = b[2];
            return true;
        }
        return false;
    };
    if (extended && tryLegs(longLeg)) return true;
    return clear ? tryLegs(berth) : tryLegs(shortLeg);
}

bool NavMeshCore::RayClear(const float* a, const float* b, const NavQueryBounds* startBounds) const
{
	float snapped[3];
	// DS-089: a swimmer's raw feet are below the water poly; the water start box is snapped before the ray, exactly
	// like the path start, so a corner-plane crossing is not lost to start_off_mesh. Dry callers keep 0.5/1.0/2.0.
	const dtPolyRef ref = startBounds ? (dtPolyRef)StartRef(a, snapped, startBounds) : (dtPolyRef)Nearest(a, snapped, 0.5f, 1.0f, 2.0f);
	if (!ref) return false;
	float s[3], e[3]; ToRecast(snapped, s); ToRecast(b, e);
	float t = 0, normal[3]; dtPolyRef path[64]; int n = 0;
	if (dtStatusFailed(m_query->raycast(ref, s, e, m_filter, &t, normal, path, &n, 64))) return false;
	return t >= 1.0f;   // FLT_MAX when the ray reaches b without crossing a mesh edge
}

bool NavMeshCore::WallClearance(const float* p, float maxRadius, float& dist, float* dirXY) const
{
	dist = maxRadius; dirXY[0] = dirXY[1] = 0;
	float snapped[3];
	const dtPolyRef ref = (dtPolyRef)Nearest(p, snapped, 0.5f, 1.0f, 2.0f);
	if (!ref) return false;
	float c[3], hit[3], normal[3]; ToRecast(snapped, c);
	float d = maxRadius;
	if (dtStatusFailed(m_query->findDistanceToWall(ref, c, maxRadius, m_filter, &d, hit, normal))) return false;
	dist = d;
	if (d < maxRadius)
	{
		// Detour's normal points from the hit into the mesh (Recast frame); Crysis x = rx, y = -rz.
		const float nx = normal[0], ny = -normal[2], len = sqrtf(nx * nx + ny * ny);
		if (len > 1e-4f) { dirXY[0] = nx / len; dirXY[1] = ny / len; }
	}
	if (d < 0.02f && dirXY[0] == 0 && dirXY[1] == 0)
	{
		// p sits on the edge itself (path corners do): Detour's normal is undefined there. Average the directions
		// of 16 probes 0.2 m away that stay on the mesh.
		float sx = 0, sy = 0;
		for (int i = 0; i < 16; ++i)
		{
			const float a = float(i) * 0.39269908f, dx = cosf(a), dy = sinf(a);
			const float q[3] = {snapped[0] + dx * 0.2f, snapped[1] + dy * 0.2f, snapped[2]};
			float s2[3];
			if (Nearest(q, s2, 0.05f, 0.5f, 0.5f) && (s2[0] - q[0]) * (s2[0] - q[0]) + (s2[1] - q[1]) * (s2[1] - q[1]) < 0.0004f)
				{ sx += dx; sy += dy; }
		}
		const float len = sqrtf(sx * sx + sy * sy);
		if (len > 1e-3f) { dirXY[0] = sx / len; dirXY[1] = sy / len; }
	}
	return true;
}

unsigned long long NavMeshCore::ClearanceRef(const float* p, float* out) const
{
    const dtPolyRef ref = (dtPolyRef)Nearest(p,out,.05f,.3f,.3f);
    if (!ref || IsWaterPoly(ref) || std::hypot(out[0]-p[0],out[1]-p[1]) > .002f
        || std::fabs(out[2]-p[2])>=.3f) return 0;
    const dtMeshTile* tile=nullptr; const dtPoly* poly=nullptr;
    return dtStatusSucceed(m_mesh->getTileAndPolyByRef(ref,&tile,&poly)) && poly && poly->getType()==DT_POLYTYPE_GROUND ? ref : 0;
}

bool NavMeshCore::ClearanceProject(const float* p, float* out) const
{
    return ClearanceRef(p,out)!=0;
}

bool NavMeshCore::DryWalkSegment(const float* a, const float* b, int* failure) const
{
    if (failure) *failure=0;
    float sa[3], sb[3];
    const auto ref=ClearanceRef(a,sa), end=ClearanceRef(b,sb);
    if (!ref || !end) {
        if (failure) *failure=IsWaterPoly(Nearest(a,nullptr,.05f,.3f,.3f)) || IsWaterPoly(Nearest(b,nullptr,.05f,.3f,.3f)) ? 3 : 1;
        return false;
    }
    int why=0;
    if (DryRay(ref,sa,sb,&why)) return true;
    // At a shared vertex Nearest can choose a polygon which the segment
    // immediately leaves. Accept only a complete dry traversal from the other
    // end, never a partial forward ray or a failed floor/water test.
    if (why==2 && DryRay(end,sb,sa,nullptr)) return true;
    if (failure) *failure=why;
    return false;
}

bool NavMeshCore::DryRay(unsigned long long ref,const float* sa,const float* sb, int* failure) const
{
    float s[3], e[3]; ToRecast(sa,s); ToRecast(sb,e);
    float t=0, normal[3]; dtPolyRef path[256]; int n=0;
    const dtStatus status=m_query->raycast((dtPolyRef)ref,s,e,m_filter,&t,normal,path,&n,256);
    if (dtStatusFailed(status) || dtStatusDetail(status,DT_BUFFER_TOO_SMALL) || t<1.f || !n) {if(failure)*failure=2;return false;}
    for (int i=0;i<n;++i) if (IsWaterPoly(path[i])) {if(failure)*failure=3;return false;}
    float height=0;
    if (dtStatusFailed(m_query->getPolyHeight(path[n-1],e,&height)))
    {
        // Detour's polygon interior test excludes some exact boundary points.
        // On the last visited polygon only, sample its detail edge at the
        // endpoint. A different XY position, level or a short ray still fails.
        float edge[3];
        if (dtStatusFailed(m_query->closestPointOnPoly(path[n-1],e,edge,nullptr))
            || std::hypot(edge[0]-e[0],edge[2]-e[2])>.002f)
        {
            if (failure) *failure=4;
            return false;
        }
        height=edge[1];
    }
    if (std::fabs(height-e[1])>=.3f) {if(failure)*failure=4;return false;}
    return true;
}

bool NavMeshCore::ClearanceWalls(const float* p, std::vector<float>& walls) const
{
    walls.clear(); float snapped[3];
    if (!ClearanceProject(p,snapped)) return false;
    const dtPolyRef ref=(dtPolyRef)Nearest(snapped,nullptr,.05f,.3f,.3f);
    float centre[3]; ToRecast(snapped,centre);
    dtPolyRef polys[256]; int count=0;
    // Covers the .8 m displacement bound plus the .405 m desired clearance.
    const dtStatus status=m_query->findPolysAroundCircle(ref,centre,1.7f,m_filter,polys,nullptr,nullptr,&count,256);
    if (dtStatusFailed(status) || dtStatusDetail(status,DT_BUFFER_TOO_SMALL) || dtStatusDetail(status,DT_OUT_OF_NODES)) return false;
    for (int i=0;i<count;++i)
    {
        float segments[64*6]; dtPolyRef neighbours[64]; int n=0;
        const dtStatus s=m_query->getPolyWallSegments(polys[i],m_filter,segments,neighbours,&n,64);
        if (dtStatusFailed(s) || dtStatusDetail(s,DT_BUFFER_TOO_SMALL)) return false;
        for (int j=0;j<n;++j) if (!neighbours[j])
        {
            walls.push_back(segments[j*6]); walls.push_back(-segments[j*6+2]);
            walls.push_back(segments[j*6+3]); walls.push_back(-segments[j*6+5]);
        }
    }
    return true;
}

int NavMeshCore::ClearPathCorners(const float* start, std::vector<float>& xyz, const std::vector<NavPathLink>& links, bool knownDryRoute) const
{
    // A mixed land/water route keeps the original follower as a whole. A dry
    // start alone does not imply that later corners are dry (shore crossings).
    for (size_t i=0;!knownDryRoute && i<xyz.size()/3;++i)
    {
        const float* a=i?&xyz[(i-1)*3]:start; const float* b=&xyz[i*3];
        float sa[3],sb[3];
        const dtPolyRef ref=(dtPolyRef)Nearest(a,sa,.5f,1.f,2.f);
        const dtPolyRef end=(dtPolyRef)Nearest(b,sb,.5f,1.f,2.f);
        if (IsWaterPoly(ref) || IsWaterPoly(end)) return -1;
        if (!ref || !end) continue;
        float s[3],e[3],t=0,normal[3]; ToRecast(sa,s); ToRecast(sb,e);
        dtPolyRef polys[256]; int n=0;
        const dtStatus status=m_query->raycast(ref,s,e,m_filter,&t,normal,polys,&n,256);
        if (dtStatusFailed(status) || dtStatusDetail(status,DT_BUFFER_TOO_SMALL)) return -1;
        for (int j=0;j<n;++j) if (IsWaterPoly(polys[j])) return -1;
    }
    struct Query {
        const NavMeshCore& mesh;
        std::vector<float> walls;
        bool Project(const float* p,float* out) const { return mesh.ClearanceProject(p,out); }
        bool Begin(const float* p) { return mesh.ClearanceWalls(p,walls); }
        float Distance(const float* p) const {
            float squared=.8f*.8f;
            for (size_t i=0;i+3<walls.size();i+=4) {
                const float dx=walls[i+2]-walls[i],dy=walls[i+3]-walls[i+1],length=dx*dx+dy*dy;
                const float t=length>1e-10f ? std::max(0.f,std::min(1.f,((p[0]-walls[i])*dx+(p[1]-walls[i+1])*dy)/length)) : 0.f;
                const float x=p[0]-walls[i]-t*dx,y=p[1]-walls[i+1]-t*dy;
                squared=std::min(squared,x*x+y*y);
            }
            return std::sqrt(squared);
        }
        bool Visible(const float* a,const float* b) const {
            return mesh.DryWalkSegment(a,b);
        }
    } query{*this,{}};
    std::vector<bool> fixed(xyz.size()/3,false);
    for (const auto& link : links)
        for (int i=link.corner;i<=link.corner+1;++i) if (i>=0 && size_t(i)<fixed.size()) fixed[i]=true;
    const auto original=xyz;
    const int changed=ClearRouteCorners(start,xyz,fixed,query);
    // Re-resolve the finished route too: a projected point can select another
    // polygon at an overlapping/detail-height boundary on the next query.
    // Fail closed to the complete original route, never lose the found path.
    for (size_t i=0;i<xyz.size()/3;++i)
    {
        const bool moved=xyz[i*3]!=original[i*3] || xyz[i*3+1]!=original[i*3+1] || xyz[i*3+2]!=original[i*3+2];
        const bool previousMoved=i && (xyz[(i-1)*3]!=original[(i-1)*3] || xyz[(i-1)*3+1]!=original[(i-1)*3+1] || xyz[(i-1)*3+2]!=original[(i-1)*3+2]);
        if ((moved || previousMoved) && !DryWalkSegment(i?&xyz[(i-1)*3]:start,&xyz[i*3]))
        { xyz=original; return 0; }
    }
    return changed;
}

bool NavMeshCore::Reachable(const float* start, const float* goal, float goalDown, const NavQueryBounds* startBounds) const
{
	const unsigned long long a = StartRef(start, nullptr, startBounds);
	const unsigned long long b = Nearest(goal, nullptr, 1.5f, 1.0f, goalDown);
	if (!a || !b) return false;
	auto ia = m_comp.find(a), ib = m_comp.find(b);
	return ia != m_comp.end() && ib != m_comp.end() && PartReaches(ia->second, ib->second);
}

bool NavMeshCore::FindPath(const float* start, const float* goal, std::vector<float>& xyz, const char** reason) const
{
	std::vector<NavPathLink> links;
	return FindPathLinks(start, goal, xyz, links, reason);
}

int NavMeshCore::LoadLinkKinds(const char* text)
{
	// T-6 (DeepSeek review): the Detour user id is the 1-based line of links.txt, which silently breaks if a re-bake
	// reorders the file. Each link's kind is therefore matched by its END POINTS (within 0.6 m): the line from the user
	// id first, any line otherwise; links with no matching line stay unknown (never used).
	if (!m_mesh || !text) return 0;
	struct L { float a[3], b[3]; int kind; };
	std::vector<L> lines;
	std::istringstream in(text);
	std::string line;
	while (std::getline(in, line))
	{
		std::istringstream ls(line);
		L l; int bidir = 0; std::string kind;
		if (!(ls >> l.a[0] >> l.a[1] >> l.a[2] >> l.b[0] >> l.b[1] >> l.b[2] >> bidir >> kind)) { l.kind = -2; lines.push_back(l); continue; }
		l.kind = -1;
		for (int i = 0; i < NavLinkKinds; ++i) if (kind == NavLinkName(i)) l.kind = i;
		lines.push_back(l);
	}
	auto close = [](const float* p, const float* q) { return (p[0] - q[0]) * (p[0] - q[0]) + (p[1] - q[1]) * (p[1] - q[1]) + (p[2] - q[2]) * (p[2] - q[2]) < 0.36f; };
	int set = 0; m_linkMismatch = 0; m_slowLadderStarts.clear();
	for (int ti = 0; ti < m_mesh->getMaxTiles(); ++ti)
	{
		const dtMeshTile* tile = static_cast<const dtNavMesh*>(m_mesh)->getTile(ti);
		if (!tile || !tile->header) continue;
		const dtPolyRef base = m_mesh->getPolyRefBase(tile);
		for (int i = 0; i < tile->header->offMeshConCount; ++i)
		{
			const dtOffMeshConnection& con = tile->offMeshCons[i];
			float a[3], b[3]; ToCrysis(&con.pos[0], a); ToCrysis(&con.pos[3], b);
			int k = -1;
			const unsigned id = con.userId;
			if (id >= 1 && id <= lines.size() && lines[id - 1].kind > -2 && close(lines[id - 1].a, a) && close(lines[id - 1].b, b))
				k = lines[id - 1].kind;
			else
			{
				++m_linkMismatch;
				for (const L& l : lines)   // DS-005: a bidirectional link may be stored b->a
					if (l.kind > -2 && ((close(l.a, a) && close(l.b, b)) || (close(l.a, b) && close(l.b, a)))) { k = l.kind; break; }
			}
			// DS-046: align planner with BotJumpLink executor (links above MaxStrengthLinkRise() cannot land -> keep disabled).
			const float rise = (con.flags & DT_OFFMESH_CON_BIDIR) ? std::fabs(b[2] - a[2]) : (b[2] - a[2]);
			if (k == NavLinkStrength && rise > MaxStrengthLinkRise()) k = -1;
			// links without a known kind (Armada lift/ladder movers from the scene) get a flag no mask ever includes
			m_mesh->setPolyFlags(base | dtPolyRef(con.poly), k < 0 ? (unsigned short)0x4000 : NavLinkFlag(k));
			if (k >= 0) ++set;
			if (SlowLadderLink(k == NavLinkLadder, a, b)) { m_slowLadderStarts.push_back(a[0]); m_slowLadderStarts.push_back(a[1]); m_slowLadderStarts.push_back(a[2]); }
		}
	}
	SetLinkMask(m_linkMask);
	return set;
}

namespace {
// Ground polygons whose bounds touch the box (Crysis frame) - every flag, because a deck can be a banned/unknown link area.
int QueryBox(const dtNavMeshQuery* q, const float* centreCrysis, float side, float halfUp, dtPolyRef* out, int max)
{
	float c[3]; ToRecast(centreCrysis, c);
	const float ext[3] = {side, halfUp, side};
	dtQueryFilter all; all.setIncludeFlags(0xffff); all.setExcludeFlags(0);
	int n = 0;
	if (dtStatusFailed(q->queryPolygons(c, ext, &all, out, &n, max))) return 0;
	return n;
}
}

bool NavMeshCore::SolidAbove(const float* p, float side, float up) const
{
	if (!m_query || !m_mesh) return false;
	const float mid[3] = {p[0], p[1], p[2] + up * 0.5f};
	dtPolyRef polys[128];
	const int n = QueryBox(m_query, mid, side, up * 0.5f, polys, 128);
	for (int i = 0; i < n; ++i)
	{
		const dtMeshTile* tile = nullptr; const dtPoly* poly = nullptr;
		if (dtStatusFailed(m_mesh->getTileAndPolyByRef(polys[i], &tile, &poly)) || !poly) continue;
		if (poly->getType() != DT_POLYTYPE_GROUND || poly->getArea() == kWaterArea) continue;
		float top = -1e9f;
		for (int k = 0; k < poly->vertCount; ++k) top = std::max(top, tile->verts[poly->verts[k] * 3 + 1]);   // Recast y = Crysis z
		if (top > p[2] + 0.5f) return true;
	}
	return false;
}

bool NavMeshCore::NearestOpenWater(const float* p, float radius, float* out) const
{
	if (!m_query || !m_mesh) return false;
	std::vector<dtPolyRef> polys(4096);
	const int n = QueryBox(m_query, p, radius, 20.f, polys.data(), int(polys.size()));
	float best = radius * radius + 1.f; bool found = false;
	for (int i = 0; i < n; ++i)
	{
		const dtMeshTile* tile = nullptr; const dtPoly* poly = nullptr;
		if (dtStatusFailed(m_mesh->getTileAndPolyByRef(polys[i], &tile, &poly)) || !poly) continue;
		if (poly->getType() != DT_POLYTYPE_GROUND || poly->getArea() != kWaterArea || !poly->vertCount) continue;
		float r[3] = {0, 0, 0};
		for (int k = 0; k < poly->vertCount; ++k) for (int a = 0; a < 3; ++a) r[a] += tile->verts[poly->verts[k] * 3 + a];
		for (int a = 0; a < 3; ++a) r[a] /= float(poly->vertCount);
		float c[3]; ToCrysis(r, c);
		const float d2 = (c[0] - p[0]) * (c[0] - p[0]) + (c[1] - p[1]) * (c[1] - p[1]);
		if (d2 >= best || SolidAbove(c, 0.6f, 15.f)) continue;
		best = d2; out[0] = c[0]; out[1] = c[1]; out[2] = c[2]; found = true;
	}
	return found;
}

bool NavMeshCore::NearSlowLadderStart(const float* p, float r) const
{
	for (size_t i = 0; i + 2 < m_slowLadderStarts.size(); i += 3)
		if (NearLinkStart(p, &m_slowLadderStarts[i], r)) return true;
	return false;
}

void NavMeshCore::SetLinkMask(unsigned short mask)
{
	if (!m_filter) return;
	m_linkMask = mask;
	m_filter->setIncludeFlags((unsigned short)(1u | mask));
	BuildComponents();
}

void NavMeshCore::BanLink(unsigned long long ref)
{
	if (!m_mesh || !ref) return;
	unsigned short old = 0;
	if (dtStatusSucceed(m_mesh->getPolyFlags(dtPolyRef(ref), &old)) && old) m_bannedFlags.emplace(ref, old);
	m_mesh->setPolyFlags(dtPolyRef(ref), 0);
	BuildComponents();
}

void NavMeshCore::UnbanLink(unsigned long long ref)
{
	auto it = m_bannedFlags.find(ref);
	if (!m_mesh || it == m_bannedFlags.end()) return;
	m_mesh->setPolyFlags(dtPolyRef(ref), it->second);
	m_bannedFlags.erase(it);
	BuildComponents();
}

bool NavMeshCore::BanLinkKeepingExits(unsigned long long ref, const float* starts, int startCount, const float* goals,
	int goalCount, int* stranded)
{
	if (!m_mesh || !ref) return false;
	if (LinkBanned(ref)) return true;   // already banned: nothing to test, nothing to undo
	auto reachesAny = [&](int i)
	{
		for (int g = 0; g < goalCount; ++g) if (Reachable(starts + 3 * i, goals + 3 * g)) return true;
		return false;
	};
	std::vector<char> had(size_t(startCount > 0 ? startCount : 0), 0);
	for (int i = 0; i < startCount; ++i) had[size_t(i)] = reachesAny(i) ? 1 : 0;
	const unsigned topology = m_topology;
	BanLink(ref);
	for (int i = 0; i < startCount; ++i)
		if (had[size_t(i)] && !reachesAny(i))
		{
			if (stranded) *stranded = i;
			UnbanLink(ref);
			m_topology = topology;   // the connectivity is exactly what it was: no cache needs a rebuild
			return false;
		}
	return true;
}

bool NavMeshCore::FindPathLinks(const float* start, const float* goal, std::vector<float>& xyz, std::vector<NavPathLink>& links,
	const char** reason, const NavQueryBounds* startBounds, int* nodes, bool* dryRoute) const
{
	if (dryRoute) *dryRoute=false;
	if (nodes) *nodes=0;
	xyz.clear(); links.clear();
	auto fail = [&](const char* why) { if (reason) *reason = why; return false; };
	if (!m_query) return fail("navmesh_not_loaded");
	float s[3], g[3];
	bool notWater = false;
	const dtPolyRef a = StartRef(start, s, startBounds, &notWater);
	// DS-088: a water start is water-only; a non-water ref is not a shore transition (the dry caller handles the
	// land when the native water movement ends). Fail closed instead of falling back to a submerged/stacked floor.
	if (!a) return fail(notWater ? "start_not_water" : "start_off_mesh");
	const dtPolyRef b = Nearest(goal, g, 1.5f, 1.0f, 2.6f);
	if (!b) return fail("goal_off_mesh");
	auto ia = m_comp.find(a), ib = m_comp.find(b);
	if (ia == m_comp.end() || ib == m_comp.end() || !PartReaches(ia->second, ib->second)) return fail("other_component");
	float rs[3], rg[3]; ToRecast(s, rs); ToRecast(g, rg);
	dtPolyRef polys[256]; int npolys = 0;
	const dtStatus pathStatus=m_query->findPath(a, b, rs, rg, m_filter, polys, &npolys, 256);
	// Same-poly queries can return before Detour clears the previous pool.
	if (nodes && a!=b) *nodes=m_query->getNodePool()->getNodeCount();
	if (dtStatusFailed(pathStatus) || npolys == 0) return fail("findpath_failed");
	if (dtStatusDetail(pathStatus, DT_OUT_OF_NODES)) return fail("search_exhausted");
	float end[3]; dtVcopy(end, rg);
	if (polys[npolys - 1] != b && npolys < 256) return fail("no_directed_route"); // one-way drops: same part, no way back
	if (polys[npolys - 1] != b)
	{
		// Path buffer exhausted on a very long route: walk toward the closest point of the last polygon.
		bool over = false;
		m_query->closestPointOnPoly(polys[npolys - 1], rg, end, &over);
	}
	float corners[64 * 3]; unsigned char flags[64]; dtPolyRef cpolys[64]; int ncorners = 0;
	if (dtStatusFailed(m_query->findStraightPath(rs, end, polys, npolys, corners, flags, cpolys, &ncorners, 64)) || ncorners == 0)
		return fail("straightpath_failed");
	for (int i = 1; i < ncorners; ++i)    // corner 0 is the start
	{
		float c[3]; ToCrysis(&corners[i * 3], c);
		xyz.push_back(c[0]); xyz.push_back(c[1]); xyz.push_back(c[2]);
		if ((flags[i] & DT_STRAIGHTPATH_OFFMESH_CONNECTION) && i + 1 < ncorners)
		{
			NavPathLink L; L.corner = i - 1; L.ref = cpolys[i];
			const dtMeshTile* tile = nullptr; const dtPoly* poly = nullptr;
			unsigned short f = 2;
			if (dtStatusSucceed(m_mesh->getTileAndPolyByRef(cpolys[i], &tile, &poly))) f = poly->flags;
			L.kind = NavLinkDrop;
			for (int k = 0; k < NavLinkKinds; ++k) if (f == NavLinkFlag(k)) L.kind = k;
			L.a[0] = c[0]; L.a[1] = c[1]; L.a[2] = c[2];
			ToCrysis(&corners[(i + 1) * 3], L.b);
			links.push_back(L);
		}
	}
	if (xyz.empty()) { xyz.push_back(g[0]); xyz.push_back(g[1]); xyz.push_back(g[2]); }
	if (dryRoute)
	{
		*dryRoute=true;
		for (int i=0;i<npolys;++i) if (IsWaterPoly(polys[i])) { *dryRoute=false; break; }
	}
	if (reason) *reason = "ok";
	return true;
}

} // namespace WarsBots
