<p align="center">
  <a href="https://github.com/Madd3st/crymp-client/wiki"><img src="readme/banner.jpg" alt="WarsBots: bots for Crysis (2007) multiplayer" width="100%"></a>
</p>

<p align="center">
  <a href="https://github.com/Madd3st/crymp-client/actions/workflows/warsbots-ci.yml"><img src="https://github.com/Madd3st/crymp-client/actions/workflows/warsbots-ci.yml/badge.svg?branch=warsbots/dev" alt="Build status"></a>
  <img src="https://img.shields.io/badge/Crysis-2007%20·%201.2.1-2f81f7" alt="Crysis (2007) 1.2.1">
  <img src="https://img.shields.io/badge/Windows-64--bit-2f81f7" alt="Windows 64-bit">
  <img src="https://img.shields.io/badge/status-in%20development-d29922" alt="In development">
</p>

<p align="center">
  <b>English</b> · <a href="README.ru.md">Русский</a>
</p>

<p align="center">
  <a href="#play"><b>Play</b></a> ·
  <a href="#what-the-bots-can-do">What the bots can do</a> ·
  <a href="#where-it-stands">Status</a> ·
  <a href="#how-it-works">How it works</a> ·
  <a href="https://github.com/Madd3st/crymp-client/wiki">Wiki (Russian)</a>
</p>

WarsBots puts bots on Crysis multiplayer servers, so you can play a full match without waiting for other people. They fight in Instant Action. In Power Struggle they split into teams, capture factories, buy weapons and drive to the front. It is built on [CryMP](https://crymp.org), the community project that keeps Crysis multiplayer running.

<p align="center">
  <img src="readme/match.webp" alt="Match footage: bots fighting on Outpost, Armada and Steelmill, then crossing the bay by boat and driving a truck on Shore" width="800">
  <br>
  <sub>Recorded in the game. Every soldier here is a bot.</sub>
</p>

## What the bots can do

| | |
| --- | --- |
| 🎯 **Fight fairly** | They have a limited field of view and cannot see through walls. When they lose you, they go to the place where they last saw you. |
| 🚩 **Play the objective** | In Power Struggle, pairs of bots attack and defend bunkers, energy sites and factories. |
| 🔫 **Buy weapons** | They earn prestige points and spend them on weapons and ammo, like any player. |
| 🚤 **Drive** | When a target is far away, they take a car or a boat, wait for a partner and get out near the goal. |
| 💥 **Win the match** | A team can save up for a TAC tank and destroy the enemy HQ. The other team hunts the tank with rocket launchers. |
| 🎚️ **Match your level** | Four difficulty levels: `beginner`, `normal`, `veteran` and `elite`. |

<table>
  <tr>
    <td width="50%"><img src="readme/shore-submarine.jpg" alt="Three bots on the deck of the submarine"><br><sub>Shore: a team leaves its submarine base</sub></td>
    <td width="50%"><img src="readme/shore-boat.jpg" alt="A bot crossing the bay in a boat"><br><sub>Shore: crossing the bay by boat</sub></td>
  </tr>
  <tr>
    <td><img src="readme/shore-truck.jpg" alt="Bots driving a pickup truck past a tower"><br><sub>Shore: a truck ride to the next target</sub></td>
    <td><img src="readme/armada-hangar.jpg" alt="A bot firing from a balcony inside the hangar"><br><sub>Armada: a firefight in the hangar</sub></td>
  </tr>
</table>

## Play

> [!NOTE]
> You can package a matching build with [`Play.cmd`](https://github.com/Madd3st/crymp-client/wiki/Play-With-Bots-Now) or start the server and client manually. Both options use your own installation of Crysis.

You need 64-bit Windows and your own copy of **Crysis (2007), version 1.2.1**, from [Steam](https://store.steampowered.com/app/17300/Crysis/) or [GOG](https://www.gog.com/game/crysis). Crysis Wars and Crysis Remastered will not work.

1. Sign in to GitHub and open the latest successful [`warsbots/dev` build](https://github.com/Madd3st/crymp-client/actions/workflows/warsbots-ci.yml?query=branch%3Awarsbots%2Fdev+is%3Asuccess). Download the `warsbots-…` artifact. The game client and server are both inside. GitHub keeps each build for 7 days.
2. Get the [navigation data and match settings](https://github.com/Madd3st/crymp-client/wiki/Play-With-Bots-Now) from the same version of this repository.
3. Follow the [launch guide](https://github.com/Madd3st/crymp-client/wiki/Running-and-Playing). The packaged launcher starts a local match with 13 bots and one player. The manual PowerShell example uses 15 bots.

Press **F9** or open the **Bots** tab in the pause menu to change the roster and difficulty in a local match. You can also manage the roster from the server console.

```text
wb_fill 8 normal     add or remove bots until there are eight
wb_add 3 elite       add three elite bots
wb_remove_all        remove every bot
```

[All commands and settings](https://github.com/Madd3st/crymp-client/wiki/Console-Commands)

## Where it stands

**Test build.** Development happens on [`warsbots/dev`](https://github.com/Madd3st/crymp-client/tree/warsbots/dev). Repeated stalls on Shore and in-game checks of the admin controls remain release blockers.

| Feature | State |
| --- | --- |
| Fighting, capturing, defending, buying | ✅ Works in server matches |
| Cars and boats | 🟡 Works, off by default |
| Winning by destroying the HQ | 🟡 Works on Shore, off by default |
| Ladders, water, getting unstuck | 🟡 Works, still being improved |
| Shooting while riding in a vehicle | ❌ Not yet |
| Admin panel | F9, mouse input and roster controls are in dev. [Rapid clicks](https://github.com/Madd3st/crymp-client/pull/92) are being tested separately. |
| Power Struggle scoreboard | [Verified on the server](https://github.com/Madd3st/crymp-client/pull/87). The HUD and F9 still need an in-game comparison. |

With tank attacks enabled, bot teams earned their resources and destroyed the enemy HQ in three full 7v7 matches at normal speed on Shore. The [results](https://github.com/Madd3st/crymp-client/wiki/Status-and-Roadmap) cover that build and configuration.

| Map | Mode | State |
| --- | --- | --- |
| **Shore** | Power Struggle | Main map |
| **Steelmill** | Instant Action | Playable |
| **Quarry, Outpost, Armada** | Instant Action | Playable, not tested on the latest version |

[Detailed status](https://github.com/Madd3st/crymp-client/wiki/Status-and-Roadmap)

## How it works

```mermaid
flowchart LR
    A["<b>Match</b><br/>points, teams, score"] --> B["<b>Commander</b><br/>gives each pair a goal"]
    B --> C["<b>Bot brain</b><br/>up to 10 decisions a second"]
    P["<b>Senses</b><br/>sight, hearing, damage"] --> C
    N["<b>Navigation mesh</b><br/>Recast &amp; Detour"] --> C
    C --> D["<b>Normal player input</b><br/>move, aim, shoot, drive"]
```

The bots run on the server and are written in C++. They control ordinary player characters, so the game's own physics, weapons and damage rules apply to them. No online AI service is involved.

<details>
<summary><b>Where to look in the code</b></summary>
<br>

| Question | File |
| --- | --- |
| How does a bot decide what to do next? | [`BotBrain.cpp`](https://github.com/Madd3st/crymp-client/blob/warsbots/dev/Code/CryGame/Bots/BotBrain.cpp) |
| Who attacks and who stays to defend? | [`BotStickyOrders.h`](https://github.com/Madd3st/crymp-client/blob/warsbots/dev/Code/CryGame/Bots/BotStickyOrders.h) |
| How does a team save up for a tank? | [`BotHqTank.h`](https://github.com/Madd3st/crymp-client/blob/warsbots/dev/Code/CryGame/Bots/BotHqTank.h) |
| When should a bot try another route? | [`BotTravelTasks.h`](https://github.com/Madd3st/crymp-client/blob/warsbots/dev/Code/CryGame/Bots/BotTravelTasks.h) |
| Is a bot moving or running in circles? | [`shore_episodes.py`](https://github.com/Madd3st/crymp-client/blob/warsbots/dev/Tools/OfflineCheck/shore_episodes.py) |

One recorded bot ran 308.5 m in 102 seconds and ended up 2.15 m from where it started. The [case study](https://github.com/Madd3st/crymp-client/wiki/Engineering-Case-Study) shows how problems like this are found and fixed.

</details>

## Contributing

Pull requests are welcome. Work happens on the [`warsbots/dev`](https://github.com/Madd3st/crymp-client/tree/warsbots/dev) branch.

- **Something broke?** Look at the [log guide](https://github.com/Madd3st/crymp-client/wiki/Troubleshooting), then [open a pull request](https://github.com/Madd3st/crymp-client/pulls) with a fix or a failing test.
- **Want to change the code?** Start with the [setup guide](https://github.com/Madd3st/crymp-client/wiki/Getting-Started) and the [repository map](https://github.com/Madd3st/crymp-client/wiki/Repository-Map). Many tests run without the game.

## Credits

WarsBots is a fork of [CryMP Client](https://github.com/crymp-net/crymp-client). Its [original README](../README.md) covers the client itself. Pathfinding uses [Recast & Detour](https://github.com/recastnavigation/recastnavigation).

<sub>This is a non-commercial fan project, not affiliated with or endorsed by Crytek or Electronic Arts. The repository contains no Crysis installation: you need your own copy of the game. Crysis and its content belong to their respective owners.</sub>
