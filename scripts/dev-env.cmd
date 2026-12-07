@echo off
rem The toolchain on this machine is installed by scoop and none of it is on
rem PATH: git, gh, cmake and make are shims under %USERPROFILE%\scoop\shims,
rem gcc and windres live in %USERPROFILE%\scoop\apps\gcc\current\bin. PATH
rem instead names C:\Program Files\Git\cmd and C:\Program Files\GitHub CLI,
rem which do not exist. See README, "development environment and build".
rem
rem This file only changes PATH for the process it starts: it never edits the
rem machine environment.
rem
rem   scripts\dev-env.cmd git log -1     run one command with the tools on PATH
rem   scripts\dev-env.cmd powershell     work in a shell that has them
rem
rem Building alone does not need this: the mingw-scoop preset resolves gcc,
rem windres and make from %USERPROFILE%, but cmake itself still has to be on
rem PATH. node is not installed, so the icon generator in SPEC section 6
rem cannot run here.

setlocal
set "PATH=%USERPROFILE%\scoop\shims;%USERPROFILE%\scoop\apps\gcc\current\bin;%PATH%"

for %%T in (cmake make gcc windres git gh) do (
  where %%T >nul 2>nul || echo [dev-env] still missing: %%T
)

if "%~1"=="" (
  echo [dev-env] PATH is only changed for this process; pass a command to run.
  exit /b 2
)

%*
