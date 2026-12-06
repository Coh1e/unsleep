cmake_minimum_required(VERSION 3.28)
project(Unsleep VERSION 0.1.0 LANGUAGES C RC)

if(NOT WIN32)
  message(FATAL_ERROR "Unsleep requires Windows.")
endif()

# C89. CMake emits -std=c90, which is the current spelling of -std=c89, and
# C_EXTENSIONS OFF keeps GNU dialect extensions out. The single named extension
# is the // comment: GCC accepts it in c89 mode, so -pedantic-errors must stay
# off or every comment becomes an error. See SPEC.md section 7, item 9.
set(CMAKE_C_STANDARD 90)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

# The tray application is paused during the C migration (SPEC.md section 7).
# Its C++ sources and the icon/resource wiring are in git history at commit
# 7fd1f6d; they come back as src/core.c, src/win32.c and a resources target when
# those slices land. Until then only the ported modules and their tests build.
add_library(unsleep_core src/settings.c)
target_include_directories(unsleep_core PUBLIC include)

include(CTest)
if(BUILD_TESTING)
  add_executable(unsleep_settings_tests tests/test_settings.c)
  target_link_libraries(unsleep_settings_tests PRIVATE unsleep_core)
  # Settings tests only write inside this project-local area. The path is wide
  # because the settings module takes wide paths throughout.
  target_compile_definitions(unsleep_settings_tests PRIVATE
    "UNSLEEP_TEST_TMP_DIR=L\"${CMAKE_CURRENT_SOURCE_DIR}/.pi/tmp/core-tests\"")
  add_test(NAME settings COMMAND unsleep_settings_tests)
endif()

foreach(target unsleep_core unsleep_settings_tests)
  if(TARGET ${target})
    target_compile_options(${target} PRIVATE -Wall -Wextra)
  endif()
endforeach()
