@echo off
call "C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat"
cl /nologo /std:c++17 /W3 /EHsc /Fe:tests\loc_service_race_tester.exe tests\loc_service_race_tester.cpp src\*.cpp
exit /b %errorlevel%
