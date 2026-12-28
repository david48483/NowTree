@echo off
rem Runs bench.py with the Python of PlatformIO, or else with the normal one.
setlocal
set "BENCH_PYTHON=%USERPROFILE%\.platformio\penv\Scripts\python.exe"
if not exist "%BENCH_PYTHON%" set "BENCH_PYTHON=python"
"%BENCH_PYTHON%" "%~dp0bench.py" %*
