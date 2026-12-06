cmake_minimum_required(VERSION 3.28)
project(Unsleep VERSION 0.1.0 LANGUAGES C RC)

if(NOT WIN32)
  message(FATAL_ERROR "Unsleep requires Windows.")
endif()

# C89. CMake emits -std=c90, which is the current spelling of -std=c89, and
# C_EXTENSIONS OFF keeps GNU dialect extensions out. Comments are block
# comments only: GCC 15 rejects // under -std=c90. See SPEC.md section 7, item 9.
set(CMAKE_C_STANDARD 90)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

# The tray application is paused during the C migration (SPEC.md section 7).
# Its C++ sources and the icon/resource wiring are in git history at commit
# 7fd1f6d; they come back as src/win32.c and a resources target when that slice
# lands. Until then only the ported modules and their tests build.
add_library(unsleep_core src/settings.c src/core.c)
target_include_directories(unsleep_core PUBLIC include)

include(CTest)
if(BUILD_TESTING)
  # Settings tests write only inside this project-local area. The path is wide
  # because the settings module takes wide paths throughout.
  add_executable(unsleep_settings_tests tests/test_settings.c)
  target_link_libraries(unsleep_settings_tests PRIVATE unsleep_core)
  target_compile_definitions(unsleep_settings_tests PRIVATE
    "UNSLEEP_TEST_TMP_DIR=L\"${CMAKE_CURRENT_SOURCE_DIR}/.pi/tmp/core-tests\"")
  add_test(NAME settings COMMAND unsleep_settings_tests)

  # One executable per acceptance domain (SPEC.md section 7, item 12): a failing
  # CTest case names the domain that broke.
  foreach(suite lifecycle display duration events)
    add_executable(unsleep_${suite}_tests tests/test_${suite}.c tests/test_support.c)
    target_link_libraries(unsleep_${suite}_tests PRIVATE unsleep_core)
    add_test(NAME ${suite} COMMAND unsleep_${suite}_tests)
  endforeach()
endif()

foreach(target unsleep_core unsleep_settings_tests unsleep_lifecycle_tests unsleep_display_tests
                 unsleep_duration_tests unsleep_events_tests)
  if(TARGET ${target})
    target_compile_options(${target} PRIVATE -Wall -Wextra)
  endif()
endforeach()
