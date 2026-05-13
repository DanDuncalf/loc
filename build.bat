@echo off
::
:: build.bat  --  Build LOC (Lines of Code Counter) with MSVC (cl.exe)
::
:: This script will automatically locate and run vcvars64.bat if cl.exe
:: is not already in the PATH.
::
::   Visual Studio 2019 / 2022  (Community edition is fine)
::

setlocal enabledelayedexpansion

:: Check if cl.exe is available
where cl >nul 2>nul
if %errorlevel% == 0 goto :build

echo cl.exe not found in PATH. Searching for Visual Studio environment...

:: Common locations for vcvars64.bat
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
set "VCVARS_FOUND="

:: Try vswhere.exe first (most reliable method for VS2017+)
if exist "%VSWHERE%" (
    for /f "usebackq tokens=*" %%i in (`"%VSWHERE%" -latest -property installationPath`) do (
        if exist "%%i\VC\Auxiliary\Build\vcvars64.bat" (
            set "VCVARS_FOUND=%%i\VC\Auxiliary\Build\vcvars64.bat"
            goto :found_vcvars
        )
    )
)

:: Check common manual paths for VS2022
for %%V in (2022 2021 2020 2019) do (
    for %%E in (Enterprise Professional Community BuildTools) do (
        if exist "%ProgramFiles%\Microsoft Visual Studio\%%V\%%E\VC\Auxiliary\Build\vcvars64.bat" (
            set "VCVARS_FOUND=%ProgramFiles%\Microsoft Visual Studio\%%V\%%E\VC\Auxiliary\Build\vcvars64.bat"
            goto :found_vcvars
        )
    )
)

:: Check version-numbered paths (VS2022 = 17, VS2019 = 16)
for %%N in (18 17 16 15) do (
    for %%E in (Enterprise Professional Community BuildTools) do (
        if exist "%ProgramFiles%\Microsoft Visual Studio\%%N\%%E\VC\Auxiliary\Build\vcvars64.bat" (
            set "VCVARS_FOUND=%ProgramFiles%\Microsoft Visual Studio\%%N\%%E\VC\Auxiliary\Build\vcvars64.bat"
            goto :found_vcvars
        )
    )
)

:: Check x86 (old VS versions)
for %%V in (2022 2019 2017) do (
    for %%E in (Enterprise Professional Community BuildTools) do (
        if exist "%ProgramFiles(x86)%\Microsoft Visual Studio\%%V\%%E\VC\Auxiliary\Build\vcvars64.bat" (
            set "VCVARS_FOUND=%ProgramFiles(x86)%\Microsoft Visual Studio\%%V\%%E\VC\Auxiliary\Build\vcvars64.bat"
            goto :found_vcvars
        )
    )
)

:: Check VS2015 and older
if exist "%ProgramFiles(x86)%\Microsoft Visual Studio 14.0\VC\bin\amd64\vcvars64.bat" (
    set "VCVARS_FOUND=%ProgramFiles(x86)%\Microsoft Visual Studio 14.0\VC\bin\amd64\vcvars64.bat"
    goto :found_vcvars
)

if not defined VCVARS_FOUND (
    echo.
    echo ERROR: Could not find Visual Studio vcvars64.bat
    echo.
    echo Please run this script from a "Visual Studio x64 Native Tools Command Prompt",
    echo or ensure Visual Studio 2019/2022 is installed.
    echo.
    exit /b 1
)

:found_vcvars
echo Found Visual Studio environment: %VCVARS_FOUND%
call "%VCVARS_FOUND%"
if errorlevel 1 (
    echo ERROR: Failed to initialize Visual Studio environment
    exit /b 1
)
echo.

:build
set TARGET=loc.exe
set SRC=loc.cpp

echo Building %TARGET%...

setlocal enabledelayedexpansion
set SOURCES=%SRC%
for %%f in (src\*.cpp) do set SOURCES=!SOURCES! %%f
cl /nologo /W3 /O2 /EHsc /std:c++17 /Fe:%TARGET% /Iinclude /I..\shared !SOURCES! ..\shared\platform.c ..\shared\strbuilder.c ..\shared\common.c

if errorlevel 1 goto :error

echo.
echo Build successful: %TARGET%
echo.

echo Building loc_service.exe...
set SOURCES_SVC=loc_service.cpp
for %%f in (src\*.cpp) do set SOURCES_SVC=!SOURCES_SVC! %%f
cl /nologo /W3 /O2 /EHsc /std:c++17 /Fe:loc_service.exe /Iinclude /I..\shared !SOURCES_SVC! ..\shared\platform.c ..\shared\strbuilder.c ..\shared\common.c

if errorlevel 1 goto :error

echo.
echo Build successful: loc_service.exe
echo.

:: -------------------------------------------------------------------
:: Test executables
:: -------------------------------------------------------------------

echo Building test executables...
echo.

call :build_test test_phase1.exe "tests\test_phase1.cpp src\loc_arena.cpp src\loc_index.cpp src\loc_persist.cpp src\loc_platform.cpp"
call :build_test test_phase2.exe "tests\test_phase2.cpp src\loc_scanner.cpp src\loc_builder.cpp src\loc_manifest.cpp src\loc_persist.cpp src\loc_index.cpp src\loc_arena.cpp src\loc_platform.cpp tests\test_util.cpp"
call :build_test test_phase3.exe "tests\test_phase3.cpp src\loc_agent.cpp src\loc_ipc.cpp src\loc_service_runtime.cpp src\loc_json.cpp src\loc_watcher.cpp src\loc_builder.cpp src\loc_scanner.cpp src\loc_manifest.cpp src\loc_persist.cpp src\loc_index.cpp src\loc_arena.cpp src\loc_platform.cpp tests\test_util.cpp"
call :build_test test_phase4.exe "tests\test_phase4.cpp src\loc_ipc.cpp src\loc_service_runtime.cpp src\loc_json.cpp src\loc_watcher.cpp src\loc_agent.cpp src\loc_builder.cpp src\loc_scanner.cpp src\loc_manifest.cpp src\loc_persist.cpp src\loc_index.cpp src\loc_arena.cpp src\loc_platform.cpp tests\test_util.cpp"
call :build_test test_phase5.exe "tests\test_phase5.cpp src\loc_watcher.cpp src\loc_service_runtime.cpp src\loc_json.cpp src\loc_ipc.cpp src\loc_agent.cpp src\loc_builder.cpp src\loc_scanner.cpp src\loc_manifest.cpp src\loc_persist.cpp src\loc_index.cpp src\loc_arena.cpp src\loc_platform.cpp tests\test_util.cpp"
call :build_test test_phase6.exe "tests\test_phase6.cpp src\loc_agent.cpp src\loc_ipc.cpp src\loc_service_runtime.cpp src\loc_json.cpp src\loc_watcher.cpp src\loc_builder.cpp src\loc_scanner.cpp src\loc_manifest.cpp src\loc_persist.cpp src\loc_index.cpp src\loc_arena.cpp src\loc_platform.cpp tests\test_util.cpp"
call :build_test loc_service_race_tester.exe "tests\loc_service_race_tester.cpp src\loc_agent.cpp src\loc_ipc.cpp src\loc_service_runtime.cpp src\loc_json.cpp src\loc_watcher.cpp src\loc_builder.cpp src\loc_scanner.cpp src\loc_manifest.cpp src\loc_persist.cpp src\loc_index.cpp src\loc_arena.cpp src\loc_platform.cpp tests\test_util.cpp"

echo.
echo All test builds complete.
echo.

goto :end

:build_test
set "EXE_NAME=%~1"
set "SRC_LIST=%~2"
set "BUILD_NEEDED="

if not exist "tests\%EXE_NAME%" (
    set BUILD_NEEDED=1
) else (
    for %%f in (%SRC_LIST%) do (
        if not defined BUILD_NEEDED (
            powershell -NoProfile -Command "try { $src = Get-Item '%%f' -ErrorAction Stop; $exe = Get-Item 'tests\%EXE_NAME%' -ErrorAction Stop; if ($src.LastWriteTime -gt $exe.LastWriteTime) { exit 0 } else { exit 1 } } catch { exit 1 }" >nul 2>nul
            if !errorlevel! == 0 set BUILD_NEEDED=1
        )
    )
)

if defined BUILD_NEEDED (
    echo Building tests\%EXE_NAME%...
    if not exist tests\obj mkdir tests\obj
    cl /nologo /W3 /O2 /EHsc /std:c++17 /Fe:tests\%EXE_NAME% /Fo:tests\obj\ /Iinclude /I..\shared %SRC_LIST% ..\shared\platform.c ..\shared\strbuilder.c ..\shared\common.c
    if errorlevel 1 goto :error
    echo Build successful: tests\%EXE_NAME%
) else (
    echo tests\%EXE_NAME% is up to date.
)
goto :eof

:error
echo.
echo BUILD FAILED.
exit /b 1

:end
endlocal
