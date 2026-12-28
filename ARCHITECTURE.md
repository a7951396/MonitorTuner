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
    scan_presets.py       # чтение всех VCP-кодов 0x00–0xFF в пресетах 4/5/8/11
    probe_extra_controls.py # проверка записи 0x0C и 0x6C/0x6E/0x70
    reports/              # JSON-отчёты (в .gitignore)
  app/                    # этап 2: трей-приложение Qt 6 (C++, MSVC)
    CMakeLists.txt
    main.cpp              # QApplication, имя BrightPerch, миграция QSettings из MonitorBrightness, запуск TrayController
    TrayController.h/.cpp # иконка в трее, меню, ползунки, QSettings, запись VCP
    ddc/DdcMonitor.h/.cpp # обёртка над Win32 dxva2 (VCP read/write)
```

## Трей-приложение (этап 2)

- `DdcMonitor` — RAII-обёртка над Win32 dxva2 API (по образцу `monitorcontrol/vcp/vcp_windows.py`): `EnumDisplayMonitors` → `GetNumberOfPhysicalMonitorsFromHMONITOR` → `GetPhysicalMonitorsFromHMONITOR` → `GetVCPFeatureAndVCPFeatureReply` / `SetVCPFeature` → `DestroyPhysicalMonitor` в деструкторе. При `open()` выбирается первый физический монитор, ответивший на VCP 0x10; остальные хэндлы закрываются. Линковка `dxva2.lib`. Признак открытого монитора — отдельный флаг `m_open`, а не ненулевой хэндл: dxva2 может вернуть хэндл `0` (валидный псевдо-хэндл первого физического монитора).
- `TrayController` — `QSystemTrayIcon` + `QMenu`: пять `QWidgetAction` с ползунками — яркость 0x10, контраст 0x12 и RGB-gain 0x16/0x18/0x1A (красный/зелёный/синий), у каждого кнопка «Сброс» и сброс средней кнопкой мыши на ползунке (умолчания: яркость 50, контраст 50, RGB 100/100/100). Подменю «Цветовые пресеты (RGB)» применяет наборы RGB-gain (Нейтральный 6500K, Кино, Тёплый 5500K, Очень тёплый 4500K, Ночной 3500K, Холодный 7500K), показывает активный пресет при точном совпадении R/G/B (строка «Текущий: …» и галочка; иначе «Пользовательский») и содержит «Сбросить все значения». UI увеличен: шрифт меню 11 pt, бегунок 32×32 px, высота шкалы 40 px, кнопка «Сброс» 88×32 px. Меню позиционируется в пределах `availableGeometry` экрана (не уходит за панель задач, при нехватке места снизу открывается вверх) с `WindowStaysOnTopHint` и `raise()/activateWindow()`. Также чекбоксы «Применять сохранённые значения при запуске» (`autoApply`) и «Запускать при входе в Windows» (автозапуск через `HKCU\Software\Microsoft\Windows\CurrentVersion\Run`, значение `BrightPerch` = `"<путь к BrightPerch.exe>"`; при включённом автозапуске путь обновляется при старте, если exe перенесён), «Выход». Запись в монитор с задержкой 200 мс после движения ползунка; после записи — readback. При старте читаются текущие значения и максимумы; при включённой опции сохранённые целевые значения записываются, если отличаются от текущих. Ошибки DDC/CI показываются всплывающим уведомлением трея. Подсказка трея начинается с имени программы `BrightPerch`.
- Gamma (MCCS 0x72) и резкость (0x87) на GW2255 через DDC/CI недоступны: в capabilities их нет, полный скан 0x00–0xFF ответа по ним не дал. В приложение не добавлены.
- Режим «Удержание» (`HoldWorker`) удалён (ветка `feature/cinema-profile`): постоянная перезапись яркости вызывала видимое мигание в «Кино» и не давала надёжного результата.
- Настройки — `QSettings` (`HKCU\Software\BrightPerch\BrightPerch`, до переименования — `HKCU\Software\MonitorBrightness\MonitorBrightness`): ключи `target/brightness`, `target/contrast`, `target/redGain`, `target/greenGain`, `target/blueGain`, `autoApply` (по умолчанию `true`). При старте `migrateLegacySettings()` копирует отсутствующие ключи из старого пути; старые ключи не удаляются.
- Левый клик по иконке открывает меню; приложение не завершается при закрытии окон (`setQuitOnLastWindowClosed(false)`).

## Сборка трей-приложения

- Тулчейн: MSVC 18 (`vcvars64.bat`), Qt 6.12.1 `D:\Qt\6.12.1\msvc2022_64`, CMake `D:\Qt\Tools\CMake_64\bin`, Ninja `D:\Qt\Tools\Ninja\ninja.exe`.
- Сборка: `cmake -S app -B app/build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH=D:\Qt\6.12.1\msvc2022_64 && cmake --build app/build` из окружения vcvars64 с Ninja в `PATH`. Результат — `app/build/BrightPerch.exe` (каталог `build/` в .gitignore; старое имя exe `MonitorBrightness.exe` могло остаться в `app/build/` от прежних сборок).
- После сборки CMake автоматически запускает `windeployqt` (`Qt6::windeployqt`) и копирует Qt DLL и плагины (`platforms`, `styles` и др.) в `app/build/` — exe запускается напрямую, без Qt в PATH.
- Особенность среды: в системном `PATH` есть запись с незакрытой кавычкой (`...Network Monitor 3";...`), из-за которой `vcvars64.bat`/`vsdevcmd.bat` завершается с ошибкой. Перед вызовом vcvars64 кавычки из `PATH` удаляются локально в процессе сборки; системный `PATH` не изменялся.

## Стек

- Диагностика: Python 3.12 + библиотека `monitorcontrol` (newAM/monitorcontrol), установка через uv.
- Трей-приложение: C++17 / Qt 6 Widgets (MSVC), Win32 dxva2.
