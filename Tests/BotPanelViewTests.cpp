#undef NDEBUG
#include <cassert>
#include <cstdio>
#include "CryGame/Bots/BotPanelView.h"
using namespace WarsBots;
using namespace WarsBots::Panel;

static Model Make(int bots, int max, bool teams = true)
{
	Model m; m.supported = m.allowed = true; m.teams = teams; m.max = max;
	for (int i = 1; i <= bots; ++i) { Bot b; b.number = i; b.team = TeamForSlot(i); b.name = "WarsBot_" + std::to_string(i); m.bots.push_back(b); }
	return m;
}
static const View::Widget* Find(const View& v, Action a, int value = -99, int number = 0)
{
	for (const auto& w : v.Widgets()) if (w.action == a && (value == -99 || w.value == value) && w.number == number) return &w;
	return nullptr;
}
static std::string Press(View& v, const Model& m, Action a, int value = -99, int number = 0)
{
	const View::Widget* w = Find(v, a, value, number);
	assert(w);
	const float x = w->x + w->w / 2, y = w->y + w->h / 2;
	v.SetPointer(x, y); v.Click(x, y); v.Build(m);
	return v.TakeRequest();
}
static bool Shows(const Scene& s, const std::string& text)
{
	for (const auto& t : s.texts) if (t.value.find(text) != std::string::npos) return true;
	return false;
}

int main()
{
	// The same client-to-render conversion feeds hover, menu tab and left click.
	{
		int x = 1920, y = 1080;
		assert(ClientToRender(x, y, 3840, 2160, 1920, 1080) && x == 960 && y == 540);
		assert(ClientToRender(x, y, 1920, 1080, 1920, 1080) && x == 960 && y == 540);
		assert(ClientToRender(x, y, 1920, 1080, 1024, 768) && x == 512 && y == 384);
		assert(!ClientToRender(x, y, 0, 0, 800, 600));
		assert(!ClientToRender(x, y, 512, 768, 800, 600));
		x = -1;
		assert(!ClientToRender(x, y, 1024, 768, 800, 600));
		View v; v.Open(); v.Build(Make(2, 6));
		const auto* add = Find(v, Action::Add);
		assert(add);
		x = int(2 * add->x + add->w); y = int(2 * add->y + add->h);
		assert(ClientToRender(x, y, 2732, 1536, 1366, 768));
		v.SetPointer(float(x), float(y));
		assert(v.Hover() >= 0 && v.Widgets()[v.Hover()].action == Action::Add);
		v.Click(float(x), float(y));
		assert(v.TakeRequest().find("!wb add ") == 0 && v.TakeRequest().empty());
	}

	// every state: controls inside the stage, never overlapping, text inside the slots BotPanel.cpp has
	for (bool russian : { true, false }) for (bool teams : { true, false }) for (int n = 0; n <= 16; ++n) for (bool confirm : { false, true })
	{
		View v; v.russian = russian; v.Open();
		const Model m = Make(n, 16, teams);
		v.Build(m);
		if (confirm && n) assert(Press(v, m, Action::AskClear).empty());
		const Scene s = v.Build(m);
		int used[3] = {};
		for (const auto& t : s.texts) { ++used[int(t.align)]; assert(!t.value.empty() && t.x >= 183 && t.x <= 1183 && t.y >= 82 && t.y + t.size <= 694); }
		assert(used[0] <= 110 && used[1] <= 90 && used[2] <= 24);
		const auto& w = v.Widgets();
		for (std::size_t i = 0; i < w.size(); ++i)
		{
			assert(w[i].x >= 183 && w[i].x + w[i].w <= 1183 && w[i].y >= 82 && w[i].y + w[i].h <= 694);
			for (std::size_t j = i + 1; j < w.size(); ++j)
				assert(w[i].x + w[i].w <= w[j].x || w[j].x + w[j].w <= w[i].x || w[i].y + w[i].h <= w[j].y || w[j].y + w[j].h <= w[i].y);
		}
	}

	// adding
	{
		View v; v.Open(); Model m = Make(2, 6);
		v.Build(m);
		Press(v, m, Action::Count, 2); Press(v, m, Action::Count, 3); Press(v, m, Action::Skill, 3); Press(v, m, Action::Style, 0); Press(v, m, Action::Team, 2);
		assert(Press(v, m, Action::Add) == "!wb add 3 3 0 2");
		assert(Admin::Parse("!wb add 3 3 0 2").verb == Admin::Verb::Add);
		m = Make(5, 6); v.Build(m);
		assert(Press(v, m, Action::Add) == "!wb add 1 3 0 2"); // the count follows the free slots
		m = Make(6, 6); const Scene s = v.Build(m);
		assert(!Find(v, Action::Add) && Shows(s, "ДОСТИГНУТ ЛИМИТ"));
		// a team has eight slots, whatever the limit
		m = Make(0, 16); for (int i = 2; i <= 16; i += 2) { Bot b; b.number = i; b.team = 2; b.name = "b"; m.bots.push_back(b); }
		const Scene full = v.Build(m);
		assert(!Find(v, Action::Add) && Shows(full, "В КОМАНДЕ НЕТ МЕСТ"));
		// no teams in Instant Action: a stale choice is not sent
		m = Make(0, 6, false); v.Build(m);
		assert(Press(v, m, Action::Add) == "!wb add 1 3 0 0" && !Find(v, Action::Team));
	}

	// one bot, every bot
	{
		View v; v.Open(); Model m = Make(4, 6);
		v.Build(m);
		assert(Press(v, m, Action::BotSkillStep, 2, 3) == "!wb skill 3 2");
		assert(Press(v, m, Action::Remove, 0, 2) == "!wb remove 2");
		assert(Press(v, m, Action::AllSkill, 3) == "!wb skill 0 3");
		assert(Press(v, m, Action::Limit, 7) == "!wb limit 7");
		m.max = 4; v.Build(m); assert(!Find(v, Action::Limit, 3)); // not below the living bots
		m.bots[0].skill = BotSkill::Elite; m.bots[1].skill = BotSkill::Beginner; v.Build(m);
		assert(!Find(v, Action::BotSkillStep, 4, 1) && !Find(v, Action::BotSkillStep, -1, 2));
	}

	// removing everyone takes two steps; anything else cancels
	{
		View v; v.Open(); const Model m = Make(4, 6);
		v.Build(m);
		assert(Press(v, m, Action::AskClear).empty() && Find(v, Action::Clear));
		assert(Press(v, m, Action::Skill, 0).empty() && !Find(v, Action::Clear));
		Press(v, m, Action::AskClear); v.Press(Key::Back); v.Build(m);
		assert(!v.WantsClose() && !Find(v, Action::Clear));
		Press(v, m, Action::AskClear);
		assert(Press(v, m, Action::Clear) == "!wb clear");
		v.Press(Key::Back); assert(v.WantsClose());
	}

	// a row disappears under the focus: Enter must not remove its neighbour
	{
		View v; v.Open(); Model m = Make(4, 6);
		v.Build(m);
		for (int i = 0; i < 200 && !(v.Focus() >= 0 && v.Widgets()[v.Focus()].action == Action::Remove && v.Widgets()[v.Focus()].number == 2); ++i) { v.Press(Key::Next); v.Build(m); }
		assert(v.Widgets()[v.Focus()].number == 2);
		Model other = m; other.bots.erase(other.bots.begin()); v.Build(other); // bot 1 gone, rows shift
		assert(v.Widgets()[v.Focus()].action == Action::Remove && v.Widgets()[v.Focus()].number == 2);
		m.bots.erase(m.bots.begin() + 1); v.Build(m); // bot 2 itself gone
		assert(v.Focus() == -1);
		v.Press(Key::Accept); assert(v.TakeRequest().empty());
	}

	// arrows reach every control
	{
		View v; v.Open(); const Model m = Make(3, 6);
		v.Build(m); v.Press(Key::Next); v.Build(m);
		std::vector<int> seen(v.Widgets().size(), 0), queue(1, 0); seen[0] = 1;
		for (std::size_t q = 0; q < queue.size(); ++q)
			for (Key k : { Key::Up, Key::Down, Key::Left, Key::Right })
			{
				View c = v; while (c.Focus() != queue[q]) c.Press(Key::Next);
				c.Press(k); if (!seen[c.Focus()]) { seen[c.Focus()] = 1; queue.push_back(c.Focus()); }
			}
		for (std::size_t i = 0; i < seen.size(); ++i) if (!seen[i]) { std::printf("unreachable action %d value %d\n", int(v.Widgets()[i].action), v.Widgets()[i].value); assert(false); }
	}

	// feedback: partial success and silence are both visible
	{
		View v; v.Open(); const Model m = Make(3, 6);
		Admin::Reply r; r.result = Admin::Result::Added; r.done = 1; r.asked = 3; v.Answer(r);
		assert(Shows(v.Build(m), "Добавлено 1 из 3"));
		v.Sent(10); assert(!v.Tick(12) && v.Tick(13.5f) && Shows(v.Build(m), "Сервер не ответил") && !v.Tick(20));
		v.Sent(20); v.Answer(r); assert(!v.Tick(30));
	}

	// without rights or support there is nothing to press but Close
	{
		View v; v.Open(); Model m = Make(3, 6); m.allowed = false;
		assert(Shows(v.Build(m), "wb_admin_login") && v.Widgets().size() == 1 && v.Widgets()[0].action == Action::Close);
		m.supported = false; v.Build(m); assert(v.Widgets().size() == 1);
	}
	std::puts("BotPanelViewTests OK");
}
