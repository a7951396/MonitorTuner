# Архитектура

Архитектура ещё не определена — определяется по мере реализации.

## Планируемая структура (предложение)

```
MonitorBrightness/
  AGENTS.md
  PROJECT.md
  ARCHITECTURE.md
  DECISIONS.md
  PROGRESS.md
  TODO.md
  pyproject.toml          # uv-проект с зависимостью monitorcontrol
  diagnostics/            # скрипты диагностики (Python)
    probe.py              # чтение VCP-возможностей
    scan.py               # перебор кодов 0x00–0xFF
    brightness_test.py    # тест записи яркости в разных пресетах
    reports/              # JSON/CSV-отчёты (gitignore?)
  app/                    # (этап 2) Qt 6 трей-приложение, C++
```

## Стек

- Диагностика: Python 3.12 + библиотека `monitorcontrol` (newAM/monitorcontrol), установка через uv.
- Трей-приложение: C++ / Qt 6 (MSVC 18, Qt из `D:\Qt\6.*`).
