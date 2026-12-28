cmake_minimum_required(VERSION 3.21)

project(BrightPerch VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(Qt6 REQUIRED COMPONENTS Widgets Network)

qt_standard_project_setup()

qt_add_executable(BrightPerch
    main.cpp
    AppInfo.h
    ScaleMath.h
    TrayController.h
    TrayController.cpp
    ddc/DdcMonitor.h
    ddc/DdcMonitor.cpp
)

target_link_libraries(BrightPerch PRIVATE Qt6::Widgets Qt6::Network dxva2)

if (MSVC)
    # Исходники в UTF-8 (кириллица в строковых литералах).
    target_compile_options(BrightPerch PRIVATE /utf-8)
endif()

set_target_properties(BrightPerch PROPERTIES
    WIN32_EXECUTABLE TRUE
)

if (WIN32)
    # Копируем DLL Qt и плагин platforms рядом с exe, чтобы приложение
    # запускалось напрямую, без Qt в PATH.
    add_custom_command(TARGET BrightPerch POST_BUILD
        COMMAND Qt6::windeployqt --no-translations --no-compiler-runtime "$<TARGET_FILE:BrightPerch>"
        COMMENT "Развёртывание Qt рядом с BrightPerch.exe (windeployqt)"
    )
endif()

include(CTest)
if (BUILD_TESTING)
    find_package(Qt6 REQUIRED COMPONENTS Test)
    qt_add_executable(tst_scalemath tests/tst_scalemath.cpp ScaleMath.h)
    target_include_directories(tst_scalemath PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(tst_scalemath PRIVATE Qt6::Test)
    set_target_properties(tst_scalemath PROPERTIES WIN32_EXECUTABLE FALSE)
    add_test(NAME tst_scalemath COMMAND tst_scalemath)
endif()
