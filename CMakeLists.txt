cmake_minimum_required(VERSION 3.21)
project(spining-fish LANGUAGES CXX RC)

if(NOT WIN32 OR NOT MSVC)
    message(FATAL_ERROR "The GPU overlay requires MSVC and a Windows SDK containing d2d1_3.h")
endif()
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
add_compile_definitions(UNICODE _UNICODE NOMINMAX _WIN32_WINNT=0x0A00 NTDDI_VERSION=0x0A000001)
add_compile_options(/W4 /permissive- /utf-8)

add_library(fish_world_model STATIC src/fish_world.cpp src/sings.cpp)
target_include_directories(fish_world_model PUBLIC src)
add_library(fish_graphics STATIC src/sprite_renderer.cpp src/overlay_host.cpp)
target_include_directories(fish_graphics PUBLIC src)
target_link_libraries(fish_graphics PUBLIC d3d11 dxgi d2d1 dcomp ole32 windowscodecs user32)
add_library(fish_application STATIC src/application.cpp)
target_link_libraries(fish_application PUBLIC fish_world_model fish_graphics shell32 advapi32)

# Every executable initializing the renderer owns the embedded image resources.
function(fish_resources target)
    target_sources(${target} PRIVATE src/resources.rc)
    target_include_directories(${target} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" src)
endfunction()

option(BUILD_CONSOLE "Build a console entry point for debugging" OFF)
if(BUILD_CONSOLE)
    add_executable(${PROJECT_NAME} src/main.cpp)
    target_compile_definitions(${PROJECT_NAME} PRIVATE FISH_CONSOLE)
else()
    add_executable(${PROJECT_NAME} WIN32 src/main.cpp)
endif()
target_link_libraries(${PROJECT_NAME} PRIVATE fish_application)
fish_resources(${PROJECT_NAME})

option(BUILD_BENCHMARK "Build the private-desktop performance probe" OFF)
if(BUILD_BENCHMARK)
    add_executable(performance_benchmark tests/performance_benchmark.cpp)
    target_link_libraries(performance_benchmark PRIVATE fish_world_model fish_graphics)
    fish_resources(performance_benchmark)
endif()

include(CTest)
if(BUILD_TESTING)
    add_executable(world_tests tests/world_tests.cpp)
    target_link_libraries(world_tests PRIVATE fish_world_model)
    add_test(NAME fish_world_behaviour COMMAND world_tests)

    add_executable(renderer_smoke tests/renderer_smoke.cpp)
    target_link_libraries(renderer_smoke PRIVATE fish_graphics)
    fish_resources(renderer_smoke)
    add_test(NAME renderer_native_smoke COMMAND renderer_smoke)

    add_executable(overlay_host_tests tests/overlay_host_tests.cpp)
    target_link_libraries(overlay_host_tests PRIVATE fish_graphics)
    add_test(NAME overlay_host_native COMMAND overlay_host_tests)

    add_executable(application_smoke tests/application_smoke.cpp)
    target_link_libraries(application_smoke PRIVATE fish_application)
    fish_resources(application_smoke)
    add_test(NAME application_native_smoke COMMAND application_smoke)
    set_tests_properties(renderer_native_smoke overlay_host_native application_native_smoke
                         PROPERTIES TIMEOUT 90 RUN_SERIAL TRUE)
    if(BUILD_BENCHMARK)
        # CLI-only: do not run performance samples or impose timing thresholds in CI.
        add_test(NAME benchmark_cli COMMAND ${CMAKE_COMMAND}
                 "-DBENCHMARK=$<TARGET_FILE:performance_benchmark>"
                 -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/benchmark_cli.cmake")
        set_tests_properties(benchmark_cli PROPERTIES TIMEOUT 15)
    endif()
endif()
