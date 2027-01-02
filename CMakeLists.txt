cmake_minimum_required(VERSION 3.24)

project(TaskBai VERSION 2.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(TASKBAI_BUILD_TESTS "Build TaskBai unit tests" ON)

include(FetchContent)

FetchContent_Declare(
    imgui
    GIT_REPOSITORY https://github.com/ocornut/imgui.git
    GIT_TAG v1.93.0
    GIT_SHALLOW TRUE
)
FetchContent_MakeAvailable(imgui)

add_library(imgui STATIC
    "${imgui_SOURCE_DIR}/imgui.cpp"
    "${imgui_SOURCE_DIR}/imgui_draw.cpp"
    "${imgui_SOURCE_DIR}/imgui_tables.cpp"
    "${imgui_SOURCE_DIR}/imgui_widgets.cpp"
    "${imgui_SOURCE_DIR}/backends/imgui_impl_win32.cpp"
    "${imgui_SOURCE_DIR}/backends/imgui_impl_dx11.cpp"
)

target_include_directories(imgui PUBLIC
    "${imgui_SOURCE_DIR}"
    "${imgui_SOURCE_DIR}/backends"
)

if(MSVC)
    target_compile_options(imgui PRIVATE /W0 $<$<CONFIG:Release>:/O2;/GL;/Gy;/Gw>)
endif()

configure_file("${CMAKE_CURRENT_SOURCE_DIR}/src/version.hpp.in" "${CMAKE_CURRENT_BINARY_DIR}/generated/version.hpp" @ONLY)
configure_file("${CMAKE_CURRENT_SOURCE_DIR}/resources/TaskBai.ico" "${CMAKE_CURRENT_BINARY_DIR}/generated/TaskBai.ico" COPYONLY)
configure_file("${CMAKE_CURRENT_SOURCE_DIR}/resources/resource.h" "${CMAKE_CURRENT_BINARY_DIR}/generated/resource.h" COPYONLY)
configure_file("${CMAKE_CURRENT_SOURCE_DIR}/resources/version.rc.in" "${CMAKE_CURRENT_BINARY_DIR}/generated/version.rc" @ONLY)

add_library(taskbai_core STATIC
    src/cmdline.hpp
    src/cmdline.cpp
    src/metrics.hpp
    src/metrics.cpp
    src/process_utils.hpp
    src/process_utils.cpp
    src/process_rules.hpp
    src/process_rules.cpp
    src/ifeo_utils.hpp
    src/ifeo_utils.cpp
    src/smbios_parser.hpp
    src/smbios_parser.cpp
    src/updater_utils.hpp
    src/updater_utils.cpp
)

target_include_directories(taskbai_core PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${CMAKE_CURRENT_BINARY_DIR}/generated"
)

if(MSVC)
    target_compile_options(taskbai_core PRIVATE /W4 /permissive- /utf-8 $<$<CONFIG:Release>:/O2;/GL;/Gy;/Gw>)
    target_compile_definitions(taskbai_core PUBLIC UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
endif()

add_executable(TaskBai WIN32
    src/main.cpp
    src/app.hpp
    src/app.cpp
    src/ui_widgets.hpp
    src/ui_widgets.cpp
    src/ui_dashboard.cpp
    src/ui_processes.cpp
    src/ui_performance.cpp
    src/ui_connections.cpp
    src/ui_tools.cpp
    src/ui_hardware.cpp
    src/ui_services_startup.cpp
    src/ui_settings.cpp
    src/window.hpp
    src/window.cpp
    src/tray_icon.hpp
    src/tray_icon.cpp
    src/prefs.hpp
    src/prefs.cpp
    src/dx11_context.hpp
    src/dx11_context.cpp
    src/icon_cache.hpp
    src/icon_cache.cpp
    src/single_instance.hpp
    src/single_instance.cpp
    src/nt_snapshot.hpp
    src/nt_snapshot.cpp
    src/net_etw.hpp
    src/net_etw.cpp
    src/net_connections.hpp
    src/net_connections.cpp
    src/locked_file_finder.hpp
    src/locked_file_finder.cpp
    src/process_inspector.hpp
    src/process_inspector.cpp
    src/gpu_monitor.hpp
    src/gpu_monitor.cpp
    src/cpu_temp.hpp
    src/cpu_temp.cpp
    src/hardware_info.hpp
    src/hardware_info.cpp
    src/services_manager.hpp
    src/services_manager.cpp
    src/startup_manager.hpp
    src/startup_manager.cpp
    src/privileges.hpp
    src/privileges.cpp
    src/process_control.hpp
    src/process_control.cpp
    src/theme.hpp
    src/theme.cpp
    src/ifeo.hpp
    src/ifeo.cpp
    src/updater.hpp
    src/updater.cpp
    resources/TaskBai.manifest
    "${CMAKE_CURRENT_BINARY_DIR}/generated/version.rc"
)

target_include_directories(TaskBai PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources"
    "${CMAKE_CURRENT_BINARY_DIR}/generated"
)

target_link_libraries(TaskBai PRIVATE
    taskbai_core
    imgui
    d3d11
    dxgi
    dwmapi
    pdh
    powrprof
    iphlpapi
    ws2_32
    wintrust
    crypt32
    rstrtmgr
    comdlg32
    version
    winhttp
    bcrypt
    ole32
    oleaut32
    wbemuuid
    user32
    gdi32
    shell32
    advapi32
)

if(MSVC)
    target_compile_options(TaskBai PRIVATE /W4 /permissive- /utf-8 $<$<CONFIG:Release>:/O2;/GL;/Gy;/Gw>)
    target_link_options(TaskBai PRIVATE /MANIFESTUAC:NO $<$<CONFIG:Release>:/LTCG;/OPT:REF;/OPT:ICF>)
    target_compile_definitions(TaskBai PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
endif()

if(TASKBAI_BUILD_TESTS)
    enable_testing()
    foreach(test_name cmdline metrics process_utils process_rules ifeo smbios updater)
        add_executable(TaskBai_${test_name}_tests tests/test_${test_name}.cpp)
        target_link_libraries(TaskBai_${test_name}_tests PRIVATE taskbai_core)
        if(MSVC)
            target_compile_options(TaskBai_${test_name}_tests PRIVATE /W4 /permissive- /utf-8)
            target_link_options(TaskBai_${test_name}_tests PRIVATE $<$<CONFIG:Release>:/LTCG>)
        endif()
        add_test(NAME TaskBai_${test_name}_tests COMMAND TaskBai_${test_name}_tests)
    endforeach()
endif()
