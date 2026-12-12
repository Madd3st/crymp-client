# WarsBots · 12 декабря 2026

[Wiki](https://github.com/Madd3st/crymp-client/wiki) · [Процесс и QA](PROCESS.md) · [Боты и план](ROADMAP.md) · [Настройки](FLAGS.md) · [История](Archive/README.md)

**Power Struggle, Shore, 15 ботов. Приёмка открыта.** База игрового кода warsbots/dev на 4bc9b4ec. В [PR #69](https://github.com/Madd3st/crymp-client/pull/69) собраны #41, #44, #65, #66 с исправлениями и #67. Там же исправлены зависшие позиции защиты, добавлены PATHQUERY и однократный повтор поиска без штрафа за проходы. Код кандидата следует проверять в codex/solo-shore.

На голове eaeb68ed прошли [WarsBots CI](https://github.com/Madd3st/crymp-client/actions/runs/48908134800) и [матрица PR](https://github.com/Madd3st/crymp-client/actions/runs/48908134881). Дерево сборки 57f00bed идентично. Пара EXE и 20 контрольных сумм проверены. Изолированные тесты владелец разрешил 12.12. Каталог E:/WarsBots/QA/Shore-Solo-57f00bed, профиль B с wb_path_trace и wb_bot_traffic_retry. Результаты искать в Metrics и Logs.

Контроль для сравнения — [#62](https://github.com/Madd3st/crymp-client/pull/62), adb16bb8, FAIL. В окне 600 с стоят 19,69% / 31,97% (КНДР / США), p95 1,964 мс. Полный уровень 3643,66 с, p95 2,785 мс, 6 проваленных блоков, 3 TRAP4, потеря хвоста MOVE TRACE. Архив E:/WarsBots/QA/Shore-Audit15-adb16bb8. На 221 архивном отказе приближённое восстановление трафика по MOVE TRACE воспроизвело 219 исчерпаний узлов против нуля без штрафа за проходы.

Следующий шаг — сверить окно и все блоки уровня по D-061/D-064. Не выдавать пакет до прохождения. #50 и #53 — проекты решений про управление задачами и воду. Историческая ветка warsbots/research/steelmill-triage нужна для справок.
