cmake_minimum_required(VERSION 3.22)
project(film_scoring_prototype VERSION 0.1.0 LANGUAGES CXX)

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
  src/core/master_chain.cpp
  src/core/cinematic.cpp
  src/core/tuning.cpp
  src/core/preset.cpp
  src/core/engine.cpp
  src/core/wav.cpp
  src/core/alloc_tracker.cpp
)

target_include_directories(filmcore PUBLIC src)

target_compile_options(filmcore PRIVATE
  -Wall -Wextra -Wpedantic -Werror
  $<$<CONFIG:Release>:-O3>
)

if(FILM_PROTOTYPE_NATIVE)
  target_compile_options(filmcore PRIVATE -march=native)
  target_compile_definitions(filmcore PUBLIC FILM_PROTOTYPE_NATIVE_BUILD=1)
endif()

if(FILM_PROTOTYPE_SANITIZE)
  target_compile_options(filmcore PUBLIC -fsanitize=address,undefined -fno-omit-frame-pointer)
  target_link_options(filmcore PUBLIC -fsanitize=address,undefined)
  target_compile_definitions(filmcore PRIVATE FILM_PROTOTYPE_NO_ALLOC_HOOKS)
endif()

if(FILM_PROTOTYPE_TSAN)
  target_compile_options(filmcore PUBLIC -fsanitize=thread -fno-omit-frame-pointer)
  target_link_options(filmcore PUBLIC -fsanitize=thread)
  target_compile_definitions(filmcore PRIVATE FILM_PROTOTYPE_NO_ALLOC_HOOKS)
endif()

add_executable(film_prototype
  src/standalone/main.cpp
  src/standalone/render.cpp
  src/standalone/verify.cpp
  src/standalone/bench.cpp
)
target_link_libraries(film_prototype PRIVATE filmcore)
target_compile_options(film_prototype PRIVATE -Wall -Wextra -Wpedantic -Werror $<$<CONFIG:Release>:-O3>)
if(FILM_PROTOTYPE_NATIVE)
  target_compile_options(film_prototype PRIVATE -march=native)
endif()

add_executable(film_realism_probe src/standalone/realism.cpp)
target_link_libraries(film_realism_probe PRIVATE filmcore)
target_compile_options(film_realism_probe PRIVATE -Wall -Wextra -Wpedantic -Werror $<$<CONFIG:Release>:-O3>)
if(FILM_PROTOTYPE_NATIVE)
  target_compile_options(film_realism_probe PRIVATE -march=native)
endif()

add_executable(film_preset_probe src/standalone/preset_realism.cpp)
target_link_libraries(film_preset_probe PRIVATE filmcore)
target_compile_options(film_preset_probe PRIVATE -Wall -Wextra -Wpedantic -Werror $<$<CONFIG:Release>:-O3>)
if(FILM_PROTOTYPE_NATIVE)
  target_compile_options(film_preset_probe PRIVATE -march=native)
endif()

add_executable(film_cinematic_probe src/standalone/cinematic_probe.cpp)
target_link_libraries(film_cinematic_probe PRIVATE filmcore)
target_compile_options(film_cinematic_probe PRIVATE -Wall -Wextra -Wpedantic -Werror $<$<CONFIG:Release>:-O3>)
if(FILM_PROTOTYPE_NATIVE)
  target_compile_options(film_cinematic_probe PRIVATE -march=native)
endif()

add_executable(film_core_tests tests/core_tests.cpp)
target_link_libraries(film_core_tests PRIVATE filmcore)
target_compile_options(film_core_tests PRIVATE -Wall -Wextra -Wpedantic -Werror $<$<CONFIG:Release>:-O3>)
if(FILM_PROTOTYPE_NATIVE)
  target_compile_options(film_core_tests PRIVATE -march=native)
endif()

enable_testing()
add_test(NAME film_core_tests COMMAND film_core_tests)
