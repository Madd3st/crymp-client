![WarsBots — server-side AI for Crysis, with a recorded movement trace from Shore](https://raw.githubusercontent.com/Madd3st/crymp-client/master/.github/warsbots.svg)

[**Explore the C++ source**](https://github.com/Madd3st/crymp-client/tree/warsbots/dev/Code/CryGame/Bots) · [Engineering case study](https://github.com/Madd3st/crymp-client/wiki/Engineering-Case-Study) · [Wiki на русском](https://github.com/Madd3st/crymp-client/wiki) · [Branches](https://github.com/Madd3st/crymp-client/wiki/Branches)

WarsBots adds server-controlled teammates and opponents to **Power Struggle** in the [CryMP](https://crymp.org) multiplayer project. Bots take objectives, defend captured factories and recover from failed routes. The project includes a C++ decision system and Python tools for replaying failures from match logs.

## What does a stuck bot look like?

The trace above comes from a real server run. In 102 seconds, one bot travelled **308.5 m** but ended **2.15 m** from where it started. A speed check alone would have counted almost the entire episode as movement.

The [offline analyser](https://github.com/Madd3st/crymp-client/blob/warsbots/dev/Tools/OfflineCheck/shore_episodes.py) reconstructs the smallest enclosing circle of a moving window, splits traces at deaths and gaps, then matches them to orders and path queries. The [navigation tests](https://github.com/Madd3st/crymp-client/blob/warsbots/dev/Tests/BotSubSwimTests.cpp) replay failures on the Shore navigation mesh. The latest shallow-water fix still needs a live recurrence to confirm that the bot escapes.

## Three places to start reading

| Engineering problem | Implementation |
| --- | --- |
| Who stays to defend after a capture? | The [squad planner](https://github.com/Madd3st/crymp-client/blob/warsbots/dev/Code/CryGame/Bots/BotStickyOrders.h) keeps a living defender when possible. For a new post it favours attackers already inside the capture zone. |
| When should a bot try a different route? | [Travel tasks](https://github.com/Madd3st/crymp-client/blob/warsbots/dev/Code/CryGame/Bots/BotTravelTasks.h) track physical progress across path recalculations and reset on a new life. |
| Can a respawned bot act on a stale order? | [A regression test](https://github.com/Madd3st/crymp-client/blob/warsbots/dev/Tests/test_bot_ps_respawn_caller.py) compiles the commander and planner against a simulated game clock and roster. |

## Validation

**15 bots · Shore · three 600-second server runs.** Across the three runs, all 95 observed respawns received a fresh order before the first logged movement decision. In two runs with the updated defender selection, all six prototype handovers assigned a bot inside the capture zone.

These are results from development builds. The 60-second confinement check still fails. [Project scope](https://github.com/Madd3st/crymp-client/wiki/Status-and-Roadmap) · [Contributor guide](https://github.com/Madd3st/crymp-client/wiki/Getting-Started)

---

This is a development fork of [CryMP](https://github.com/crymp-net/crymp-client). The bot work lives on [warsbots/dev](https://github.com/Madd3st/crymp-client/tree/warsbots/dev). The default branch retains the [original CryMP README](https://github.com/Madd3st/crymp-client/blob/master/README.md) and its build instructions. No game assets are distributed here.
