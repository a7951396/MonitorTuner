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
    AppInfo.h             # единая точка имени программы (MonitorTuner)
    ScaleMath.h           # пересчёт процентов/абсолютных значений VCP (покрыт тестами)
    MonitorTuner.rc       # ресурсы Windows: иконка exe и версия 1.0.0
    MonitorTuner.ico      # иконка приложения и установщика
    main.cpp              # QApplication, миграция QSettings и автозапуска, один экземпляр (QLockFile + QLocalServer), запуск TrayController
    TrayController.h/.cpp # иконка в трее, всплывающая панель, ползунки, QSettings, запись VCP
    ddc/DdcMonitor.h/.cpp # обёртка над Win32 dxva2 (VCP read/write, перечисление и выбор монитора)
    tests/tst_scalemath.cpp # Qt Test для ScaleMath (цель tst_scalemath, ctest)
  installer/MonitorTuner.iss # скрипт Inno Setup (установщик dist/MonitorTuner-Setup-<версия>.exe)
  README.md, LICENSE       # описание для GitHub и лицензия MIT
```

## Трей-приложение (этап 2)

- `DdcMonitor` — RAII-обёртка над Win32 dxva2 API (по образцу `monitorcontrol/vcp/vcp_windows.py`): `EnumDisplayMonitors` → `GetNumberOfPhysicalMonitorsFromHMONITOR` → `GetPhysicalMonitorsFromHMONITOR` → `GetVCPFeatureAndVCPFeatureReply` / `SetVCPFeature` → `DestroyPhysicalMonitor` в деструкторе. `listMonitors()` перечисляет все физические мониторы, отвечающие на VCP 0x10; `open(preferredKey)` открывает выбранный по ключу (`deviceName|index|description`) или первый ответивший; остальные хэндлы закрываются. Линковка `dxva2.lib`. Признак открытого монитора — отдельный флаг `m_open`, а не ненулевой хэндл: dxva2 может вернуть хэндл `0` (валидный псевдо-хэндл первого физического монитора).
- `TrayController` — `QSystemTrayIcon` + всплывающая панель `ControlPanel` (не `QMenu`): `Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint`, тёмная рамка, прокрутка (`QScrollArea`) при нехватке высоты экрана, кнопка закрытия и Esc. Открывается левым или правым кликом по иконке трея, а также повторным запуском exe (второй экземпляр шлёт `show` первому). Панель принудительно активируется (`activatePanelWindow` через `AttachThreadInput` + `SetForegroundWindow`) и скрывается при `WindowDeactivate`, потере фокуса по таймеру 150 мс (если `GetForegroundWindow()` не панель) и при открытии меню «Пуск» — не остаётся за панелью задач. Позиционируется в правом нижнем углу рабочей области экрана (`availableGeometry`, без наезда на панель задач) возле трея; экран выбирается по `QSystemTrayIcon::geometry()`, а не по курсору.
- В панели пять ползунков (`ResetSlider`): яркость 0x10, контраст 0x12 и RGB-gain 0x16/0x18/0x1A (красный/зелёный/синий), у каждого кнопка «Сброс» и сброс средней кнопкой мыши. Умолчания заданы в процентах от максимума монитора (`defaultPercent`: яркость 50%, контраст 50%, RGB 100%), поэтому работают на мониторах с любым максимумом (например, 100 или 255). RGB-пресеты (Нейтральный 6500K, Кино, Тёплый 5500K, Очень тёплый 4500K, Ночной 3500K, Холодный 7500K) заданы в процентах и масштабируются под максимум каждого канала; выбор — радиокнопками, активный пресет определяется по точному совпадению текущих R/G/B с пресетом (иначе «Пользовательский»). Если RGB-коды недоступны, пресеты отключаются. Есть «Сбросить все значения».
- Если к DDC/CI отвечают несколько мониторов, в панели появляется выбор «Монитор:» (`QComboBox`); выбранный ключ хранится в `monitor/key`. При смене монитора состояние и доступность кодов перечитываются, сохранённые значения применяются согласно `autoApply`.
- Также чекбоксы «Применять сохранённые значения при запуске» (`autoApply`) и «Запускать при входе в Windows» (автозапуск через `HKCU\Software\Microsoft\Windows\CurrentVersion\Run`, значение `MonitorTuner` = `"<путь к exe>" --autostart`; при включённом автозапуске путь обновляется при старте; записи старых имён `MonitorBrightness`/`BrightPerch` переносятся и удаляются при старте), «Выход». При любом запуске (обычном или с `--autostart`) панель не открывается — приложение стартует свёрнутым в трей; панель открывается кликом по иконке трея или повторным запуском exe. Флаг `--show` открывает панель явно (диагностика и автотесты).
- Запись в монитор с задержкой 200 мс после движения ползунка; после записи — readback. Целевые значения хранятся в процентах от максимума (`targetPercent/*`), поэтому переносятся между мониторами с разной шкалой VCP; старые абсолютные `target/*` мигрируют при первом чтении (значения ≤100 считаются процентами, >100 пересчитываются относительно текущего максимума). При старте читаются текущие значения и максимумы; при включённой опции сохранённые проценты пересчитываются под максимум текущего монитора и записываются, если отличаются от текущих. Ошибки DDC/CI показываются всплывающим уведомлением трея. Подсказка трея начинается с имени программы (`MonitorTuner`).
- Один экземпляр: `QLockFile` в `%TEMP%` + `QLocalServer` (QTcpServer-подобный локальный сокет) для команды `show`; повторный запуск завершается сразу. Для этого подключён `Qt6::Network`.
- Gamma (MCCS 0x72) и резкость (0x87) на GW2255 через DDC/CI недоступны: в capabilities их нет, полный скан 0x00–0xFF ответа по ним не дал. В приложение не добавлены.
- Режим «Удержание» (`HoldWorker`) удалён (ветка `feature/cinema-profile`): постоянная перезапись яркости вызывала видимое мигание в «Кино» и не давала надёжного результата.
- Настройки — `QSettings` (`HKCU\Software\MonitorTuner\MonitorTuner`; до переименования — `MonitorBrightness`, затем `BrightPerch`): целевые значения в процентах `targetPercent/brightness`, `targetPercent/contrast`, `targetPercent/redGain`, `targetPercent/greenGain`, `targetPercent/blueGain`; старые абсолютные `target/*` мигрируют при первом чтении; `autoApply` (по умолчанию `true`), `monitor/key`. При старте `migrateLegacySettings()` копирует отсутствующие ключи (`target/*`, `targetPercent/*`, `autoApply`, `monitor/key`) из обоих старых разделов; старые ключи не удаляются.
- Левый и правый клик по иконке открывают/скрывают панель; приложение не завершается при закрытии окон (`setQuitOnLastWindowClosed(false)`).

## Сборка трей-приложения

- Тулчейн: MSVC 18 (`vcvars64.bat`), Qt 6.12.1 `D:\Qt\6.12.1\msvc2022_64`, CMake `D:\Qt\Tools\CMake_64\bin`, Ninja `D:\Qt\Tools\Ninja\ninja.exe`.
- Сборка: `cmake -S app -B app/build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH=D:\Qt\6.12.1\msvc2022_64 && cmake --build app/build` из окружения vcvars64 с Ninja в `PATH`. Результат — `app/build/MonitorTuner.exe` (каталог `build/` в .gitignore). 2026-12-29 каталог `app/build/` пересобран начисто: старые файлы и папки `BrightPerch*`/`MonitorBrightness*` удалены.
- После сборки CMake автоматически запускает `windeployqt` (`Qt6::windeployqt`) и копирует Qt DLL и плагины (`platforms`, `styles` и др.) в `app/build/` — exe запускается напрямую, без Qt в PATH.
- Тесты: `app/build/tst_scalemath.exe` (Qt6::Test, цель `tst_scalemath`, регистрируется в CTest). Для запуска напрямую нужен `D:\Qt\6.12.1\msvc2022_64\bin` в `PATH` (DLL `Qt6Test.dll`/`Qt6Core.dll`); `ctest` запускается из каталога сборки.
- Особенность среды: в системном `PATH` есть запись с незакрытой кавычкой (`...Network Monitor 3";...`), из-за которой `vcvars64.bat`/`vsdevcmd.bat` завершается с ошибкой. Перед вызовом vcvars64 кавычки из `PATH` удаляются локально в процессе сборки; системный `PATH` не изменялся.
- Установщик: Inno Setup 7, скрипт `installer/MonitorTuner.iss`, сборка `"C:\Program Files\Inno Setup 7\ISCC.exe" installer\MonitorTuner.iss`; результат — `dist/MonitorTuner-Setup-1.0.0.exe` (каталог `dist/` в `.gitignore`, установочник загружается в GitHub Release). Установка в `Program Files\MonitorTuner` (или в пользовательский каталог без прав администратора), ярлыки в меню «Пуск» и (опционально) на рабочем столе, удаление записи автозапуска `MonitorTuner` при деинсталляции.

## Стек

- Диагностика: Python 3.12 + библиотека `monitorcontrol` (newAM/monitorcontrol), установка через uv.
- Трей-приложение: C++17 / Qt 6 Widgets + Network (MSVC), Win32 dxva2.
