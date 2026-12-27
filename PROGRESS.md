# Прогресс

## 2026-12-27 — Инициализация

- Монитор определён: BenQ GW2255 (BNQ, 2013, неделя 31) через WMI.
- Найден и проверен источник VCP-кодов: GitHub `newAM/monitorcontrol`, сырые файлы доступны через raw.githubusercontent.com. `websearch` работает через раз (403).
- Стек согласован: диагностика — Python + monitorcontrol; трей-приложение — C++ / Qt 6.
- Созданы документы проекта, инициализирован git (ветка main).

## 2026-12-27 — Настройка окружения

- uv-проект создан (виртуальный, без build-system), `monitorcontrol` 4.2.0 установлен в `.venv` (коммит `a25a90f`).
- API библиотеки проверен: `get_vcps()` перечисляет физические VCP; `get_vcp_feature(code)` возвращает `(current, max)`, на неподдерживаемом коде бросает `VCPError`; `set_vcp_feature(code, value)`.
- Коды RGB gain и picture mode в библиотеке отсутствуют — искать эмпирически.

## Текущий шаг

Этап 1: написание diagnostic-скриптов зондирования VCP (diagnostics/).
