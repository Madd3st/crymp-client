<p align="center">
  <a href="https://github.com/Madd3st/crymp-client/wiki"><img src="readme/banner.jpg" alt="WarsBots: боты для мультиплеера Crysis (2007)" width="100%"></a>
</p>

<p align="center">
  <a href="https://github.com/Madd3st/crymp-client/actions/workflows/warsbots-ci.yml"><img src="https://github.com/Madd3st/crymp-client/actions/workflows/warsbots-ci.yml/badge.svg?branch=warsbots/dev" alt="Состояние сборки"></a>
  <img src="https://img.shields.io/badge/Crysis-2007%20·%201.2.1-2f81f7" alt="Crysis (2007) 1.2.1">
  <img src="https://img.shields.io/badge/Windows-64--bit-2f81f7" alt="Windows 64-bit">
  <img src="https://img.shields.io/badge/status-in%20development-d29922" alt="В разработке">
</p>

<p align="center">
  <a href="README.md">English</a> · <b>Русский</b>
</p>

<p align="center">
  <a href="#как-поиграть"><b>Поиграть</b></a> ·
  <a href="#что-умеют-боты">Что умеют боты</a> ·
  <a href="#что-уже-работает">Что работает</a> ·
  <a href="#как-это-устроено">Как устроено</a> ·
  <a href="https://github.com/Madd3st/crymp-client/wiki">Вики</a>
</p>

WarsBots добавляет ботов на серверы Crysis, чтобы можно было сыграть полный матч и не ждать других игроков. В Instant Action они просто воюют. В Power Struggle делятся на команды, захватывают заводы, покупают оружие и едут к цели на технике. Проект построен на [CryMP](https://crymp.org), с которым сообщество поддерживает мультиплеер Crysis.

<p align="center">
  <img src="readme/match.webp" alt="Запись матча: боты сражаются на Outpost, Armada и Steelmill, плывут на лодке и едут на пикапе на Shore" width="800">
  <br>
  <sub>Записано в игре. Все солдаты в кадре — боты.</sub>
</p>

## Что умеют боты

| | |
| --- | --- |
| 🎯 **Воевать честно** | Угол обзора ограничен, сквозь стены они не видят. Потеряв вас из виду, бот идёт туда, где видел вас последним. |
| 🚩 **Играть на победу** | В Power Struggle пары ботов атакуют и обороняют бункеры, энерготочки и заводы. |
| 🔫 **Покупать оружие** | Боты зарабатывают очки престижа и тратят их на оружие и патроны, как обычные игроки. |
| 🚤 **Ездить на технике** | Если цель далеко, бот берёт машину или лодку, ждёт напарника и выходит рядом с целью. |
| 💥 **Выигрывать матч** | Команда может накопить на TAC-танк и разрушить вражеский штаб. Соперники охотятся на танк с ракетницами. |
| 🎚️ **Подстраиваться под ваш уровень** | Четыре сложности: `beginner`, `normal`, `veteran` и `elite`. |

<table>
  <tr>
    <td width="50%"><img src="readme/shore-submarine.jpg" alt="Три бота на палубе подлодки"><br><sub>Shore: команда выходит со своей базы, подлодки</sub></td>
    <td width="50%"><img src="readme/shore-boat.jpg" alt="Бот плывёт через залив на лодке"><br><sub>Shore: через залив на лодке</sub></td>
  </tr>
  <tr>
    <td><img src="readme/shore-truck.jpg" alt="Боты едут на пикапе мимо башни"><br><sub>Shore: на пикапе к следующей цели</sub></td>
    <td><img src="readme/armada-hangar.jpg" alt="Бот стреляет с балкона в ангаре"><br><sub>Armada: перестрелка в ангаре</sub></td>
  </tr>
</table>

## Как поиграть

> [!NOTE]
> Для локальной игры можно собрать тестовый архив с [`Play.cmd`](https://github.com/Madd3st/crymp-client/wiki/Play-With-Bots-Now) или запустить обе программы вручную. Игровые данные Crysis нужно установить отдельно.

Нужны 64-битная Windows и своя копия **Crysis (2007) версии 1.2.1** из [Steam](https://store.steampowered.com/app/17300/Crysis/) или [GOG](https://www.gog.com/game/crysis). Crysis Wars и Crysis Remastered не подойдут.

1. Войдите в GitHub и откройте последнюю успешную [сборку `warsbots/dev`](https://github.com/Madd3st/crymp-client/actions/workflows/warsbots-ci.yml?query=branch%3Awarsbots%2Fdev+is%3Asuccess). Скачайте архив `warsbots-…`, в нём и клиент, и сервер. GitHub хранит каждую сборку 7 дней.
2. Возьмите [данные навигации и настройки матча](https://github.com/Madd3st/crymp-client/wiki/Play-With-Bots-Now) из той же версии репозитория.
3. Выберите [способ запуска](https://github.com/Madd3st/crymp-client/wiki/Running-and-Playing). В архиве по умолчанию 13 ботов и один игрок. В примере для PowerShell будет 15 ботов.

Нажмите **F9** в игре или откройте вкладку **«БОТЫ»** в меню паузы. В локальном матче можно менять состав и сложность. В консоли сервера доступны те же команды управления составом.

```text
wb_fill 8 normal     добавить или удалить ботов, чтобы стало восемь
wb_add 3 elite       добавить трёх ботов сложности elite
wb_remove_all        удалить всех ботов
```

[Все команды и настройки](https://github.com/Madd3st/crymp-client/wiki/Console-Commands)

## Что уже работает

**Тестовая версия.** Разработка идёт в [`warsbots/dev`](https://github.com/Madd3st/crymp-client/tree/warsbots/dev). До выпуска нужно сократить повторные застревания на Shore и завершить проверку управления в клиенте.

| Возможность | Состояние |
| --- | --- |
| Бой, захват, оборона, покупки | ✅ Работает в серверных матчах |
| Машины и лодки | 🟡 Работает, по умолчанию выключено |
| Победа разрушением штаба | 🟡 Работает на Shore, по умолчанию выключено |
| Лестницы, вода, выход из застревания | 🟡 Работает, ещё улучшается |
| Стрельба во время поездки | ❌ Пока нет |
| Панель администратора | F9, мышь и команды управления уже в dev. [Быстрые повторные клики](https://github.com/Madd3st/crymp-client/pull/92) проверяются отдельно |
| Личный счёт Power Struggle | [Проверен на сервере](https://github.com/Madd3st/crymp-client/pull/87). Сверка HUD и F9 в игре продолжается |

В трёх полных матчах Shore 7×7 на обычной скорости команды ботов сами разрушили штаб. Штурм был включён, ресурсы команды заработали в игре. [Результаты этой серии](https://github.com/Madd3st/crymp-client/wiki/Status-and-Roadmap) относятся к конкретной версии.

| Карта | Режим | Состояние |
| --- | --- | --- |
| **Shore** | Power Struggle | Основная карта |
| **Steelmill** | Instant Action | Можно играть |
| **Quarry, Outpost, Armada** | Instant Action | Можно играть, на последней версии не проверялись |

[Подробное состояние](https://github.com/Madd3st/crymp-client/wiki/Status-and-Roadmap)

## Как это устроено

```mermaid
flowchart LR
    A["<b>Матч</b><br/>точки, команды, счёт"] --> B["<b>Командир</b><br/>даёт цель каждой паре"]
    B --> C["<b>Мозг бота</b><br/>до 10 решений в секунду"]
    P["<b>Восприятие</b><br/>зрение, слух, урон"] --> C
    N["<b>Карта путей</b><br/>Recast и Detour"] --> C
    C --> D["<b>Обычное управление</b><br/>движение, прицел, огонь, техника"]
```

Боты написаны на C++ и работают на сервере. Они управляют обычными персонажами игроков, поэтому физика, оружие и урон у них такие же, как у людей. Внешние сервисы ИИ не используются.

<details>
<summary><b>Что где искать в коде</b></summary>
<br>

| Вопрос | Файл |
| --- | --- |
| Как бот решает, что делать дальше? | [`BotBrain.cpp`](https://github.com/Madd3st/crymp-client/blob/warsbots/dev/Code/CryGame/Bots/BotBrain.cpp) |
| Кто атакует, а кто остаётся в обороне? | [`BotStickyOrders.h`](https://github.com/Madd3st/crymp-client/blob/warsbots/dev/Code/CryGame/Bots/BotStickyOrders.h) |
| Как команда копит на танк? | [`BotHqTank.h`](https://github.com/Madd3st/crymp-client/blob/warsbots/dev/Code/CryGame/Bots/BotHqTank.h) |
| Когда пора искать другой путь? | [`BotTravelTasks.h`](https://github.com/Madd3st/crymp-client/blob/warsbots/dev/Code/CryGame/Bots/BotTravelTasks.h) |
| Бот идёт или бегает по кругу? | [`shore_episodes.py`](https://github.com/Madd3st/crymp-client/blob/warsbots/dev/Tools/OfflineCheck/shore_episodes.py) |

Один бот пробежал 308,5 м за 102 секунды и оказался в 2,15 м от места старта. Как находят и исправляют такие ошибки, показано в [разборе примера](https://github.com/Madd3st/crymp-client/wiki/Engineering-Case-Study).

</details>

## Как помочь проекту

Мы рады pull request'ам. Разработка идёт в ветке [`warsbots/dev`](https://github.com/Madd3st/crymp-client/tree/warsbots/dev).

- **Что-то сломалось?** Загляните в [отладку по журналу](https://github.com/Madd3st/crymp-client/wiki/Troubleshooting) и [откройте pull request](https://github.com/Madd3st/crymp-client/pulls) с исправлением или тестом, который показывает ошибку.
- **Хотите менять код?** Начните с [настройки окружения](https://github.com/Madd3st/crymp-client/wiki/Getting-Started) и [карты репозитория](https://github.com/Madd3st/crymp-client/wiki/Repository-Map). Многие тесты запускаются без игры.

## Благодарности

WarsBots — форк [CryMP Client](https://github.com/crymp-net/crymp-client). Сам клиент описан в [исходном README](../README.md). Поиск пути работает на [Recast & Detour](https://github.com/recastnavigation/recastnavigation).

<sub>Это некоммерческий фанатский проект. Он не связан с Crytek и Electronic Arts и не одобрен ими. Игры в репозитории нет, нужна своя копия. Crysis и её материалы принадлежат правообладателям.</sub>
