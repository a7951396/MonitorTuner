cmake_minimum_required(VERSION 3.21)

project(MonitorBrightness VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(Qt6 REQUIRED COMPONENTS Widgets)

qt_standard_project_setup()

qt_add_executable(MonitorBrightness
    main.cpp
    TrayController.h
    TrayController.cpp
    HoldWorker.h
    HoldWorker.cpp
    ddc/DdcMonitor.h
    ddc/DdcMonitor.cpp
)

target_link_libraries(MonitorBrightness PRIVATE Qt6::Widgets dxva2)

if (MSVC)
    # Исходники в UTF-8 (кириллица в строковых литералах).
    target_compile_options(MonitorBrightness PRIVATE /utf-8)
endif()

set_target_properties(MonitorBrightness PROPERTIES
    WIN32_EXECUTABLE TRUE
)

if (WIN32)
    # Копируем DLL Qt и плагин platforms рядом с exe, чтобы приложение
    # запускалось напрямую, без Qt в PATH.
    add_custom_command(TARGET MonitorBrightness POST_BUILD
        COMMAND Qt6::windeployqt --no-translations --no-compiler-runtime "$<TARGET_FILE:MonitorBrightness>"
        COMMENT "Развёртывание Qt рядом с MonitorBrightness.exe (windeployqt)"
    )
endif()
