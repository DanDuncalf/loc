@echo off
setlocal enabledelayedexpansion

:: Build the race tester
:: Note: loc_service.cpp contains its own main() and should NOT be linked
:: into this test executable.  Only src\*.cpp (library code) is required.

echo Building loc_service_race_tester.exe...
cl /nologo /std:c++17 /W3 /EHsc /Fe:tests\loc_service_race_tester.exe tests\loc_service_race_tester.cpp src\*.cpp
if errorlevel 1 (
    echo BUILD FAILED
    exit /b 1
)

echo.
echo Running race tester for at least 30 seconds...
tests\loc_service_race_tester.exe --duration 30 --threads 8 --verbose
set EXITCODE=%errorlevel%

echo.
echo Race tester exited with code %EXITCODE%
if %EXITCODE% neq 0 (
    echo TEST FAILED
    exit /b 1
)

echo TEST PASSED
exit /b 0
