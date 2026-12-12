# WarsBots · SOLO

Работаем в Madd3st/crymp-client с базой warsbots/dev. Начни с git status -sb, git log -1, [статуса](Docs/STATUS.md) и [процесса](Docs/PROCESS.md). Сохраняй чужие изменения. Ищи через rg, читай нужные функции.
Без дополнительных агентов, force-push, push в upstream и ручной разметки карт. [Решения](Docs/DECISIONS.md), [план](Docs/ROADMAP.md), [флаги](Docs/FLAGS.md). Быстрая проверка на ветке #69 — ./Tools/Test-Shore.ps1. На dev выбирай тесты из Tests по изменённому модулю.

## Инварианты

- Не менять defaults без решения владельца. Сохранять opt-in; наличие кода Power Struggle не означает его приёмки.
- Никаких fake INetChannel/OnClientConnect(0), глобальных IsPlayer/channel изменений или обходов anti-cheat.
- Сохранять ownership/EntityId guards, очистку уровня, штатное оружие/физику. В spawn metadata до Init — только marker.
- Согласованные клиент/сервер, штатная сериализация CryMP и optional groups. Нет новых engine binary patches без доказательств.
- Не заменять CryMP gameplay старой реализацией Crysis Wars. Сохранять лицензии.
- Не ослаблять физические критерии ради зелёного теста: без SetPos/импульса/успеха по таймеру.
- Unit, CI, серверный прогон и визуальная приёмка — разные доказательства. Не смешивать в отчёте.
- Игру локально не собирать: только полный зелёный CI точного SHA и согласованная пара EXE. Engine-free тесты допустимы.
- Не удалять `build/` целиком. Не подменять живые Memory/Navmesh и не смешивать namespaces LOCALAPPDATA. Чужую игру не останавливать, `+quit` и короткие игровые таймеры не использовать.
