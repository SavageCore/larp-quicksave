@echo off
rem Build quicksave.asi against the VISE SDK (header-only + CMake package).
rem Set VISE_SDK to the SDK folder (the one with include\vise.h), e.g.:
rem   set VISE_SDK=C:\SDK\VISE-Offline-Luau-0.1.0-windows-x64
if "%VISE_SDK%"=="" (
    echo Set VISE_SDK to the SDK folder first.
    exit /b 1
)
cmake -S . -B build -A x64 "-DCMAKE_PREFIX_PATH=%VISE_SDK%" -DCMAKE_COMPILE_WARNING_AS_ERROR=ON
cmake --build build --config Release --parallel
