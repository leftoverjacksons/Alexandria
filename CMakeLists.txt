cmake_minimum_required(VERSION 3.16)
project(alexandria C)

set(CMAKE_C_STANDARD 99)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE RelWithDebInfo)
endif()

option(ALX_SANITIZE "Build with address/undefined sanitizers" OFF)
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
  add_compile_options(-Wall -Wextra -Wpedantic -Wshadow -Wconversion -Wno-sign-conversion)
  if(ALX_SANITIZE)
    add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer)
    add_link_options(-fsanitize=address,undefined)
  endif()
endif()

find_package(PkgConfig REQUIRED)
pkg_check_modules(ZSTD REQUIRED IMPORTED_TARGET libzstd)

add_subdirectory(core)

add_executable(alx tools/alx.c)
target_compile_definitions(alx PRIVATE _POSIX_C_SOURCE=199309L)
target_link_libraries(alx PRIVATE alx_core)

add_executable(alx-shot tools/alx_shot.c tools/png.c)
target_link_libraries(alx-shot PRIVATE alx_core)

# Simulator: SDL2 window if available, otherwise headless-only.
find_package(SDL2 QUIET)
add_executable(alx-sim sim/alx_sim.c tools/png.c)
target_include_directories(alx-sim PRIVATE tools)
target_link_libraries(alx-sim PRIVATE alx_core)
if(SDL2_FOUND)
  target_link_libraries(alx-sim PRIVATE SDL2::SDL2)
  message(STATUS "alx-sim: SDL2 found, interactive mode enabled")
else()
  target_compile_definitions(alx-sim PRIVATE ALX_SIM_HEADLESS_ONLY)
  message(STATUS "alx-sim: SDL2 not found, headless only")
endif()

enable_testing()
add_executable(test_core tests/test_core.c)
target_link_libraries(test_core PRIVATE alx_core)
add_test(NAME core_unit COMMAND test_core)
