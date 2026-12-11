@echo off
rem IDS shared driving launcher. Reads shared_drive.txt (host, slot, lesson, host_auto).
rem   ids_shared.cmd join   - this driver station joins the host in its slot
rem   ids_shared.cmd host   - this PC hosts the shared world (no screen needed)
cd /d "%~dp0"
set host=127.0.0.1
set slot=0
set lesson=shared_kaduna_traffic
set host_auto=no
if exist shared_drive.txt (
  for /f "usebackq eol=# tokens=1,* delims==" %%a in ("shared_drive.txt") do set "%%a=%%b"
)
if /i "%~1"=="host" goto host
echo Joining shared drive on %host% as slot %slot% ...
ids_viewer.exe --join %host% --slot %slot% --devices data\devices\station.json %2 %3 %4 %5
goto :eof
:host
set AUTO=
if /i "%host_auto%"=="yes" set AUTO=--auto
echo Hosting data\lessons\%lesson%.json  (stations join on UDP 9100 + slot). Close this window to stop.
ids_headless.exe --lesson data\lessons\%lesson%.json --serve %AUTO% %2 %3 %4 %5
