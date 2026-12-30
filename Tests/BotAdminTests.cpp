#undef NDEBUG
#include <cassert>
#include <cstdio>
#include "CryGame/Bots/BotAdmin.h"
using namespace WarsBots;
using namespace WarsBots::Admin;

int main()
{
	// state survives the trip through one int
	ServerInfo s; s.version = kVersion; s.max = 16; s.teams = true;
	const ServerInfo s2 = UnpackServer(Pack(s));
	assert(s2.version == kVersion && s2.max == 16 && s2.teams);
	for (int n = 1; n <= kSlots; ++n) for (int k = 0; k < 4; ++k) for (int t = 0; t < 6; ++t)
	{
		BotInfo b; b.number = n; b.skill = BotSkill(k); b.style = BotStyle(t);
		const BotInfo c = UnpackBot(Pack(b));
		assert(c.number == n && c.skill == b.skill && c.style == b.style);
	}
	Reply r; r.sequence = 300; r.result = Result::Added; r.done = 3; r.asked = 16;
	const Reply r2 = UnpackReply(Pack(r));
	assert(r2.sequence == (300 & 127) && r2.result == Result::Added && r2.done == 3 && r2.asked == 16);
	Reply next = r; ++next.sequence;
	assert(Pack(next) != Pack(r)); // the same answer twice is still a new answer

	// requests
	Request q = Parse("!wb add 3 2 -1 1");
	assert(q.verb == Verb::Add && q.count == 3 && q.skill == 2 && q.style == -1 && q.team == 1);
	q = Parse("!wb skill 0 3"); assert(q.verb == Verb::Skill && q.number == 0 && q.skill == 3);
	q = Parse("!wb remove 16"); assert(q.verb == Verb::Remove && q.number == 16);
	assert(Parse("!wb clear").verb == Verb::Clear);
	assert(Parse("!wb limit 16").verb == Verb::Limit);
	q = Parse("!wb login my pass 1"); assert(q.verb == Verb::Login && q.password == "my pass 1");
	for (const char* bad : { "", "hello", "!wb", "!wb ", "!wb add", "!wb add 17 0 0 0", "!wb add 0 0 0 0", "!wb add 1 4 0 0", "!wb add 1 -1 0 0",
		"!wb add 1 0 6 0", "!wb add 1 0 0 3", "!wb add 1 0 0 -1", "!wb add 1 0 0 0 0", "!wb add 1x 0 0 0", "!wb add 99999999999999999999 0 0 0",
		"!wb remove 0", "!wb remove 17", "!wb remove -1", "!wb skill -1 1", "!wb skill 1", "!wb limit 0", "!wb limit 17", "!wb clear 1", "!wb login", "!wb login ", "!wb quit" })
		assert(Parse(bad).verb == Verb::Invalid);
	assert(!IsRequest(nullptr) && !IsRequest("!wbadd") && IsRequest("!wb x"));

	// rights
	Rights rights;
	assert(rights.Allowed(1, true) && !rights.Allowed(1, false) && !rights.Allowed(0, true));
	assert(!rights.Login(1, "", "") && !rights.Login(1, "x", "") && !rights.Login(1, "x", nullptr)); // no password set: nobody gets in
	rights.Disconnected(1);
	assert(!rights.Login(1, "bad", "good") && rights.Login(1, "good", "good") && rights.Allowed(1, false));
	assert(!rights.Allowed(2, false));
	rights.Disconnected(1);
	assert(!rights.Allowed(1, false)); // the next player on this channel inherits nothing
	for (int i = 0; i < kMaxLoginFailures; ++i) assert(!rights.Login(3, "bad", "good"));
	assert(!rights.Login(3, "good", "good"));
	std::puts("BotAdminTests OK");
}
