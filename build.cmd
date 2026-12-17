@echo off
rem Build quicksave.dll, the standalone native mod.
cmake -S . -B build -A x64 -DCMAKE_COMPILE_WARNING_AS_ERROR=ON
if errorlevel 1 exit /b 1
cmake --build build --config Release --parallel
