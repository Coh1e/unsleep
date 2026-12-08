cmake_minimum_required(VERSION 3.28)
# No VERSION here on purpose: the release tag is the only version source, and
# release.yml derives it from that tag. A VERSION line only goes stale.
project(Unsleep LANGUAGES C RC)

if(NOT WIN32)
  message(FATAL_ERROR "Unsleep requires Windows.")
endif()

# C17 in ISO mode: -std=c17 without GNU dialect extensions. The style stays
# conservative (block comments only, declarations at the top of a block), and
# the few C99 features in use are listed in ADR-0008.
# See docs/adr/0008-c17-conservative-subset.md.
set(CMAKE_C_STANDARD 17)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

add_library(unsleep_core src/core/model.c src/core/text.c src/core/settings.c src/core/strings.c)
target_include_directories(unsleep_core PUBLIC include)

# The icon resources. Listed explicitly so replacing an .ico is a real build
# dependency: without this, editing an icon leaves a stale .rc.res and the link
# has "no work to do" even though the binary still carries the old picture. The
# paths are absolute because the OBJECT_DEPENDS edge is resolved from the build
# directory, not the source directory.
set(UNSLEEP_ICON_NAMES
  app.ico
  light-inactive.ico
  light-active.ico
  light-screen.ico
  light-screen-paused.ico
  light-duration.ico
  light-screen-duration.ico
  light-screen-paused-duration.ico
  dark-inactive.ico
  dark-active.ico
  dark-screen.ico
  dark-screen-paused.ico
  dark-duration.ico
  dark-screen-duration.ico
  dark-screen-paused-duration.ico
)
set(UNSLEEP_ICONS)
foreach(name ${UNSLEEP_ICON_NAMES})
  list(APPEND UNSLEEP_ICONS "${CMAKE_CURRENT_SOURCE_DIR}/resources/${name}")
endforeach()
set(UNSLEEP_MANIFEST "${CMAKE_CURRENT_SOURCE_DIR}/resources/app.manifest")

# The icon artwork the .ico files are converted from, plus the converter itself.
# They are not compiled, but a build that used them should notice when they
# change: rebuilding the .ico by hand and forgetting to reconfigure is exactly
# how stale pictures shipped before.
set(UNSLEEP_ICON_SOURCES
  "${CMAKE_CURRENT_SOURCE_DIR}/tools/icons/source/gpt-cup-refinement-002.png"
  "${CMAKE_CURRENT_SOURCE_DIR}/tools/icons/generate-icons-gpt.mjs"
)

add_executable(unsleep WIN32 src/win32/app.c src/win32/tray.c src/win32/system.c resources/unsleep.rc)
# The .rc includes the icons by file name, so CMake cannot see the edges on its
# own; declare them explicitly. OBJECT_DEPENDS is what makes `cmake --build`
# actually recompile the resources when a picture changes.
set_source_files_properties(${UNSLEEP_ICONS} ${UNSLEEP_MANIFEST} PROPERTIES HEADER_FILE_ONLY TRUE)
set_property(SOURCE resources/unsleep.rc APPEND PROPERTY OBJECT_DEPENDS "${UNSLEEP_ICONS};${UNSLEEP_MANIFEST}")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${UNSLEEP_ICON_SOURCES})
target_compile_definitions(unsleep PRIVATE UNICODE _UNICODE _WIN32_WINNT=0x0A00)
target_link_libraries(unsleep PRIVATE unsleep_core user32 shell32 advapi32 wtsapi32)

include(CTest)
if(BUILD_TESTING)
  # Settings tests write only inside the build tree. The path is wide because the
  # settings module takes wide paths throughout.
  add_executable(unsleep_settings_tests tests/test_settings.c)
  target_link_libraries(unsleep_settings_tests PRIVATE unsleep_core)
  target_compile_definitions(unsleep_settings_tests PRIVATE
    "UNSLEEP_TEST_TMP_DIR=L\"${CMAKE_CURRENT_BINARY_DIR}/core-tests\"")
  add_test(NAME settings COMMAND unsleep_settings_tests)

  # One executable per acceptance row: a failing CTest case names the row that
  # broke. The mapping is in SPEC.md §5.
  foreach(suite c1_lifecycle c2_timing c3_battery c4_lock_sleep c5_failure)
    add_executable(unsleep_${suite}_tests tests/test_${suite}.c tests/test_support.c)
    target_link_libraries(unsleep_${suite}_tests PRIVATE unsleep_core)
    add_test(NAME ${suite} COMMAND unsleep_${suite}_tests)
  endforeach()
endif()

# MinGW only. The entry point is wWinMain, which MinGW selects with -municode,
# and -static keeps the "no runtime DLLs" promise: without it the C runtime
# helpers come from libgcc_s_seh-1.dll and libwinpthread-1.dll.
target_link_options(unsleep PRIVATE -municode -static)

# The checks ADR-0008 promises. -Werror turns zero warnings into a build
# failure; -pedantic-errors rejects GNU dialect extensions while still
# accepting the allowlisted C99 features; -Wdeclaration-after-statement keeps
# the "declarations before statements" style mechanical. Every flag below was
# already at zero warnings when it was added.
#
# -fanalyzer is a separate configuration on purpose: it is slow and its
# diagnostics move with the GCC version, so it must not gate the default build.
option(UNSLEEP_ANALYZE "Run gcc's static analyzer over every target" OFF)

set(UNSLEEP_WARNINGS
  -Wall
  -Wextra
  -Werror
  -pedantic-errors
  -Wdeclaration-after-statement
  -Wshadow
  -Wcast-qual
  -Wstrict-prototypes
  -Wmissing-prototypes
  -Wold-style-definition
  -Wundef
  -Wformat=2
)

foreach(target unsleep_core unsleep unsleep_settings_tests unsleep_lifecycle_tests unsleep_display_tests
                 unsleep_duration_tests unsleep_events_tests)
  if(TARGET ${target})
    target_compile_options(${target} PRIVATE ${UNSLEEP_WARNINGS})
    if(UNSLEEP_ANALYZE)
      target_compile_options(${target} PRIVATE -fanalyzer)
    endif()
  endif()
endforeach()
