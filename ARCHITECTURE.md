# Архитектура

## Структура проекта

```
MonitorBrightness/
  AGENTS.md, PROJECT.md, ARCHITECTURE.md, DECISIONS.md, PROGRESS.md, TODO.md
  pyproject.toml          # uv-проект (виртуальный, без build-system), зависимость monitorcontrol
  diagnostics/            # этап 1: скрипты диагностики (Python)
    probe_vcp.py          # перебор VCP-кодов 0x00–0xFF
    summarize_probe.py    # сводка по отчёту probe_vcp.py
    test_brightness_lock.py # тест записи яркости в пресетах
    test_write_support.py # тест записи целевых кодов с восстановлением baseline
    check_state.py        # read-only сверка состояния с baseline
    watchdog.py           # наблюдение за откатом яркости после записи
    verify_watchdog_summary.py # офлайн-перепроверка сводки watchdog
    revert_probe.py       # частый опрос отката яркости/контраста в пресете (с возвратом состояния)
    reports/              # JSON-отчёты (в .gitignore)
  app/                    # этап 2: трей-приложение Qt 6 (C++, MSVC)
    CMakeLists.txt
    main.cpp              # QApplication, имена для QSettings, запуск TrayController
    TrayController.h/.cpp # иконка в трее, меню, ползунки, QSettings, запись VCP
    HoldWorker.h/.cpp     # поток постоянной перезаписи яркости/контраста (режим «Удержание»)
    ddc/DdcMonitor.h/.cpp # обёртка над Win32 dxva2 (VCP read/write)
```

## Трей-приложение (этап 2)

- `DdcMonitor` — RAII-обёртка над Win32 dxva2 API (по образцу `monitorcontrol/vcp/vcp_windows.py`): `EnumDisplayMonitors` → `GetNumberOfPhysicalMonitorsFromHMONITOR` → `GetPhysicalMonitorsFromHMONITOR` → `GetVCPFeatureAndVCPFeatureReply` / `SetVCPFeature` → `DestroyPhysicalMonitor` в деструкторе. При `open()` выбирается первый физический монитор, ответивший на VCP 0x10; остальные хэндлы закрываются. Линковка `dxva2.lib`. Признак открытого монитора — отдельный флаг `m_open`, а не ненулевой хэндл: dxva2 может вернуть хэндл `0` (валидный псевдо-хэндл первого физического монитора).
- `TrayController` — `QSystemTrayIcon` + `QMenu`: два `QWidgetAction` с ползунками (яркость 0x10, контраст 0x12), чекбокс «Применять сохранённые значения при запуске», «Выход». Запись в монитор с задержкой 200 мс после движения ползунка; после записи — readback. При старте читаются текущие значения и максимумы; при включённой опции сохранённые целевые значения записываются, если отличаются от текущих. Ошибки DDC/CI показываются всплывающим уведомлением трея.
- `HoldWorker` (наследник `QThread`) — режим «Удержание яркости» (чекбокс в меню): в отдельном потоке со своим хэндлом `DdcMonitor` периодически перезаписывает целевую яркость 0x10 с настраиваемым периодом (пункт меню «Период удержания»: 0.25 / 0.5 / 1 / 2 с, по умолчанию 0.5 с). Контраст не удерживается — он сохраняется без перезаписи. В режиме удержания readback после записи ползунка игнорируется (сохраняется записанное значение). Частый цикл (каждые 5 мс) отклонён: в «Кино» он вызывает видимое мигание из-за борьбы с прошивкой.
- Настройки — `QSettings` (`HKCU\Software\MonitorBrightness\MonitorBrightness`): ключи `target/brightness`, `target/contrast`, `autoApply` (по умолчанию `true`), `hold` (по умолчанию `false`), `holdIntervalMs` (по умолчанию `500`).
- Левый клик по иконке открывает меню; приложение не завершается при закрытии окон (`setQuitOnLastWindowClosed(false)`).

## Сборка трей-приложения

- Тулчейн: MSVC 18 (`vcvars64.bat`), Qt 6.12.1 `D:\Qt\6.12.1\msvc2022_64`, CMake `D:\Qt\Tools\CMake_64\bin`, Ninja `D:\Qt\Tools\Ninja\ninja.exe`.
- Сборка: `cmake -S app -B app/build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH=D:\Qt\6.12.1\msvc2022_64 && cmake --build app/build` из окружения vcvars64 с Ninja в `PATH`. Результат — `app/build/MonitorBrightness.exe` (каталог `build/` в .gitignore).
- После сборки CMake автоматически запускает `windeployqt` (`Qt6::windeployqt`) и копирует Qt DLL и плагины (`platforms`, `styles` и др.) в `app/build/` — exe запускается напрямую, без Qt в PATH.
- Особенность среды: в системном `PATH` есть запись с незакрытой кавычкой (`...Network Monitor 3";...`), из-за которой `vcvars64.bat`/`vsdevcmd.bat` завершается с ошибкой. Перед вызовом vcvars64 кавычки из `PATH` удаляются локально в процессе сборки; системный `PATH` не изменялся.

## Стек

- Диагностика: Python 3.12 + библиотека `monitorcontrol` (newAM/monitorcontrol), установка через uv.
- Трей-приложение: C++17 / Qt 6 Widgets (MSVC), Win32 dxva2.
