"""Replay Win32 clicks through the production window cases, F9 interception and View."""
from pathlib import Path
import subprocess

root = Path(__file__).resolve().parents[1]
window = (root / "Code/CrySystem/GameWindow.cpp").read_text(encoding="utf-8")
menu = (root / "Code/CryGame/Menus/FlashMenuObject.cpp").read_text(encoding="utf-8")
cases = window[window.index("case WM_LBUTTONDOWN:"):window.index("case WM_ENTERMENULOOP:")]
handler = menu[menu.index("void CFlashMenuObject::OnHardwareMouseEvent"):]
handler = handler[:handler.index("SFlashCursorEvent::ECursorState")]

source = r'''
#include <cstdio>
#include "CryGame/Bots/BotPanelView.h"
#define WARSBOTS_EXPERIMENTAL_SPAWNER
enum EHARDWAREMOUSEEVENT { HARDWAREMOUSEEVENT_LBUTTONDOWN, HARDWAREMOUSEEVENT_LBUTTONUP,
                           HARDWAREMOUSEEVENT_LBUTTONDOUBLECLICK };
enum { WM_LBUTTONDOWN, WM_LBUTTONUP, WM_LBUTTONDBLCLK };
#define GET_X_LPARAM(p) ((p).x)
#define GET_Y_LPARAM(p) ((p).y)
struct Point { int x,y; };
namespace WarsBots {
struct BotPanel {
    Panel::View view;
    bool open = true;
    int hits = 0;
    bool IsOpen() const { return open; }
    bool OnPointerDown(int x, int y) {
        if (!open) return false;
        ++hits;
        view.SetPointer(float(x), float(y));
        view.Click(float(x), float(y));
        return true;
    }
};
}
struct Game {
    WarsBots::BotPanel panel;
    Game& GetBotManager() { return *this; }
    WarsBots::BotPanel& Panel() { return panel; }
} game, *g_pGame = &game;
struct CFlashMenuObject {
    bool m_bUpdate = false;
    int fallback = 0;
    void OnHardwareMouseEvent(int,int,EHARDWAREMOUSEEVENT);
    void Event(int x, int y, EHARDWAREMOUSEEVENT e) { OnHardwareMouseEvent(x,y,e); }
} menu;
struct Env { CFlashMenuObject* pHardwareMouse = &menu; } env, *gEnv = &env;
''' + handler + r'''
    ++fallback;
}
int dispatch(int msg, Point lParam) {
    switch (msg) {
''' + cases + r'''
    default: return -1;
    }
}
int main() {
    auto& p = game.panel;
    WarsBots::Panel::Model m;
    m.supported = m.allowed = true;
    m.max = 8;
    p.view.Open();
    p.view.Build(m);
    Point pos{};
    for (const auto& w : p.view.Widgets())
        if (w.action == WarsBots::Panel::Action::Add)
            pos = {int(w.x + w.w/2),int(w.y + w.h/2)};
    if (!pos.x) return 1;
    int failures = 0;
    for (int second : {WM_LBUTTONDBLCLK, WM_LBUTTONDOWN}) {
        p.hits = 0;
        for (int msg : {int(WM_LBUTTONDOWN),int(WM_LBUTTONUP),second,int(WM_LBUTTONUP)})
            dispatch(msg, pos);
        int commands = 0;
        while (p.view.TakeRequest().find("!wb add ") == 0) ++commands;
        std::printf("second=%d hits=%d commands=%d fallback=%d\n", second,p.hits,commands,menu.fallback);
        if (p.hits != 2 || commands != 2 || menu.fallback) ++failures;
    }
    dispatch(WM_LBUTTONDOWN, pos);
    dispatch(WM_LBUTTONUP, pos);
    if (p.hits != 3 || p.view.TakeRequest().empty() || !p.view.TakeRequest().empty()) ++failures;
    dispatch(WM_LBUTTONDOWN, pos);
    p.view.Open();
    if (!p.view.TakeRequest().empty()) ++failures;
    p.open = false;
    menu.m_bUpdate = true;
    dispatch(WM_LBUTTONDBLCLK, pos);
    if (menu.fallback != 1 || p.hits != 4) ++failures;
    return failures;
}
'''
out = root / "units/panel-pointer"
out.mkdir(exist_ok=True, parents=True)
(out / "pointer.cpp").write_text(source, encoding="utf-8")
subprocess.run(["cl", "/nologo", "/std:c++17", "/utf-8", "/EHsc", "/I", str(root / "Code"),
                "pointer.cpp"], cwd=out, check=True)
subprocess.run([str(out / "pointer.exe")], cwd=out, check=True)
