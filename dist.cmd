@echo off
rem Package a GitHub-style release zip locally: dist\larp-quicksave-<version>-windows-x64.zip
rem Usage: dist.cmd [version]   (default 0.1.0-dev; a leading v is stripped)
rem Requires VISE_SDK to be set (see build.cmd).
setlocal
if "%VISE_SDK%"=="" (
    echo Set VISE_SDK to the SDK folder first.
    exit /b 1
)
set DIST_VERSION=%~1
if "%DIST_VERSION%"=="" set DIST_VERSION=0.1.0-dev
if "%DIST_VERSION:~0,1%"=="v" set DIST_VERSION=%DIST_VERSION:~1%
set QUICKSAVE_VERSION=%DIST_VERSION%
call build.cmd
if errorlevel 1 exit /b 1
set DIST=dist\larp-quicksave-v%DIST_VERSION%-windows-x64
if exist dist rmdir /s /q dist
mkdir "%DIST%\plugins" "%DIST%\scripts"
copy build\Release\quicksave.asi "%DIST%\plugins\" >NUL
copy quicksave.ini "%DIST%\plugins\" >NUL
copy src\quicksave_hud.luau "%DIST%\scripts\" >NUL
copy README.md "%DIST%\" >NUL
copy LICENSE "%DIST%\" >NUL
powershell -NoProfile -Command "Compress-Archive -Path '%DIST%\*' -DestinationPath '%DIST%.zip' -Force"
endlocal
