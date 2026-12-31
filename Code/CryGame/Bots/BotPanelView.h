// Bot panel: state, layout and navigation. Emits polygons and text on the 1366x768 stage of the game menus; BotPanel draws
// them with the menu font through Flash. Pure logic, no engine types; Tests/BotPanelViewTests.cpp. UTF-8 literals: compile with /utf-8.
#pragma once
#include <algorithm>
#include <cmath>
#include <deque>
#include <string>
#include <utility>
#include <vector>
#include "CryGame/Bots/BotAdmin.h"

namespace WarsBots {
namespace Panel {

constexpr float kStageW = 1366.f, kStageH = 768.f;

// Hardware mouse positions are client pixels. Flash expects renderer pixels
// before it compensates for the movie viewport (including letterboxing).
inline bool ClientToRender(int& x, int& y, int cw, int ch, int rw, int rh)
{
	if (cw <= 0 || ch <= 0 || rw <= 0 || rh <= 0 || x < 0 || y < 0 || x >= cw || y >= ch)
		return false;
	x = int(static_cast<long long>(x) * rw / cw);
	y = int(static_cast<long long>(y) * rh / ch);
	return true;
}

struct Theme { int text = 0xBCFFA1, line = 0x44633E, over = 0xD78B10, dark = 0x10160C, danger = 0xE0523A; }; // hud_color* defaults

enum class Align { Left, Center, Right };
struct Poly { std::vector<std::pair<float, float>> points; int fill = 0; float fillAlpha = 0; int line = 0; float lineAlpha = 0; };
struct Text { float x = 0, y = 0, size = 0; Align align = Align::Left; int color = 0; float alpha = 1; std::string value; }; // UTF-8, y = top
struct Scene { std::vector<Poly> polys; std::vector<Text> texts; };

struct Bot { int number = 0, team = 0, kills = 0, deaths = 0; BotSkill skill = BotSkill::Normal; BotStyle style = BotStyle::Universal; std::string name; };
struct Model
{
	bool supported = false;   // the server publishes bot administration
	bool allowed = false;     // this player may manage bots
	bool teams = false;
	int max = 0;
	std::vector<Bot> bots;    // by number
};

enum class Key { Up, Down, Left, Right, Next, Previous, Accept, Back };
enum class Action { None, Count, Skill, Style, Team, Add, AllSkill, Limit, AskClear, Clear, CancelClear, BotSkillStep, Remove, Close };

class View
{
public:
	Theme theme;
	bool russian = true;

	bool WantsClose() const { return m_close; }
	void Open() { m_close = false; m_confirm = false; m_hover = m_focus = -1; m_message.clear(); m_requests.clear(); m_waiting = 0; }

	// Request text to send to the server; empty when there is nothing to send.
	std::string TakeRequest()
	{
		if (m_requests.empty()) return {};
		std::string r = std::move(m_requests.front());
		m_requests.pop_front();
		return r;
	}

	void SetPointer(float x, float y)
	{
		const int hit = Hit(x, y);
		if (hit != m_hover) { m_hover = hit; if (hit >= 0) m_focus = -1; }
	}
	void Click(float x, float y)
	{
		const int hit = Hit(x, y);
		if (m_confirm && (hit < 0 || (m_widgets[hit].action != Action::Clear && m_widgets[hit].action != Action::CancelClear))) m_confirm = false;
		if (hit >= 0) Run(m_widgets[hit]);
	}
	void Press(Key key)
	{
		switch (key)
		{
		case Key::Back: if (m_confirm) m_confirm = false; else m_close = true; return;
		case Key::Accept: { const int f = m_focus >= 0 ? m_focus : m_hover; if (f >= 0 && f < int(m_widgets.size())) Run(m_widgets[f]); return; }
		case Key::Next: Cycle(1); return;
		case Key::Previous: Cycle(-1); return;
		default: Move(key);
		}
	}

	// Feedback line. `now` in seconds: a request without an answer turns into a visible failure, not into silence.
	void Sent(float now) { m_waiting = now + 3.f; }
	void Answer(const Admin::Reply& r)
	{
		using R = Admin::Result;
		m_waiting = 0;
		const auto n = [](int v) { return std::to_string(v); };
		m_error = r.result == R::BadPassword || r.result == R::Denied || r.result == R::NotFound || r.result == R::BadRequest || (r.result == R::Added && r.done < r.asked);
		switch (r.result)
		{
		case R::Added:
			m_message = r.done == r.asked ? T("Добавлено: ", "Added: ") + n(r.done)
				: T("Добавлено ", "Added ") + n(r.done) + T(" из ", " of ") + n(r.asked) + T(": нет свободного места для появления", ": no free spawn point");
			break;
		case R::Removed: m_message = T("Бот удалён", "Bot removed"); break;
		case R::Cleared: m_message = T("Все боты удалены", "All bots removed"); break;
		case R::SkillSet: m_message = T("Сложность изменена", "Difficulty changed"); break;
		case R::LimitSet: m_message = T("Лимит: ", "Limit: ") + n(r.done); break;
		case R::LoggedIn: m_message = T("Вход выполнен", "Logged in"); break;
		case R::BadPassword: m_message = T("Неверный пароль", "Wrong password"); break;
		case R::Denied: m_message = T("Нет прав администратора", "No admin rights"); break;
		case R::NotFound: m_message = T("Этого бота уже нет", "This bot is already gone"); break;
		default: m_message = T("Сервер не понял запрос", "The server rejected the request"); break;
		}
	}
	bool Tick(float now) // true when the picture changed
	{
		if (!m_waiting || now < m_waiting) return false;
		m_waiting = 0; m_error = true; m_message = T("Сервер не ответил", "No answer from the server");
		return true;
	}

	const Scene& Build(const Model& model)
	{
		m_model = model;
		m_count = std::max(1, std::min(m_count, std::max(1, Free())));
		if (m_model.bots.empty()) m_confirm = false;
		const std::vector<Widget> old = m_widgets;
		Layout();             // where the controls are now
		Keep(old, m_hover);
		Keep(old, m_focus);
		Layout();             // drawn with the right one highlighted
		return m_scene;
	}

	struct Widget { float x, y, w, h; Action action; int value, number; };
	const std::vector<Widget>& Widgets() const { return m_widgets; }
	int Focus() const { return m_focus; }
	int Hover() const { return m_hover; }

private:
	static constexpr float X0 = 183, Y0 = 82, X1 = 1183, Y1 = 694, L0 = 203, L1 = 503, R0 = 543, R1 = 1163;

	std::string T(const char* ru, const char* en) const { return russian ? ru : en; }
	std::string SkillName(int s) const
	{
		static const char* ru[] = { "НОВИЧОК", "ОБЫЧНЫЙ", "ВЕТЕРАН", "ЭЛИТА" }; static const char* en[] = { "BEGINNER", "NORMAL", "VETERAN", "ELITE" };
		return s >= 0 && s < 4 ? T(ru[s], en[s]) : "?";
	}
	std::string StyleName(int s) const
	{
		static const char* ru[] = { "РАЗНЫЕ", "УНИВЕРСАЛ", "ШТУРМОВИК", "СТРЕЛОК", "ФЛАНГОВЫЙ", "ЗАЩИТНИК", "ОХОТНИК" };
		static const char* en[] = { "MIXED", "UNIVERSAL", "ASSAULT", "MARKSMAN", "FLANKER", "DEFENDER", "HUNTER" };
		return s >= -1 && s < 6 ? T(ru[s + 1], en[s + 1]) : "?";
	}
	std::string TeamName(int t) const { return t == 1 ? T("КНДР", "NK") : t == 2 ? T("США", "US") : T("АВТО", "AUTO"); }

	int Free() const
	{
		int free = m_model.max - int(m_model.bots.size());
		if (m_model.teams && m_team)
		{
			int slots = 0;
			for (int n = 1; n <= Admin::kSlots; ++n)
				if (TeamForSlot(n) == m_team && std::none_of(m_model.bots.begin(), m_model.bots.end(), [n](const Bot& b) { return b.number == n; })) ++slots;
			free = std::min(free, slots);
		}
		return std::max(0, free);
	}

	// ---- input
	int Hit(float x, float y) const
	{
		for (int i = 0; i < int(m_widgets.size()); ++i)
		{ const Widget& w = m_widgets[i]; if (x >= w.x && x < w.x + w.w && y >= w.y && y < w.y + w.h) return i; }
		return -1;
	}
	void Cycle(int step)
	{
		const int n = int(m_widgets.size());
		if (n) m_focus = m_focus < 0 ? (step > 0 ? 0 : n - 1) : (m_focus + step + n) % n;
	}
	void Move(Key key)
	{
		if (m_focus < 0) { if (m_hover >= 0) m_focus = m_hover; else { Cycle(1); return; } }
		const Widget from = m_widgets[m_focus];
		const bool horizontal = key == Key::Left || key == Key::Right;
		const float sign = key == Key::Left || key == Key::Up ? -1.f : 1.f;
		float best = 1e9f; int next = -1;
		for (int i = 0; i < int(m_widgets.size()); ++i)
		{
			const Widget& w = m_widgets[i];
			const float dx = w.x + w.w / 2 - from.x - from.w / 2, dy = w.y + w.h / 2 - from.y - from.h / 2;
			const float along = sign * (horizontal ? dx : dy), across = std::abs(horizontal ? dy : dx);
			if (along < 2.f) continue;
			const float score = along + across * 3.f;
			if (score < best) { best = score; next = i; }
		}
		if (next >= 0) m_focus = next;
	}
	// Rows shift when bots come and go: follow the control, never the index, or Enter would remove a different bot.
	void Keep(const std::vector<Widget>& old, int& index) const
	{
		if (index < 0 || index >= int(old.size())) { index = -1; return; }
		const Widget was = old[index];
		index = -1;
		for (int i = 0; i < int(m_widgets.size()); ++i)
		{
			const Widget& w = m_widgets[i];
			if (w.action != was.action || w.number != was.number) continue;
			if (w.x == was.x && w.y == was.y) { index = i; return; }
			if (w.value == was.value) index = i;
		}
	}
	void Run(const Widget& w)
	{
		const auto n = [](int v) { return std::to_string(v); };
		const std::string prefix = Admin::kPrefix;
		switch (w.action)
		{
		case Action::Count: m_count = w.value; break;
		case Action::Skill: m_skill = w.value; break;
		case Action::Style: m_style = w.value; break;
		case Action::Team: m_team = w.value; break;
		case Action::Add: m_requests.push_back(prefix + "add " + n(m_count) + " " + n(m_skill) + " " + n(m_style) + " " + n(m_model.teams ? m_team : 0)); break;
		case Action::AllSkill: m_requests.push_back(prefix + "skill 0 " + n(w.value)); break;
		case Action::Limit: m_requests.push_back(prefix + "limit " + n(w.value)); break;
		case Action::AskClear: m_confirm = true; break;
		case Action::Clear: m_confirm = false; m_requests.push_back(prefix + "clear"); break;
		case Action::CancelClear: m_confirm = false; break;
		case Action::BotSkillStep: m_requests.push_back(prefix + "skill " + n(w.number) + " " + n(w.value)); break;
		case Action::Remove: m_requests.push_back(prefix + "remove " + n(w.number)); break;
		case Action::Close: m_close = true; break;
		default: break;
		}
	}

	// ---- drawing
	void Shape(std::vector<std::pair<float, float>> p, int fill, float fa, int line = 0, float la = 0)
	{ Poly s; s.points = std::move(p); s.fill = fill; s.fillAlpha = fa; s.line = line; s.lineAlpha = la; m_scene.polys.push_back(std::move(s)); }
	void Box(float x, float y, float w, float h, int fill, float fa, int line = 0, float la = 0)
	{ Shape({ {x, y}, {x + w, y}, {x + w, y + h}, {x, y + h} }, fill, fa, line, la); }
	void Label(float x, float y, float size, const std::string& s, int color, Align a = Align::Left, float alpha = 1)
	{ Text t; t.x = x; t.y = y; t.size = size; t.align = a; t.color = color; t.alpha = alpha; t.value = s; m_scene.texts.push_back(std::move(t)); }

	enum class Look { Button, Segment, Arrow, Quiet, Danger };
	// One control of every kind: the same hover, focus, selected and disabled treatment everywhere.
	void Control(float x, float y, float w, float h, const std::string& text, Action action, int value, bool enabled, Look look, bool selected = false, int number = 0)
	{
		bool lit = false;
		if (enabled)
		{
			m_widgets.push_back({ x, y, w, h, action, value, number });
			lit = int(m_widgets.size()) - 1 == (m_focus >= 0 ? m_focus : m_hover);
		}
		const int accent = lit ? theme.over : look == Look::Danger ? theme.danger : theme.text;
		const float cut = look == Look::Button || look == Look::Danger ? 10.f : 0.f;
		const float alpha = enabled || selected ? 1.f : 0.35f;
		if (look != Look::Quiet)
		{
			const int line = lit ? theme.over : look == Look::Danger ? theme.danger : theme.line;
			const int fill = selected ? theme.text : lit ? theme.over : theme.line;
			Shape({ {x, y}, {x + w, y}, {x + w, y + h}, {x + cut, y + h}, {x, y + h - cut} }, fill, selected ? 0.9f : lit ? 0.22f : 0.18f * alpha, line, lit ? 1.f : 0.9f * alpha);
			if (cut > 0) Box(x, y, w, 3, accent, 0.9f * alpha);
			if (selected && lit) Box(x, y + h - 3, w, 3, theme.over, 1);
		}
		if (action == Action::Remove) // the menu font has no cross glyph
		{
			const float cx = x + w / 2, cy = y + h / 2, a = 6, b = 1.2f;
			Shape({ {cx - a - b, cy - a + b}, {cx - a + b, cy - a - b}, {cx + a + b, cy + a - b}, {cx + a - b, cy + a + b} }, accent, 1);
			Shape({ {cx - a + b, cy + a + b}, {cx - a - b, cy + a - b}, {cx + a - b, cy - a - b}, {cx + a + b, cy - a + b} }, accent, 1);
			return;
		}
		const float size = look == Look::Button || look == Look::Danger ? 20.f : 17.f;
		Label(x + w / 2, y + (h - size * 1.2f) / 2 - 1, size, text, selected ? theme.dark : accent, Align::Center, alpha);
	}
	void Stepper(float x, float y, float w, float h, const std::string& text, Action action, int down, bool canDown, int up, bool canUp, bool arrows, int number = 0)
	{
		Box(x + h, y, w - 2 * h, h, theme.line, 0.08f, theme.line, 0.6f);
		Control(x, y, h, h, arrows ? "‹" : "–", action, down, canDown, Look::Arrow, false, number);
		Label(x + w / 2, y + (h - 17 * 1.2f) / 2 - 1, 17, text, theme.text, Align::Center);
		Control(x + w - h, y, h, h, arrows ? "›" : "+", action, up, canUp, Look::Arrow, false, number);
	}

	void Layout()
	{
		m_scene = Scene();
		m_widgets.clear();
		Frame();
		if (!m_model.supported)
			Notice(T("УПРАВЛЕНИЕ БОТАМИ НЕДОСТУПНО", "BOT CONTROL IS UNAVAILABLE"), T("На этом сервере нет WarsBots или боты выключены.", "This server has no WarsBots or bots are disabled."));
		else if (!m_model.allowed)
			Notice(T("НУЖНЫ ПРАВА АДМИНИСТРАТОРА", "ADMIN RIGHTS REQUIRED"), T("Откройте консоль и введите: wb_admin_login пароль", "Open the console and type: wb_admin_login password"));
		else { AddForm(); AllBots(); Table(); }
	}
	void Frame()
	{
		Box(-400, 0, kStageW + 800, kStageH, 0, 0.45f);
		const float cut = 36;
		Shape({ {X0, Y0}, {X1 - cut, Y0}, {X1, Y0 + cut}, {X1, Y1}, {X0, Y1} }, 0x060A06, 0.86f, theme.line, 1);
		Label(L0, Y0 + 9, 28, T("УПРАВЛЕНИЕ БОТАМИ", "BOT CONTROL"), theme.text);
		Box(X0, Y0 + 50, X1 - X0, 1, theme.line, 1);
		Box(X0, Y1 - 38, X1 - X0, 1, theme.line, 1);
		if (m_model.supported)
			Label(X1 - 50, Y0 + 14, 20, T("БОТОВ ", "BOTS ") + std::to_string(m_model.bots.size()) + " / " + std::to_string(m_model.max), theme.text, Align::Right);
		if (!m_message.empty() && m_model.supported) Label(L0, Y1 - 31, 17, m_message, m_error ? theme.danger : theme.text);
	}
	void Footer() { Control(X1 - 150, Y1 - 34, 130, 30, T("ESC  ЗАКРЫТЬ", "ESC  CLOSE"), Action::Close, 0, true, Look::Quiet); }
	void Notice(const std::string& title, const std::string& text)
	{
		Label(kStageW / 2, 340, 24, title, theme.text, Align::Center);
		Label(kStageW / 2, 376, 18, text, theme.text, Align::Center, 0.75f);
		Footer();
	}
	void Section(float x, float y, const std::string& s) { Label(x, y, 20, s, theme.text); }
	void Caption(float x, float y, const std::string& s) { Label(x, y, 16, s, theme.text, Align::Left, 0.7f); }

	void AddForm()
	{
		const int free = Free();
		float y = Y0 + 60;
		Section(L0, y, T("ДОБАВИТЬ", "ADD")); y += 32;
		Caption(L0, y + 5, T("КОЛИЧЕСТВО", "COUNT"));
		Stepper(L1 - 140, y, 140, 30, std::to_string(m_count), Action::Count, m_count - 1, m_count > 1, m_count + 1, m_count < free, false); y += 38;
		Caption(L0, y, T("СЛОЖНОСТЬ", "DIFFICULTY")); y += 22;
		for (int s = 0; s < 4; ++s) Control(L0 + s * 75.f, y, 75, 30, SkillName(s), Action::Skill, s, true, Look::Segment, s == m_skill);
		y += 38;
		Caption(L0, y, T("СТИЛЬ", "STYLE")); y += 22;
		Stepper(L0, y, 300, 30, StyleName(m_style), Action::Style, m_style > -1 ? m_style - 1 : 5, true, m_style < 5 ? m_style + 1 : -1, true, true); y += 38;
		if (m_model.teams)
		{
			Caption(L0, y, T("КОМАНДА", "TEAM")); y += 22;
			for (int t = 0; t < 3; ++t) Control(L0 + t * 100.f, y, 100, 30, TeamName(t), Action::Team, t, true, Look::Segment, t == m_team);
			y += 40;
		}
		std::string text;
		if (!free) text = int(m_model.bots.size()) >= m_model.max ? T("ДОСТИГНУТ ЛИМИТ БОТОВ", "BOT LIMIT REACHED") : T("В КОМАНДЕ НЕТ МЕСТ", "THE TEAM IS FULL");
		else text = T("ДОБАВИТЬ ", "ADD ") + std::to_string(m_count) + (m_count == 1 ? T(" БОТА", " BOT") : T(" БОТОВ", " BOTS"));
		Control(L0, y, 300, 40, text, Action::Add, 0, free > 0, Look::Button);
	}
	void AllBots()
	{
		const int count = int(m_model.bots.size());
		float y = 468;
		Box(L0, y - 10, L1 - L0, 1, theme.line, 1);
		Section(L0, y, T("ВСЕ БОТЫ", "ALL BOTS")); y += 32;
		Caption(L0, y, T("СЛОЖНОСТЬ", "DIFFICULTY")); y += 22;
		for (int s = 0; s < 4; ++s)
			Control(L0 + s * 75.f, y, 75, 30, SkillName(s), Action::AllSkill, s, count > 0, Look::Segment,
				count > 0 && std::all_of(m_model.bots.begin(), m_model.bots.end(), [s](const Bot& b) { return int(b.skill) == s; }));
		y += 38;
		Caption(L0, y + 5, T("ЛИМИТ НА СЕРВЕРЕ", "SERVER LIMIT"));
		Stepper(L1 - 140, y, 140, 30, std::to_string(m_model.max), Action::Limit, m_model.max - 1, m_model.max > std::max(1, count), m_model.max + 1, m_model.max < Admin::kSlots, false);
		y += 40;
		if (m_confirm)
		{
			Control(L0, y, 195, 40, T("УДАЛИТЬ: ", "REMOVE: ") + std::to_string(count), Action::Clear, 0, true, Look::Danger);
			Control(L0 + 203, y, 97, 40, T("ОТМЕНА", "CANCEL"), Action::CancelClear, 0, true, Look::Button);
		}
		else Control(L0, y, 300, 40, T("УДАЛИТЬ ВСЕХ", "REMOVE ALL"), Action::AskClear, 0, count > 0, Look::Button);
	}
	void Table()
	{
		Box(523, Y0 + 50, 1, Y1 - Y0 - 88, theme.line, 1);
		const float top = Y0 + 64, row = 30;
		if (m_model.bots.empty())
		{
			Label((R0 + R1) / 2, 340, 24, T("БОТОВ НЕТ", "NO BOTS"), theme.text, Align::Center);
			Label((R0 + R1) / 2, 376, 18, T("Выберите сложность слева и нажмите «Добавить».", "Choose a difficulty on the left and press Add."), theme.text, Align::Center, 0.75f);
			Footer();
			return;
		}
		Caption(R0 + 8, top, T("ИМЯ", "NAME"));
		if (m_model.teams) Caption(R0 + 128, top, T("КОМАНДА", "TEAM"));
		Caption(R0 + 210, top, T("СТИЛЬ", "STYLE"));
		Label(R0 + 382, top, 16, T("СЛОЖНОСТЬ", "DIFFICULTY"), theme.text, Align::Center, 0.7f);
		Label(R0 + 572, top, 16, T("УБИЙСТВА / СМЕРТИ", "KILLS / DEATHS"), theme.text, Align::Right, 0.7f);
		for (std::size_t i = 0; i < m_model.bots.size() && i < std::size_t(Admin::kSlots); ++i)
		{
			const Bot& b = m_model.bots[i];
			const float y = top + 24 + row * float(i), ty = y + 4;
			const int s = int(b.skill);
			if (!(i & 1)) Box(R0, y, R1 - R0, row, theme.line, 0.14f);
			Label(R0 + 8, ty, 17, b.name, theme.text);
			if (m_model.teams) Label(R0 + 128, ty, 17, TeamName(b.team), theme.text);
			Label(R0 + 210, ty, 17, StyleName(int(b.style)), theme.text);
			Stepper(R0 + 307, y + 2, 150, 26, SkillName(s), Action::BotSkillStep, s - 1, s > 0, s + 1, s < 3, true, b.number);
			Label(R0 + 572, ty, 17, std::to_string(b.kills) + " / " + std::to_string(b.deaths), theme.text, Align::Right);
			Control(R1 - 32, y + 2, 28, 26, "", Action::Remove, 0, true, Look::Quiet, false, b.number);
		}
		Footer();
	}

	Model m_model;
	Scene m_scene;
	std::vector<Widget> m_widgets;
	int m_hover = -1, m_focus = -1;
	int m_count = 1, m_skill = 1, m_style = -1, m_team = 0;
	bool m_confirm = false, m_close = false, m_error = false;
	float m_waiting = 0;
	// Several presses can precede the next Update. Dispatch one per frame in order.
	std::deque<std::string> m_requests;
	std::string m_message;
};

} // namespace Panel
} // namespace WarsBots
