cmake_minimum_required(VERSION 3.28)
# No VERSION here on purpose: the release tag is the only version source, and
# release.yml derives it from that tag. A VERSION line only goes stale.
project(Unsleep LANGUAGES C RC)

if(NOT WIN32)
  message(FATAL_ERROR "Unsleep requires Windows.")
endif()

# C89. CMake emits -std=c90, which is the current spelling of -std=c89, and
# C_EXTENSIONS OFF keeps GNU dialect extensions out. Comments are block
# comments only: GCC 15 rejects // under -std=c90.
# See docs/adr/0005-c89-native-win32-toolchain.md.
set(CMAKE_C_STANDARD 90)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

add_library(unsleep_core src/settings.c src/core.c src/strings.c)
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
  "${CMAKE_CURRENT_SOURCE_DIR}/resources/icons/source/gpt-cup-refinement-002.png"
  "${CMAKE_CURRENT_SOURCE_DIR}/resources/icons/generate-icons-gpt.mjs"
)

add_executable(unsleep WIN32 src/win32.c resources/unsleep.rc)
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
  # Settings tests write only inside this project-local area. The path is wide
  # because the settings module takes wide paths throughout.
  add_executable(unsleep_settings_tests tests/test_settings.c)
  target_link_libraries(unsleep_settings_tests PRIVATE unsleep_core)
  target_compile_definitions(unsleep_settings_tests PRIVATE
    "UNSLEEP_TEST_TMP_DIR=L\"${CMAKE_CURRENT_SOURCE_DIR}/.pi/tmp/core-tests\"")
  add_test(NAME settings COMMAND unsleep_settings_tests)

  # One executable per acceptance domain (ADR-0005): a failing
  # CTest case names the domain that broke.
  foreach(suite lifecycle display duration events)
    add_executable(unsleep_${suite}_tests tests/test_${suite}.c tests/test_support.c)
    target_link_libraries(unsleep_${suite}_tests PRIVATE unsleep_core)
    add_test(NAME ${suite} COMMAND unsleep_${suite}_tests)
  endforeach()
endif()

# MinGW only. The entry point is wWinMain, which MinGW selects with -municode,
# and -static keeps the "no runtime DLLs" promise: without it the C runtime
# helpers come from libgcc_s_seh-1.dll and libwinpthread-1.dll.
target_link_options(unsleep PRIVATE -municode -static)

# -Werror turns "keep -Wall -Wextra at zero warnings" (SPEC section 4) into a
# build failure instead of a line of output nobody reads. The tree is
# warning-free today, so this costs nothing until a warning appears.
foreach(target unsleep_core unsleep unsleep_settings_tests unsleep_lifecycle_tests unsleep_display_tests
                 unsleep_duration_tests unsleep_events_tests)
  if(TARGET ${target})
    target_compile_options(${target} PRIVATE -Wall -Wextra -Werror)
  endif()
endforeach()
