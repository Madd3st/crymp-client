# Настройки WarsBots

Значения при регистрации в warsbots/dev на 4bc9b4ec. Настройки матча могут их переопределять. Имена и подробная справка в [BotConfig.cpp](../Code/CryGame/Bots/BotConfig.cpp), значения в [BotConfig.h](../Code/CryGame/Bots/BotConfig.h). [История решений о флагах](Archive/README.md).

- Для теста на одном компьютере нужны sv_bind 127.0.0.1, sv_lanonly 1 и wb_probe_local_test 1. Команда wb_add создаёт ботов после загрузки карты. Для 15 участников сначала поставить wb_maxbots 15.
- Для командных приказов Shore включают wb_ps_capture и wb_bot_ps_squads. wb_bot_ps_hold задаёт ограничения защиты, wb_bot_ps_reach_dest проверяет достижимость назначения.
- wb_bot_unstick управляет восстановлением по прогрессу маршрута и дополнительной ценой пути. wb_trap_recovery включает отдельный контроль застревания. wb_move_trace 1 пишет серверные выборки движения.
- В [#69](https://github.com/Madd3st/crymp-client/pull/69) добавлены `wb_path_trace` и `wb_bot_traffic_retry`, оба 0. Первый записывает запросы Steer и смену команд движения отряда перед передачей в BotLocomotion. Второй при включённом unstick один раз снимает штраф за проходы после исчерпания узлов для близких старта и цели.

## Доступ, сеть и состав

| Значение | Переменные |
| --- | --- |
| -1 | `wb_net_ext` |
| 0 | `wb_probe_local_test`, `wb_lan_test`, `wb_bot_name_profile` |
| 1 | `wb_skill`, `wb_bot_difficulty`, `wb_bot_spectator_aim`, `wb_bot_client_smooth` |
| 6 | `wb_maxbots` |

## Power Struggle

| Значение | Переменные |
| --- | --- |
| 0 | `wb_ps_capture`, `wb_ps_buy`, `wb_ps_doors`, `wb_ps_vehicles`, `wb_ps_events`, `wb_bot_ps_squads`, `wb_bot_ps_reach_dest` |

## Движение и восстановление

| Значение | Переменные |
| --- | --- |
| 0 | `wb_bot_ladder`, `wb_bot_ladder_ban`, `wb_bot_ladder_follow`, `wb_bot_sub_exit`, `wb_bot_unstick`, `wb_trap_recovery`, `wb_bot_path_progress`, `wb_reachable_goals`, `wb_hotspot_all_nodes` |
| 1 | `wb_bot_navmesh`, `wb_bot_jump_links`, `wb_bot_corners`, `wb_bot_link_failfast`, `wb_bot_jump_sanity`, `wb_bot_pace`, `wb_bot_turn_cap`, `wb_bot_high_ground`, `wb_bot_state_commit`, `wb_spawn_exclude195`, `wb_revive_guard` |

## Диагностика

| Значение | Переменные |
| --- | --- |
| 0 | `wb_demo_record`, `wb_move_trace`, `wb_fire_diagnostics`, `wb_physics_diagnostics`, `wb_probe_runner`, `wb_qa_socom_only`, `wb_qa_drive96`, `wb_qa_motion`, `wb_qa_hq_tank`, `wb_bot_ps_tactank` |
| 1 | `wb_log` |
| 4 | `wb_move_trace_hz`, `wb_move_trace_server_hz` |
| 20 | `wb_demo_hz` |

`wb_qa_hq_tank 1` включает пробу штурма штаба TAC-танком на локальном выделенном сервере PS/Shore, до шести танков на команду за матч, по одному экипажу сразу. Первый бот у прототипа для каждого танка получает команде прототип, энергию и цену танка (`QA GRANT`). Дальше покупка, езда, выстрел и урон штатные.

`wb_bot_ps_tactank 1`: команда сама копит на TAC-танк, покупает его по правилам и атакует штаб, без выдачи ресурсов. Если включена и проба `wb_qa_hq_tank`, работает проба.

`wb_qa_motion` включает изолированный [полигон движения](STATUS.md) на локальном выделенном сервере PS/Shore. Использовать с четырьмя ботами и выключенным `wb_qa_drive96`. Значения 1, 2 и 3 проверяют один берег и разные старты у лестницы из эпизодов №2, №14 и №12 соответственно. Успех требует смещения по земле и освобождения в той же жизни. Режим 4 проверяет берег и путь №14 к месту в очереди и обратно по палубе до падения. Режим 5 воспроизводит отклонённое место №14 из boardC0. Бот должен сдвинуться минимум на 20 см внутрь палубы и сохранять опору у проекции четыре секунды. Толпа в этом опыте отсутствует. `wb_physics_diagnostics 1` добавляет журнал решений MOTOR и на полигоне выводит попадания лучей. При отдельном запуске `motion_range.py` указать тот же номер через `--mode`.

В режиме 6 полигон воспроизводит старт №2 у борта подлодки и движение к №689. За 60 секунд в одной жизни требуется увидеть `SWIM DETOUR found=1` у того же пловца, затем уменьшить горизонтальную дистанцию до цели минимум на 20 м от начальной и удержать этот результат две секунды. Интервалы серверных выборок не должны превышать секунду. Выход без обхода оставляет сценарий непроверенным. Второй бот параллельно выполняет обычный тест берега.

С `wb_physics_diagnostics 1` режим 6 пишет `SWIM INPUT` и случаи замены лимита стойки `SWIM STANCE`. В отчёте `motion_range.py --mode 6` счётчики `zero_world` и `zero_request` показывают кадры с активной командой и нулевой горизонтальной скоростью на выходе контроллера и на входе физики. `turned_gt45` учитывает только пары ненулевых направлений до и после преобразования ввода. `still` считает скорость меньше 0,05 м/с среди успешных чтений физики `living` за **предыдущий** шаг. Счётчики относятся к первой жизни в пределах минуты и не дают зачёта сами по себе. Неверный старт оставляет всю серию неуспешной, остальные логи всё равно разбираются.

## Защита точки в Power Struggle

| Переменная | По умолчанию | Поведение при включении |
| --- | --- | --- |
| `wb_bot_ps_hold` | OFF | При приказе удержания защитник меняет посты и входит в оспариваемую зону. |
| `wb_bot_launcher` | OFF | Бот докупает ракетницу к автомату и берёт её против врага в закрытой технике; с ракетами идёт к вражескому танку, отмеченному на миникарте. Нужны `wb_ps_buy 1` и `wb_bot_vehicle_targets 1`. |
| `wb_bot_tank_escort` | OFF | Четыре бота держат завод, пока строится свой тактический танк, и идут рядом с ним до конца атаки. Экипаж за бронёй не мешает им стрелять мимо танка. Без флага завод держат двое и уходят, как только танк построен. Нужен `wb_bot_ps_tactank 1`. |
| `wb_bot_ps_forward_spawn` | OFF | Погибший бот возрождается на базе или в захваченном бункере своей команды, смотря что ближе к его цели. Нужен `wb_bot_ps_squads 1`. |

## Восприятие, цели и поведение

| Значение | Переменные |
| --- | --- |
| 0 | `wb_bot_arbiter`, `wb_bot_sniper_reach`, `wb_bot_vantage`, `wb_bot_vehicle_targets`, `wb_bot_withdraw_cover` |
| 1 | `wb_bot_aim_model`, `wb_bot_finish`, `wb_bot_first_primary`, `wb_bot_look`, `wb_bot_perception`, `wb_bot_pro_fire`, `wb_bot_suit_policy`, `wb_bot_tactics`, `wb_bot_threat_scan`, `wb_bot_weapon_handling`, `wb_bot_weapon_rank` |
