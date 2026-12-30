#include "PortIncludes.h"
#include "CryGame/Bots/BotPanel.h"
#include "CryGame/Bots/BotPanelView.h"
#include "CryGame/Bots/BotManager.h"
#include "CryCommon/CryAction/IActorSystem.h"
#include "CryCommon/CryInput/IInput.h"
#include "CryCommon/CryRenderer/IRenderer.h"
#include "CryCommon/CrySystem/IConsole.h"
#include "CryCommon/CrySystem/IFlashPlayer.h"
#include "CryCommon/CrySystem/ISystem.h"
#include "CryGame/Actors/Actor.h"
#include "CryGame/Game.h"
#include "CryGame/GameCVars.h"
#include "CryGame/GameRules.h"
#include "CryGame/Menus/FlashMenuScreen.h"
#include "CrySystem/HardwareMouse.h"
#include "Library/WinAPI.h"
#include "Library/StringTools.h"

namespace WarsBots
{
namespace
{
const char* const kMovie = "Libs/UI/HUD_BotPanel.gfx";   // Tools/BotPanel/make_gfx.py
const char kPools[] = { 'L', 'C', 'R' };                 // text slots by alignment
const int kPoolSize[] = { 110, 90, 24 };                 // must match make_gfx.py
const float kNominalSize = 20.f;
const float kTabX = 1010, kTabY = 24, kTabW = 160, kTabH = 40;

CGameRules* Rules() { return g_pGame ? g_pGame->GetGameRules() : nullptr; }
EntityId ClientId() { IActor* actor = g_pGame->GetIGameFramework()->GetClientActor(); return actor ? actor->GetEntityId() : 0; }
bool ServerInfo(CGameRules& rules, Admin::ServerInfo& info)
{
	int packed = 0;
	if (!rules.GetSynchedGlobalValue(TSynchedKey(Admin::kKeyServer), packed)) return false;
	info = Admin::UnpackServer(packed);
	return info.version == Admin::kVersion;
}
bool HasRights(CGameRules& rules)
{
	int rights = 0;
	const EntityId me = ClientId();
	return me && rules.GetSynchedEntityValue(me, TSynchedKey(Admin::kKeyRights), rights) && rights == 1;
}
}

struct BotPanel::Impl final : public IInputEventListener
{
	struct Slot { bool visible = false; Panel::Text text; };

	bool OnHotkey();
	void Open();
	void Close();
	void Update(float dt, bool inMenu);
	bool OnPointerDown(int x, int y);
	void Login(const char* password);
	bool OnInputEvent(const SInputEvent& event) override;

	bool Load();
	void Release();
	void Send(const std::string& request);
	Panel::Model ReadModel(CGameRules& rules) const;
	Panel::Scene MenuTab(bool hover) const;
	void Draw(const Panel::Scene& scene);
	void SetSlot(char pool, int index, const Panel::Text* text);
	bool ToStage(int& x, int& y) const;
	static Panel::Theme ReadTheme();
	static bool Russian();

	CFlashMenuScreen m_movie;
	Panel::View m_view;
	bool m_open = false, m_dirty = true, m_failed = false, m_tab = false, m_tabHover = false;
	int m_width = 0, m_height = 0;
	int m_lastReply = 0;
	std::string m_signature;
	std::vector<Slot> m_slots[3];
};

BotPanel::BotPanel() : m_impl(std::make_shared<Impl>()) {}
bool BotPanel::IsOpen() const { return m_impl->m_open; }
void BotPanel::Toggle() { if (m_impl->m_open) m_impl->Close(); else m_impl->Open(); }
bool BotPanel::OnHotkey() { return m_impl->OnHotkey(); }
void BotPanel::Close() { m_impl->Close(); }
void BotPanel::Update(float dt, bool inMenu) { m_impl->Update(dt, inMenu); }
bool BotPanel::OnPointerDown(int x, int y) { return m_impl->OnPointerDown(x, y); }
void BotPanel::Login(const char* password) { m_impl->Login(password); }

bool BotPanel::Impl::OnHotkey()
{
	CGameRules* rules = Rules();
	Admin::ServerInfo info;
	if (!m_open && (!rules || !ServerInfo(*rules, info))) return false;
	if (m_open) Close(); else Open();
	return true;
}

void BotPanel::Impl::Open()
{
	CGameRules* rules = Rules();
	if (m_open || !rules || !ClientId() || !Load()) return;
	m_open = m_dirty = true;
	m_view.Open();
	m_view.theme = ReadTheme();
	m_view.russian = Russian();
	m_signature.clear();
	m_lastReply = 0;
	rules->GetSynchedEntityValue(ClientId(), TSynchedKey(Admin::kKeyReply), m_lastReply);
	if (gEnv->pInput)
	{
		gEnv->pInput->ClearKeyState();
		gEnv->pInput->SetExclusiveListener(this);   // like the chat: nothing reaches the game or the menu below
	}
	HardwareMouse::GetInstance().IncrementCounter();
}

void BotPanel::Impl::Close()
{
	if (!m_open) return;
	m_open = false;
	m_dirty = true;
	if (gEnv->pInput && gEnv->pInput->GetExclusiveListener() == this)
	{
		gEnv->pInput->ClearKeyState();
		gEnv->pInput->SetExclusiveListener(nullptr);
	}
	HardwareMouse::GetInstance().DecrementCounter();
}

bool BotPanel::Impl::Load()
{
	if (m_movie.IsLoaded()) return true;
	if (m_failed) return false;
	if (!m_movie.Load(kMovie))
	{
		m_failed = true;
		CryLogAlways("$4[WarsBots] Bot panel: cannot load %s", kMovie);
		return false;
	}
	for (int pool = 0; pool < 3; ++pool) m_slots[pool].assign(kPoolSize[pool], Slot());
	m_width = m_height = 0;
	return true;
}

void BotPanel::Impl::Release()
{
	Close();
	if (m_movie.IsLoaded()) m_movie.Unload();
	m_failed = m_tab = false;
	m_lastReply = 0;
}

bool BotPanel::Impl::ToStage(int& x, int& y) const
{
	int cw, ch;
	if (!WinAPI::Window::GetClientSize(gEnv->pRenderer->GetHWND(), cw, ch)
		|| !Panel::ClientToRender(x, y, cw, ch, m_width, m_height))
		return false;
	m_movie.GetFlashPlayer()->ScreenToClient(x, y);
	return true;
}

void BotPanel::Impl::Update(float dt, bool inMenu)
{
	CGameRules* rules = Rules();
	if (!rules || !ClientId())
	{
		if (m_open || m_movie.IsLoaded()) Release();
		return;
	}
	Admin::ServerInfo info;
	const bool supported = ServerInfo(*rules, info);

	int reply = 0;
	if (supported && rules->GetSynchedEntityValue(ClientId(), TSynchedKey(Admin::kKeyReply), reply) && reply != m_lastReply)
	{
		m_lastReply = reply;
		const Admin::Reply r = Admin::UnpackReply(reply);
		if (m_open) { m_view.Answer(r); m_dirty = true; }
		else if (r.result == Admin::Result::LoggedIn) CryLogAlways("$3[WarsBots] Admin login accepted. F9 opens the bot panel.");
		else if (r.result == Admin::Result::BadPassword) CryLogAlways("$4[WarsBots] Admin login refused.");
	}

	m_tab = !m_open && inMenu && supported && HasRights(*rules) && Load();
	if (!m_open && !m_tab) { m_dirty = true; return; }

	const int width = gEnv->pRenderer->GetWidth(), height = gEnv->pRenderer->GetHeight();
	if (width != m_width || height != m_height) { m_width = width; m_height = height; m_movie.UpdateRatio(); }

	float x = 0, y = 0;
	HardwareMouse::GetInstance().GetHardwareMouseClientPosition(&x, &y);
	int ix = int(x), iy = int(y);
	const Vec2 pointer = ToStage(ix, iy) ? Vec2(float(ix), float(iy)) : Vec2(-1.f, -1.f);
	if (m_open)
	{
		const std::string request = m_view.TakeRequest();
		const float now = gEnv->pTimer->GetAsyncTime().GetSeconds();
		if (!request.empty()) { Send(request); m_view.Sent(now); }
		if (m_view.Tick(now)) m_dirty = true;
		if (m_view.WantsClose()) { Close(); return; }
		const int hover = m_view.Hover();
		m_view.SetPointer(pointer.x, pointer.y);
		if (hover != m_view.Hover()) m_dirty = true;

		const Panel::Model model = ReadModel(*rules);
		std::string signature = std::to_string(model.supported) + std::to_string(model.allowed) + std::to_string(model.teams) + ":" + std::to_string(model.max);
		for (const Panel::Bot& b : model.bots)
			signature += "|" + b.name + "," + std::to_string(b.number * 64 + int(b.skill) * 16 + b.team) + "," + std::to_string(int(b.style)) + "," + std::to_string(b.kills) + "," + std::to_string(b.deaths);
		if (signature != m_signature) { m_signature.swap(signature); m_dirty = true; }
		if (m_dirty) Draw(m_view.Build(model));
	}
	else
	{
		const bool hover = pointer.x >= kTabX && pointer.x < kTabX + kTabW && pointer.y >= kTabY && pointer.y < kTabY + kTabH;
		if (hover != m_tabHover) { m_tabHover = hover; m_dirty = true; }
		if (m_dirty) Draw(MenuTab(hover));
	}
	m_dirty = false;
	m_movie.GetFlashPlayer()->Advance(dt);
	m_movie.GetFlashPlayer()->Render();
}

bool BotPanel::Impl::OnPointerDown(int x, int y)
{
	if ((!m_tab && !m_open) || !m_movie.IsLoaded() || !ToStage(x, y)) return m_open;
	if (m_open)
	{
		m_view.SetPointer(float(x), float(y));
		m_view.Click(float(x), float(y));
		m_dirty = true;
		return true;
	}
	if (x < kTabX || x >= kTabX + kTabW || y < kTabY || y >= kTabY + kTabH) return false;
	Open();
	return true;
}

bool BotPanel::Impl::OnInputEvent(const SInputEvent& event)
{
	if (!m_open || event.state != eIS_Pressed || gEnv->pConsole->GetStatus()) return false;
	using Panel::Key;
	switch (event.keyId)
	{
	case eKI_F9: Close(); return true;
	case eKI_Escape: case eKI_XI_B: m_view.Press(Key::Back); break;
	case eKI_Up: case eKI_XI_DPadUp: m_view.Press(Key::Up); break;
	case eKI_Down: case eKI_XI_DPadDown: m_view.Press(Key::Down); break;
	case eKI_Left: case eKI_XI_DPadLeft: m_view.Press(Key::Left); break;
	case eKI_Right: case eKI_XI_DPadRight: m_view.Press(Key::Right); break;
	case eKI_Tab: m_view.Press(event.modifiers & eMM_Shift ? Key::Previous : Key::Next); break;
	case eKI_Enter: case eKI_NP_Enter: case eKI_Space: case eKI_XI_A: m_view.Press(Key::Accept); break;
	case eKI_Mouse1: return true; // handled once via HardwareMouse, like the menu
	default: return false;
	}
	m_dirty = true;
	return true;
}

void BotPanel::Impl::Send(const std::string& request)
{
	CGameRules* rules = Rules();
	const EntityId me = ClientId();
	Admin::ServerInfo info;
	// Never talk to a server that would show the request as an ordinary chat line.
	if (!rules || !me || !ServerInfo(*rules, info)) return;
	if (gEnv->bServer) g_pGame->GetBotManager().HandleAdminRequest(rules->GetChannelId(me), request.c_str());
	else rules->SendChatMessage(eChatToTarget, me, me, request.c_str());
}

void BotPanel::Impl::Login(const char* password)
{
	CGameRules* rules = Rules();
	Admin::ServerInfo info;
	if (!rules || !ServerInfo(*rules, info)) { CryLogAlways("$4[WarsBots] This server has no bot administration."); return; }
	Send(std::string(Admin::kPrefix) + "login " + password);
}

Panel::Model BotPanel::Impl::ReadModel(CGameRules& rules) const
{
	Panel::Model model;
	Admin::ServerInfo info;
	model.supported = ServerInfo(rules, info);
	if (!model.supported) return model;
	model.allowed = HasRights(rules);
	model.max = info.max;
	model.teams = info.teams;
	IActorIteratorPtr it = g_pGame->GetIGameFramework()->GetIActorSystem()->CreateActorIterator();
	while (IActor* actor = it->Next())
	{
		const EntityId id = actor->GetEntityId();
		int packed = 0;
		if (!rules.GetSynchedEntityValue(id, TSynchedKey(Admin::kKeyBot), packed)) continue;
		const Admin::BotInfo b = Admin::UnpackBot(packed);
		Panel::Bot bot;
		bot.number = b.number; bot.skill = b.skill; bot.style = b.style;
		bot.team = rules.GetTeam(id);
		bot.name = actor->GetEntity()->GetName();
		const std::size_t profile = bot.name.find(" [");   // wb_bot_name_profile repeats the next columns
		if (profile != std::string::npos) bot.name.resize(profile);
		rules.GetSynchedEntityValue(id, TSynchedKey(100), bot.kills);
		rules.GetSynchedEntityValue(id, TSynchedKey(101), bot.deaths);
		model.bots.push_back(bot);
	}
	std::sort(model.bots.begin(), model.bots.end(), [](const Panel::Bot& a, const Panel::Bot& b) { return a.number < b.number; });
	return model;
}

Panel::Theme BotPanel::Impl::ReadTheme()
{
	Panel::Theme theme;
	theme.text = g_pGameCVars->hud_colorText;
	theme.line = g_pGameCVars->hud_colorLine;
	theme.over = g_pGameCVars->hud_colorOver;
	return theme;
}

bool BotPanel::Impl::Russian()
{
	const char* language = gEnv->pSystem->GetLocalizationManager()->GetLanguage();
	return language && !_stricmp(language, "russian");
}

Panel::Scene BotPanel::Impl::MenuTab(bool hover) const
{
	const Panel::Theme theme = ReadTheme();
	Panel::Scene scene;
	const int accent = hover ? theme.over : theme.text;
	Panel::Poly frame;
	frame.points = { {kTabX, kTabY}, {kTabX + kTabW, kTabY}, {kTabX + kTabW, kTabY + kTabH}, {kTabX + 10, kTabY + kTabH}, {kTabX, kTabY + kTabH - 10} };
	frame.fill = theme.dark; frame.fillAlpha = 0.8f; frame.line = hover ? theme.over : theme.line; frame.lineAlpha = 1;
	Panel::Poly bar;
	bar.points = { {kTabX, kTabY}, {kTabX + kTabW, kTabY}, {kTabX + kTabW, kTabY + 3}, {kTabX, kTabY + 3} };
	bar.fill = accent; bar.fillAlpha = 0.9f;
	Panel::Text text;
	text.x = kTabX + kTabW / 2; text.y = kTabY + 7; text.size = 20; text.align = Panel::Align::Center; text.color = accent;
	text.value = Russian() ? "БОТЫ  F9" : "BOTS  F9";
	scene.polys = { frame, bar };
	scene.texts = { text };
	return scene;
}

void BotPanel::Impl::Draw(const Panel::Scene& scene)
{
	m_movie.Invoke("_root.g.clear");
	for (const Panel::Poly& p : scene.polys)
	{
		if (p.points.size() < 3) continue;
		if (p.lineAlpha > 0) { const SFlashVarValue line[] = { 1, p.line, int(p.lineAlpha * 100) }; m_movie.Invoke("_root.g.lineStyle", line, 3); }
		else m_movie.Invoke("_root.g.lineStyle");
		const SFlashVarValue fill[] = { p.fill, int(p.fillAlpha * 100) };
		m_movie.Invoke("_root.g.beginFill", fill, 2);
		const SFlashVarValue start[] = { p.points[0].first, p.points[0].second };
		m_movie.Invoke("_root.g.moveTo", start, 2);
		for (std::size_t i = 1; i <= p.points.size(); ++i)
		{
			const auto& q = p.points[i % p.points.size()];
			const SFlashVarValue to[] = { q.first, q.second };
			m_movie.Invoke("_root.g.lineTo", to, 2);
		}
		m_movie.Invoke("_root.g.endFill");
	}
	int used[3] = {};
	for (const Panel::Text& t : scene.texts) { const int pool = int(t.align); SetSlot(kPools[pool], used[pool]++, &t); }
	for (int pool = 0; pool < 3; ++pool)
		for (int i = used[pool]; i < kPoolSize[pool]; ++i) SetSlot(kPools[pool], i, nullptr);
}

void BotPanel::Impl::SetSlot(char poolName, int index, const Panel::Text* text)
{
	const int pool = poolName == 'L' ? 0 : poolName == 'C' ? 1 : 2;
	if (index >= kPoolSize[pool]) return;
	Slot& slot = m_slots[pool][index];
	if (!text && !slot.visible) return;
	const std::string path = std::string("_root.") + poolName + std::to_string(index);
	const auto set = [&](const char* name, const SFlashVarValue& value) { m_movie.SetVariable((path + name).c_str(), value); };
	if (!slot.visible || !text) set("._visible", text != nullptr);
	if (text)
	{
		const Panel::Text& was = slot.text;
		const bool fresh = !slot.visible;
		if (fresh || was.x != text->x) set("._x", text->x);
		if (fresh || was.y != text->y) set("._y", text->y);
		if (fresh || was.size != text->size) { set("._xscale", text->size / kNominalSize * 100.f); set("._yscale", text->size / kNominalSize * 100.f); }
		if (fresh || was.alpha != text->alpha) set("._alpha", text->alpha * 100.f);
		if (fresh || was.color != text->color) set(".t.textColor", text->color);
		if (fresh || was.value != text->value) { const std::wstring wide = StringTools::ToWide(text->value); set(".t.text", wide.c_str()); }
		slot.text = *text;
	}
	slot.visible = text != nullptr;
}
}
