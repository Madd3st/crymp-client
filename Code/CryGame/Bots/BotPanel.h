// In-game bot administration panel (client): Flash output, input capture, model from the synched storage.
// What it looks like and how it reacts is BotPanelView.h; what the server accepts is BotAdmin.h.
// The implementation stays in BotPanel.cpp: only that file is compiled as UTF-8 and may see the Russian texts.
#pragma once
#include <memory>

namespace WarsBots
{
class BotPanel final
{
public:
	BotPanel();
	bool IsOpen() const;
	void Toggle();
	// F9: only where the server offers bot administration, so the key stays free everywhere else.
	bool OnHotkey();
	void Close();
	// After the menus are drawn. inMenu: the pause menu is on screen, so its BOTS tab is offered to administrators.
	void Update(float dt, bool inMenu);
	bool OnPointerDown(int x, int y); // client pixels, consumed by the panel or its menu tab
	void Login(const char* password);

private:
	struct Impl;
	std::shared_ptr<Impl> m_impl;
};
}
