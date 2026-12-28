cmake_minimum_required(VERSION 3.21)

project(MonitorTuner VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(Qt6 REQUIRED COMPONENTS Widgets Network)

qt_standard_project_setup()

qt_add_executable(MonitorTuner
    main.cpp
    AppInfo.h
    ScaleMath.h
    TrayController.h
    TrayController.cpp
    ddc/DdcMonitor.h
    ddc/DdcMonitor.cpp
)

target_link_libraries(MonitorTuner PRIVATE Qt6::Widgets Qt6::Network dxva2)

if (WIN32)
    # Ресурсы Windows (иконка exe и версия) компилируем напрямую через rc.exe.
    find_program(MT_RC_COMPILER NAMES rc.exe REQUIRED)
    set(MT_RC_RESOURCE "${CMAKE_CURRENT_BINARY_DIR}/MonitorTuner.res")
    add_custom_command(
        OUTPUT "${MT_RC_RESOURCE}"
        COMMAND "${MT_RC_COMPILER}" /nologo /fo "${MT_RC_RESOURCE}" "${CMAKE_CURRENT_SOURCE_DIR}/MonitorTuner.rc"
        DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/MonitorTuner.rc" "${CMAKE_CURRENT_SOURCE_DIR}/MonitorTuner.ico"
        WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
        COMMENT "Компиляция ресурсов Windows (иконка и версия)"
        VERBATIM
    )
    set_source_files_properties("${MT_RC_RESOURCE}" PROPERTIES GENERATED TRUE EXTERNAL_OBJECT TRUE)
    target_sources(MonitorTuner PRIVATE "${MT_RC_RESOURCE}")
endif()

if (MSVC)
    # Исходники в UTF-8 (кириллица в строковых литералах).
    target_compile_options(MonitorTuner PRIVATE "$<$<COMPILE_LANGUAGE:CXX>:/utf-8>")
endif()

set_target_properties(MonitorTuner PROPERTIES
    WIN32_EXECUTABLE TRUE
)

if (WIN32)
    # Копируем DLL Qt и плагин platforms рядом с exe, чтобы приложение
    # запускалось напрямую, без Qt в PATH.
    add_custom_command(TARGET MonitorTuner POST_BUILD
        COMMAND Qt6::windeployqt --no-translations --no-compiler-runtime "$<TARGET_FILE:MonitorTuner>"
        COMMENT "Развёртывание Qt рядом с MonitorTuner.exe (windeployqt)"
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
