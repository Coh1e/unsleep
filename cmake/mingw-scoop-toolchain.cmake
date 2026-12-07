# 开发机的 MinGW-w64 由 scoop 安装，gcc、windres 与 make 都不在 PATH 上：
# PATH 里的 C:\Program Files\Git\cmd、C:\Program Files\GitHub CLI\ 指向不存在的目录。
# 这里从 %USERPROFILE% 推出 scoop 的实际位置，configure 就不再依赖 PATH。
#
# 工具已经在 PATH 上的机器不要用这个文件，直接用 CMakePresets.json 里的 mingw preset。

file(TO_CMAKE_PATH "$ENV{USERPROFILE}" _unsleep_home)

set(_unsleep_gcc     "${_unsleep_home}/scoop/apps/gcc/current/bin")
set(_unsleep_shims   "${_unsleep_home}/scoop/shims")

foreach(_unsleep_tool
        "${_unsleep_gcc}/gcc.exe"
        "${_unsleep_gcc}/windres.exe"
        "${_unsleep_shims}/make.exe")
  if(NOT EXISTS "${_unsleep_tool}")
    message(FATAL_ERROR
      "expected ${_unsleep_tool}; scoop 的 MinGW-w64 布局变了？改用 mingw preset 并自备 PATH。")
  endif()
endforeach()

set(CMAKE_C_COMPILER  "${_unsleep_gcc}/gcc.exe"  CACHE FILEPATH "")
set(CMAKE_RC_COMPILER "${_unsleep_gcc}/windres.exe" CACHE FILEPATH "")
set(CMAKE_MAKE_PROGRAM "${_unsleep_shims}/make.exe" CACHE FILEPATH "")
