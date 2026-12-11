# Build the IDS simulator with Visual Studio 2022 (MSVC) and package the Windows installer.
# Needs: Visual Studio 2022 with "Desktop development with C++" (includes CMake), Git, and NSIS 3
# (winget install NSIS.NSIS  or  choco install nsis). Run from any PowerShell prompt:
#   powershell -ExecutionPolicy Bypass -File packaging\windows\build_installer.ps1
# Output: dist\IDS-Simulator-<version>-win64-setup.exe
param([string]$Build = "build-msvc", [switch]$SkipTests)
$ErrorActionPreference = "Stop"
$Root = Resolve-Path (Join-Path $PSScriptRoot "..\..")
Set-Location $Root
$Version = (Select-String -Path CMakeLists.txt -Pattern 'project\(IDSEngine VERSION ([0-9.]+)').Matches[0].Groups[1].Value

cmake -S . -B $Build -G "Visual Studio 17 2022" -A x64
if ($LASTEXITCODE) { throw "configure failed" }
cmake --build $Build --config Release --parallel
if ($LASTEXITCODE) { throw "build failed" }
if (-not $SkipTests) {
  ctest --test-dir $Build -C Release --output-on-failure
  if ($LASTEXITCODE) { throw "tests failed" }
}
$Stage = Join-Path $Build "stage"
if (Test-Path $Stage) { Remove-Item -Recurse -Force $Stage }
cmake --install $Build --config Release --prefix $Stage
if ($LASTEXITCODE) { throw "install failed" }
# makensis resolves relative File paths against the .nsi folder, so hand it an absolute stage path.
$Stage = (Resolve-Path $Stage).Path

$makensis = (Get-Command makensis.exe -ErrorAction SilentlyContinue).Source
if (-not $makensis) {
  foreach ($p in @("${env:ProgramFiles(x86)}\NSIS\makensis.exe", "$env:ProgramFiles\NSIS\makensis.exe")) {
    if (Test-Path $p) { $makensis = $p; break }
  }
}
if (-not $makensis) { throw "NSIS not found: winget install NSIS.NSIS" }
New-Item -ItemType Directory -Force dist | Out-Null
$Out = Join-Path $Root "dist\IDS-Simulator-$Version-win64-setup.exe"
& $makensis /V2 "/DVERSION=$Version" "/DSTAGE=$Stage" "/DOUTFILE=$Out" packaging\windows\ids.nsi
if ($LASTEXITCODE) { throw "makensis failed" }
Write-Host "Installer: $Out"
