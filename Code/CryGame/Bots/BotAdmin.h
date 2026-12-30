// Bot administration protocol shared by the server and the in-game panel (BotPanel). No new network messages: a changed
// RMI table would break vanilla servers and clients. Requests travel as a chat message "!wb ..." that the server consumes
// before it is broadcast; state travels back as packed ints in the stock synched storage.
// Pure logic, no engine types; Tests/BotAdminTests.cpp.
#pragma once
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include "CryGame/Bots/BotProfile.h"
#include "CryGame/Bots/BotTeamPlan.h"

namespace WarsBots {
namespace Admin {

constexpr const char* kPrefix = "!wb ";
constexpr int kVersion = 1;
constexpr int kSlots = 16;
constexpr int kMaxLoginFailures = 5;

// Synched storage keys: far from the stock Lua ranges (10-12, 100-105, 200-203).
constexpr std::uint16_t kKeyServer = 0x5742;   // global: ServerInfo
constexpr std::uint16_t kKeyBot = 0x5743;      // bot entity: BotInfo
constexpr std::uint16_t kKeyRights = 0x5744;   // player entity: 1 = may manage bots
constexpr std::uint16_t kKeyReply = 0x5745;    // player entity: Reply to that player's last request

struct ServerInfo { int version = 0, max = 0; bool teams = false; };
inline int Pack(const ServerInfo& s) { return s.version | s.max << 8 | int(s.teams) << 16; }
inline ServerInfo UnpackServer(int v) { ServerInfo s; s.version = v & 255; s.max = v >> 8 & 255; s.teams = (v >> 16 & 1) != 0; return s; }

struct BotInfo { int number = 0; BotSkill skill = BotSkill::Normal; BotStyle style = BotStyle::Universal; };
inline int Pack(const BotInfo& b) { return b.number | int(b.skill) << 8 | int(b.style) << 16; }
inline BotInfo UnpackBot(int v) { BotInfo b; b.number = v & 255; b.skill = BotSkill(v >> 8 & 255); b.style = BotStyle(v >> 16 & 255); return b; }

enum class Result { None, Added, Removed, Cleared, SkillSet, LimitSet, LoggedIn, BadPassword, Denied, NotFound, BadRequest };
struct Reply { int sequence = 0; Result result = Result::None; int done = 0, asked = 0; };
inline int Pack(const Reply& r) { return (r.sequence & 127) | int(r.result) << 8 | (r.done & 255) << 16 | (r.asked & 127) << 24; }
inline Reply UnpackReply(int v) { Reply r; r.sequence = v & 127; r.result = Result(v >> 8 & 255); r.done = v >> 16 & 255; r.asked = v >> 24 & 127; return r; }

enum class Verb { Invalid, Add, Remove, Clear, Skill, Limit, Login };
struct Request
{
	Verb verb = Verb::Invalid;
	int count = 0;       // Add
	int number = 0;      // Remove; Skill: 0 = every bot
	int skill = 0;
	int style = -1;      // Add: -1 = rotate through the styles
	int team = 0;        // Add: 0 = by free slot
	std::string password;
};

inline bool IsRequest(const char* text) { return text && !std::strncmp(text, kPrefix, std::strlen(kPrefix)); }

inline Request Parse(const char* text)
{
	Request r;
	if (!IsRequest(text)) return r;
	const std::string s = text + std::strlen(kPrefix);
	const std::size_t space = s.find(' ');
	const std::string verb = s.substr(0, space), rest = space == std::string::npos ? "" : s.substr(space + 1);
	if (verb == "login") { if (!rest.empty()) { r.verb = Verb::Login; r.password = rest; } return r; }
	int v[4] = {}, n = 0;
	for (const char* p = rest.c_str(); *p; )
	{
		char* end = nullptr;
		const long value = std::strtol(p, &end, 10);
		if (end == p || (*end && *end != ' ') || n == 4 || value < -1 || value > 255) return r;
		v[n++] = int(value);
		p = end; while (*p == ' ') ++p;
	}
	const auto skillOk = [](int x) { return x >= 0 && x < int(BotSkill::Count); };
	const auto slotOk = [](int x) { return x >= 1 && x <= kSlots; };
	if (verb == "add" && n == 4 && slotOk(v[0]) && skillOk(v[1]) && v[2] < int(BotStyle::Count) && v[3] >= 0 && v[3] <= 2)
	{ r.verb = Verb::Add; r.count = v[0]; r.skill = v[1]; r.style = v[2]; r.team = v[3]; }
	else if (verb == "remove" && n == 1 && slotOk(v[0])) { r.verb = Verb::Remove; r.number = v[0]; }
	else if (verb == "clear" && n == 0) r.verb = Verb::Clear;
	else if (verb == "skill" && n == 2 && (v[0] == 0 || slotOk(v[0])) && skillOk(v[1])) { r.verb = Verb::Skill; r.number = v[0]; r.skill = v[1]; }
	else if (verb == "limit" && n == 1 && slotOk(v[0])) { r.verb = Verb::Limit; r.count = v[0]; }
	return r;
}

// Who may manage bots. A server bound to loopback accepts only this machine, so everyone on it is its owner. On a LAN
// bind a player logs in with wb_admin_password; an empty password disables logins. Rights end with the connection.
class Rights
{
public:
	bool Allowed(int channel, bool loopbackBind) const
	{
		if (channel <= 0) return false;
		const auto it = m_logins.find(channel);
		return loopbackBind || (it != m_logins.end() && it->second.in);
	}
	bool Login(int channel, const char* password, const char* expected)
	{
		if (channel <= 0) return false;
		Entry& e = m_logins[channel];
		if (e.failures >= kMaxLoginFailures) return false;
		if (expected && *expected && password && !std::strcmp(password, expected)) { e.failures = 0; return e.in = true; }
		++e.failures;
		return false;
	}
	void Disconnected(int channel) { m_logins.erase(channel); }

private:
	struct Entry { bool in = false; int failures = 0; };
	std::map<int, Entry> m_logins;
};

} // namespace Admin
} // namespace WarsBots
