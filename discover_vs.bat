@echo off
"C:\Program Files (x86)\Microsoft Visual Studio\Installer\vswhere.exe" -products * -legacy -format json > vswhere.log 2>&1
type vswhere.log
