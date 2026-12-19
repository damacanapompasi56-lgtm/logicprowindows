@echo off
setlocal
cd /d "C:\Users\user\Documents\GitHub\logicprowindows"
REM Clean build dir
if exist build rmdir /s /q build
REM Configure
cmake -S . -B build -G "Visual Studio 17 2022" -A x64 -DCMAKE_BUILD_TYPE=Debug > configure.log 2>&1
echo CONFIGURE_EXIT:%ERRORLEVEL% >> configure.log
type configure.log
REM Build only if configure succeeded
if %ERRORLEVEL% EQU 0 (
  cmake --build build --config Debug -- /m:4 > build.log 2>&1
  echo BUILD_EXIT:%ERRORLEVEL% >> build.log
  type build.log
)
echo DONE_ALL
