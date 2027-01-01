cmake_minimum_required(VERSION 3.22)
project(film_scoring_prototype VERSION 0.4.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(FILM_PROTOTYPE_NATIVE "Build with -march=native for local feasibility benchmarks" OFF)
option(FILM_PROTOTYPE_SANITIZE "Build with address and undefined-behaviour sanitizers" OFF)
option(FILM_PROTOTYPE_TSAN "Build with the thread sanitizer" OFF)

if(FILM_PROTOTYPE_SANITIZE AND FILM_PROTOTYPE_TSAN)
  message(FATAL_ERROR "FILM_PROTOTYPE_SANITIZE and FILM_PROTOTYPE_TSAN are mutually exclusive")
endif()

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

add_library(filmcore STATIC
  src/core/modal_bank.cpp
  src/core/sympathetic_bus.cpp
  src/core/felt_piano.cpp
  src/core/percussion.cpp
  src/core/plucked_string.cpp
  src/core/fdn16.cpp
  src/core/tuning.cpp
  src/core/preset.cpp
  src/core/engine.cpp
  src/core/wav.cpp
  src/core/alloc_tracker.cpp
)

target_include_directories(filmcore PUBLIC src)

function(film_compile_settings target)
  if(MSVC)
    target_compile_options(${target} PRIVATE /W4 /utf-8)
    target_compile_definitions(${target} PRIVATE NOMINMAX)
  else()
    target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic -Werror $<$<CONFIG:Release>:-O3>)
    if(FILM_PROTOTYPE_NATIVE)
      target_compile_options(${target} PRIVATE -march=native)
    endif()
  endif()
endfunction()

film_compile_settings(filmcore)
if(FILM_PROTOTYPE_NATIVE AND NOT MSVC)
  target_compile_definitions(filmcore PUBLIC FILM_PROTOTYPE_NATIVE_BUILD=1)
endif()

if(FILM_PROTOTYPE_SANITIZE)
  target_compile_options(filmcore PUBLIC -fsanitize=address,undefined -fno-omit-frame-pointer)
  target_link_options(filmcore PUBLIC -fsanitize=address,undefined)
  target_compile_definitions(filmcore PUBLIC FILM_PROTOTYPE_NO_ALLOC_HOOKS)
endif()

if(FILM_PROTOTYPE_TSAN)
  target_compile_options(filmcore PUBLIC -fsanitize=thread -fno-omit-frame-pointer)
  target_link_options(filmcore PUBLIC -fsanitize=thread)
  target_compile_definitions(filmcore PUBLIC FILM_PROTOTYPE_NO_ALLOC_HOOKS)
endif()

# The original benchmark/verification harness reads POSIX process statistics.
if(UNIX)
  add_executable(film_prototype
    src/standalone/main.cpp
    src/standalone/render.cpp
    src/standalone/verify.cpp
    src/standalone/bench.cpp
  )
  target_link_libraries(film_prototype PRIVATE filmcore)
  film_compile_settings(film_prototype)
endif()

add_executable(film_realism_probe src/standalone/realism.cpp)
add_executable(film_preset_probe src/standalone/preset_realism.cpp)
add_executable(film_core_tests tests/core_tests.cpp)
foreach(target film_realism_probe film_preset_probe film_core_tests)
  target_link_libraries(${target} PRIVATE filmcore)
  film_compile_settings(${target})
endforeach()

enable_testing()
add_test(NAME film_core_tests COMMAND film_core_tests)

# Strata shares one framework-independent engine across native and web hosts.
set_target_properties(filmcore PROPERTIES POSITION_INDEPENDENT_CODE ON)
add_library(strata STATIC
  src/strata/instrument.cpp
  src/strata/factory.cpp
  src/strata/ensemble.cpp
  src/strata/kinetic.cpp
  src/strata/grains.cpp
  src/strata/space.cpp
)
# Keep the scalar and four-path room interpolators on the same rounding
# boundaries even on hosts that support hardware fused multiply-add.
if(NOT MSVC)
  set_source_files_properties(src/strata/space.cpp PROPERTIES COMPILE_OPTIONS "-ffp-contract=off")
endif()
target_link_libraries(strata PUBLIC filmcore)
set_target_properties(strata PROPERTIES POSITION_INDEPENDENT_CODE ON)
film_compile_settings(strata)

set(STRATA_VST3_SDK "" CACHE PATH "Steinberg VST3 SDK 3.8.1 checkout. Leave empty to skip the plug-in.")
if(STRATA_VST3_SDK)
  enable_language(C)
  set(SMTG_ENABLE_WAYLAND_SUPPORT OFF CACHE BOOL "" FORCE)
  set(SMTG_ENABLE_VST3_PLUGIN_EXAMPLES OFF CACHE BOOL "" FORCE)
  set(SMTG_ENABLE_VST3_HOSTING_EXAMPLES OFF CACHE BOOL "" FORCE)
  set(SMTG_CREATE_PLUGIN_LINK OFF CACHE BOOL "" FORCE)
  add_subdirectory("${STRATA_VST3_SDK}" vst3sdk EXCLUDE_FROM_ALL)
  add_subdirectory(src/vst)
endif()

foreach(suite strata ensemble kinetic grains space factory)
  add_executable(${suite}_tests tests/${suite}_tests.cpp)
  target_link_libraries(${suite}_tests PRIVATE strata)
  add_test(NAME ${suite}_tests COMMAND ${suite}_tests)
endforeach()

add_test(NAME scoring_tests COMMAND factory_tests "${CMAKE_CURRENT_SOURCE_DIR}/artifacts/strata/Scoring")

add_executable(strata_catalog studio/catalog.cpp)
target_link_libraries(strata_catalog PRIVATE strata)
add_subdirectory(src/bounce)

add_executable(strata_bench src/standalone/strata_bench.cpp)
target_link_libraries(strata_bench PRIVATE strata)
film_compile_settings(strata_bench)

add_executable(strata_soak tools/strata_soak.cpp)
target_link_libraries(strata_soak PRIVATE strata)
film_compile_settings(strata_soak)

add_executable(strata_responses tools/strata_responses.cpp)
target_link_libraries(strata_responses PRIVATE strata)
film_compile_settings(strata_responses)
add_executable(strata_listen tools/strata_listen.cpp)
target_link_libraries(strata_listen PRIVATE strata)
film_compile_settings(strata_listen)
add_executable(scoring_comparison tools/scoring_comparison.cpp)
target_link_libraries(scoring_comparison PRIVATE strata)
add_executable(scoring_audit tools/scoring_audit.cpp)
target_link_libraries(scoring_audit PRIVATE filmcore)
film_compile_settings(scoring_audit)
add_test(NAME scoring_audit COMMAND scoring_audit)
