@echo off
setlocal EnableExtensions

set "SRC_DIR=%~dp0"
set "DEST_DIR=%USERPROFILE%\Tools\bin"

if not "%~1"=="" set "DEST_DIR=%~1"

if not exist "%SRC_DIR%loc.exe" (
    echo ERROR: "%SRC_DIR%loc.exe" not found.
    echo Please run build.bat first.
    exit /b 1
)

if not exist "%DEST_DIR%" (
    mkdir "%DEST_DIR%" || (
        echo ERROR: Could not create "%DEST_DIR%".
        exit /b 1
    )
)

copy /Y "%SRC_DIR%loc.exe" "%DEST_DIR%\" >nul || (
    echo ERROR: Failed to copy loc.exe.
    exit /b 1
)

echo Deployed to "%DEST_DIR%":
echo   - loc.exe

echo.
echo Make sure "%DEST_DIR%" is in your PATH to use loc from anywhere.

endlocal
exit /b 0
