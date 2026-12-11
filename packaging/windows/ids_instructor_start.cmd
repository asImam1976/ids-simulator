@echo off
rem Starts the IDS instructor station with every driver station listed in stations.txt
rem (one HOST or HOST:PORT per line, # for comments). A line ids://HOST[:PORT] uses that shared
rem records server instead of the local records folder. Extra arguments are passed on.
cd /d "%~dp0"
setlocal EnableDelayedExpansion
set ARGS=
if exist stations.txt (
  for /f "usebackq eol=# tokens=1" %%s in ("stations.txt") do (
    set T=%%s
    if /i "!T:~0,6!"=="ids://" (set ARGS=!ARGS! --records %%s) else (set ARGS=!ARGS! --station %%s)
  )
)
ids_instructor.exe !ARGS! %*
