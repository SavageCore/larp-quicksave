@echo off
rem Package a GitHub-style release zip locally: dist\larp-quicksave-v<version>-windows-x64.zip
rem Usage: dist.cmd [version]   (default 0.2.0-dev; a leading v is stripped)
setlocal
set DIST_VERSION=%~1
if "%DIST_VERSION%"=="" set DIST_VERSION=0.2.0-dev
if "%DIST_VERSION:~0,1%"=="v" set DIST_VERSION=%DIST_VERSION:~1%
set QUICKSAVE_VERSION=%DIST_VERSION%
call build.cmd
if errorlevel 1 exit /b 1
set DIST=dist\larp-quicksave-v%DIST_VERSION%-windows-x64
if exist dist rmdir /s /q dist
mkdir "%DIST%\mods"
copy build\Release\quicksave.dll "%DIST%\mods\" >NUL
copy quicksave.ini "%DIST%\mods\" >NUL
copy README.md "%DIST%\" >NUL
copy LICENSE "%DIST%\" >NUL
powershell -NoProfile -Command "Compress-Archive -Path '%DIST%\*' -DestinationPath '%DIST%.zip' -Force"
endlocal
