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
