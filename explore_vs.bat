@echo off
setlocal
echo ==== Root ====
dir "C:\Program Files\Microsoft Visual Studio" /b /ad
echo ==== 18 ====
dir "C:\Program Files\Microsoft Visual Studio\18" /b /ad
echo ==== Common7 IDE ====
dir "C:\Program Files\Microsoft Visual Studio\18\Common7\IDE" /b /ad 2>nul
echo ==== VC Auxiliary Build ====
dir "C:\Program Files\Microsoft Visual Studio\18\VC\Auxiliary\Build" /b 2>nul
echo ==== vswhere ====
"C:\Program Files (x86)\Microsoft Visual Studio\Installer\vswhere.exe" -products * -format json > vswhere2.log 2>&1
type vswhere2.log
