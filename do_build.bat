@echo off
setlocal
"C:\Program Files (x86)\Microsoft Visual Studio\Installer\vswhere.exe" -products * -legacy -format json > vswhere.log 2>&1
echo ==== VSWHERE ====
type vswhere.log
echo ==== CONFIGURE ====
cmake -S . -B build -G "Visual Studio 17 2022" -A x64 -DCMAKE_BUILD_TYPE=Debug > configure.log 2>&1
type configure.log
echo ==== BUILD ====
cmake --build build --config Debug -- /m:4 > build.log 2>&1
type build.log
echo DONE
