cmake_minimum_required(VERSION 3.15)

if(CMAKE_CURRENT_SOURCE_DIR STREQUAL CMAKE_SOURCE_DIR)
    project(FishWorldTests LANGUAGES CXX)
    enable_testing()
endif()

add_library(fish_world_model STATIC ../src/fish_world.cpp)
target_include_directories(fish_world_model PUBLIC ../src)
target_compile_features(fish_world_model PUBLIC cxx_std_17)
set_target_properties(fish_world_model PROPERTIES CXX_EXTENSIONS OFF)

add_executable(world_tests world_tests.cpp)
target_link_libraries(world_tests PRIVATE fish_world_model)

if(MSVC)
    target_compile_options(fish_world_model PRIVATE /W4 /permissive-)
    target_compile_options(world_tests PRIVATE /W4 /permissive-)
else()
    target_compile_options(fish_world_model PRIVATE -Wall -Wextra -Wpedantic)
    target_compile_options(world_tests PRIVATE -Wall -Wextra -Wpedantic)
endif()

add_test(NAME fish_world_behaviour COMMAND world_tests)
