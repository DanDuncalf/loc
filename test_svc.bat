@echo off
cd /d E:\llama\loc
rmdir /s /q svc_test 2>nul
mkdir svc_test
echo int main() { return 0; } > svc_test\main.cpp
start /b loc_service.exe start svc_test --watch --init
timeout /t 2 /nobreak > nul
echo. >> svc_test\main.cpp
timeout /t 3 /nobreak > nul
type svc_test\.LOC\manifest.json
loc_service.exe stop svc_test
rmdir /s /q svc_test
