; Indigenous Driving Simulator (IDS) - Windows installer
;
; Build (after `cmake --install <build> --prefix <stage>`):
;   makensis /DVERSION=0.1.2 /DSTAGE=<stage> /DOUTFILE=<out.exe> packaging/windows/ids.nsi
; or simply run packaging/windows/build_installer.ps1 (Windows) / build_installer.sh (Linux cross).
;
; Install types: Driver station, Instructor station, Full (both on one PC, for demos/testing).
; Everything goes into one writable folder (default C:\IDS-Simulator) because the programs read
; data\ and write records\ and sessions\ relative to their working folder, and Road Studio adds
; maps and lessons to data\ on deployed stations. Silent install: setup.exe /S /TYPE=station
; (or instructor, full) [/D=C:\path].

Unicode true
SetCompressor /SOLID lzma
RequestExecutionLevel admin
ManifestDPIAware true

!ifndef VERSION
  !define VERSION "0.0.0"
!endif
!ifndef STAGE
  !error "Pass /DSTAGE=<folder produced by cmake --install>"
!endif
!ifndef OUTFILE
  !define OUTFILE "IDS-Simulator-${VERSION}-win64-setup.exe"
!endif

!define APPNAME "IDS Simulator"
!define LONGNAME "Indigenous Driving Simulator"
!define UNINSTKEY "Software\Microsoft\Windows\CurrentVersion\Uninstall\IDS-Simulator"
!define SMDIR "$SMPROGRAMS\${APPNAME}"

!include "MUI2.nsh"
!include "x64.nsh"
!include "FileFunc.nsh"
!include "LogicLib.nsh"

Name "${LONGNAME} ${VERSION}"
OutFile "${OUTFILE}"
InstallDir "C:\IDS-Simulator"
InstallDirRegKey HKLM "${UNINSTKEY}" "InstallLocation"
BrandingText "${LONGNAME} ${VERSION}"

VIProductVersion "${VERSION}.0"
VIAddVersionKey "ProductName" "${LONGNAME}"
VIAddVersionKey "FileDescription" "${LONGNAME} installer"
VIAddVersionKey "FileVersion" "${VERSION}"
VIAddVersionKey "ProductVersion" "${VERSION}"
VIAddVersionKey "LegalCopyright" "Nigerian Army"

!define MUI_ABORTWARNING
!define MUI_COMPONENTSPAGE_SMALLDESC
!define MUI_WELCOMEPAGE_TITLE "${LONGNAME} ${VERSION}"
!define MUI_WELCOMEPAGE_TEXT "This installs the IDS driving simulator.$\r$\n$\r$\nChoose Driver station on each rig PC (wheel, pedals, shifter, screens) and Instructor station on the instructor's PC. Full installs both, for demonstrations or testing on one computer.$\r$\n$\r$\nTrainee records and session recordings already in the install folder are kept on upgrade and on uninstall."
!define MUI_FINISHPAGE_RUN
!define MUI_FINISHPAGE_RUN_TEXT "Show the connected wheel, pedals and shifter now"
!define MUI_FINISHPAGE_RUN_FUNCTION RunDeviceCheck
!define MUI_FINISHPAGE_SHOWREADME ""
!define MUI_FINISHPAGE_SHOWREADME_FUNCTION OpenGuide
!define MUI_FINISHPAGE_SHOWREADME_TEXT "Open the installation and rig setup guide"

!insertmacro MUI_PAGE_WELCOME
!insertmacro MUI_PAGE_COMPONENTS
!insertmacro MUI_PAGE_DIRECTORY
!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_PAGE_FINISH
!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_LANGUAGE "English"

InstType "Driver station (rig PC)"
InstType "Instructor station"
InstType "Full (driver + instructor on one PC)"

; ---------------------------------------------------------------------------------------------
Section "Simulator data and guides (required)" SecCore
  SectionIn 1 2 3 RO
  SetOutPath "$INSTDIR"
  File "${STAGE}\README.md"
  ; update check (docs\UPDATES.md) and offline licences (docs\LICENSING.md), on every PC
  File "${STAGE}\ids_update.exe"
  File "${STAGE}\ids_licence.exe"
  SetOutPath "$INSTDIR\docs"
  File /r "${STAGE}\docs\*.*"
  SetOutPath "$INSTDIR\data"
  File /r "${STAGE}\data\*.*"
  CreateDirectory "$INSTDIR\records"
  CreateDirectory "$INSTDIR\sessions"
  ; Station calibration lives in its own file so an upgrade never overwrites a calibrated rig.
  ${IfNot} ${FileExists} "$INSTDIR\data\devices\station.json"
    CopyFiles /SILENT "$INSTDIR\data\devices\single_wheel_default.json" "$INSTDIR\data\devices\station.json"
  ${EndIf}
  ; Let ordinary (non-admin) trainee/instructor accounts write records, sessions, maps and lessons.
  nsExec::ExecToLog 'icacls "$INSTDIR" /grant *S-1-5-32-545:(OI)(CI)M /T /C /Q'
  Pop $0

  CreateDirectory "${SMDIR}"
  SetOutPath "$INSTDIR"
  CreateShortCut "${SMDIR}\IDS Command Prompt.lnk" "$SYSDIR\cmd.exe" '/K title IDS Simulator && echo Programs: ids_viewer ids_headless ids_instructor ids_records ids_records_server ids_roadimport ids_roadstudio ids_scenario ids_update ids_licence  (add --help)' "$SYSDIR\cmd.exe" 0
  CreateShortCut "${SMDIR}\Open IDS folder.lnk" "$INSTDIR"
  CreateShortCut "${SMDIR}\Check for updates.lnk" "$SYSDIR\cmd.exe" '/K ids_update.exe check' "$INSTDIR\ids_update.exe" 0
  CreateShortCut "${SMDIR}\Station ID and licence.lnk" "$SYSDIR\cmd.exe" '/K ids_licence.exe status' "$INSTDIR\ids_licence.exe" 0
  CreateShortCut "${SMDIR}\Installation and rig setup guide.lnk" "$WINDIR\notepad.exe" '"$INSTDIR\docs\WINDOWS_INSTALL.md"'
  CreateShortCut "${SMDIR}\Uninstall IDS Simulator.lnk" "$INSTDIR\uninstall.exe"

  WriteUninstaller "$INSTDIR\uninstall.exe"
  WriteRegStr HKLM "${UNINSTKEY}" "DisplayName" "${LONGNAME}"
  WriteRegStr HKLM "${UNINSTKEY}" "DisplayVersion" "${VERSION}"
  WriteRegStr HKLM "${UNINSTKEY}" "Publisher" "Nigerian Army"
  WriteRegStr HKLM "${UNINSTKEY}" "InstallLocation" "$INSTDIR"
  WriteRegStr HKLM "${UNINSTKEY}" "UninstallString" '"$INSTDIR\uninstall.exe"'
  WriteRegStr HKLM "${UNINSTKEY}" "QuietUninstallString" '"$INSTDIR\uninstall.exe" /S'
  WriteRegDWORD HKLM "${UNINSTKEY}" "NoModify" 1
  WriteRegDWORD HKLM "${UNINSTKEY}" "NoRepair" 1
SectionEnd

Section "Driver station (3D simulator, wheel/pedals/shifter, network station)" SecStation
  SectionIn 1 3
  SetOutPath "$INSTDIR"
  File "${STAGE}\ids_viewer.exe"
  File "${STAGE}\ids_headless.exe"
  CreateShortCut "${SMDIR}\IDS Driver Station.lnk" "$INSTDIR\ids_viewer.exe" '--devices data\devices\station.json' "$INSTDIR\ids_viewer.exe" 0
  CreateShortCut "${SMDIR}\IDS Driver Station (full screen).lnk" "$INSTDIR\ids_viewer.exe" '--devices data\devices\station.json --fullscreen' "$INSTDIR\ids_viewer.exe" 0
  CreateShortCut "${SMDIR}\IDS Driver Station (low graphics).lnk" "$INSTDIR\ids_viewer.exe" '--devices data\devices\station.json --quality low' "$INSTDIR\ids_viewer.exe" 0
  CreateShortCut "${SMDIR}\IDS Driver Station (triple screen).lnk" "$INSTDIR\ids_viewer.exe" '--devices data\devices\station.json --display data\display\triple_27in_45deg.json' "$INSTDIR\ids_viewer.exe" 0
  CreateShortCut "${SMDIR}\Edit triple-screen measurements.lnk" "$WINDIR\notepad.exe" '"$INSTDIR\data\display\triple_27in_45deg.json"'
  CreateShortCut "${SMDIR}\IDS Driver Station (VR headset).lnk" "$INSTDIR\ids_viewer.exe" '--devices data\devices\station.json --vr' "$INSTDIR\ids_viewer.exe" 0
  CreateShortCut "${SMDIR}\Calibrate wheel and pedals.lnk" "$INSTDIR\ids_viewer.exe" '--devices data\devices\station.json --calibrate' "$INSTDIR\ids_viewer.exe" 0
  CreateShortCut "${SMDIR}\Wheel, pedals and shifter check.lnk" "$SYSDIR\cmd.exe" '/K ids_viewer.exe --list-devices' "$INSTDIR\ids_viewer.exe" 0
  CreateShortCut "${SMDIR}\IDS Network Station (no graphics).lnk" "$SYSDIR\cmd.exe" '/K ids_headless.exe --serve' "$INSTDIR\ids_headless.exe" 0
  ; shared driving (several trainees, AI traffic): docs\MULTIDRIVER.md
  File "${STAGE}\ids_shared.cmd"
  SetOverwrite off
  File "${STAGE}\shared_drive.txt"
  SetOverwrite on
  CreateShortCut "${SMDIR}\IDS Shared Drive - join host.lnk" "$INSTDIR\ids_shared.cmd" "join" "$INSTDIR\ids_viewer.exe" 0
  CreateShortCut "${SMDIR}\IDS Shared Drive - host on this PC.lnk" "$INSTDIR\ids_shared.cmd" "host" "$INSTDIR\ids_headless.exe" 0
  CreateShortCut "${SMDIR}\Edit shared drive settings.lnk" "$WINDIR\notepad.exe" '"$INSTDIR\shared_drive.txt"'
  CreateShortCut "${SMDIR}\IDS Driving in traffic (this PC).lnk" "$INSTDIR\ids_viewer.exe" '--lesson data\lessons\traffic_kaduna_unguwar_sarki.json --devices data\devices\station.json' "$INSTDIR\ids_viewer.exe" 0
  CreateShortCut "${SMDIR}\IDS Night drive in rain (this PC).lnk" "$INSTDIR\ids_viewer.exe" '--lesson data\lessons\night_rain_kaduna_unguwar_sarki.json --devices data\devices\station.json' "$INSTDIR\ids_viewer.exe" 0
  CreateShortCut "$DESKTOP\IDS Driver Station.lnk" "$INSTDIR\ids_viewer.exe" '--devices data\devices\station.json' "$INSTDIR\ids_viewer.exe" 0
SectionEnd

Section "Instructor station (live monitoring, replay, trainee records)" SecInstructor
  SectionIn 2 3
  SetOutPath "$INSTDIR"
  File "${STAGE}\ids_instructor.exe"
  File "${STAGE}\ids_scenario.exe"
  File "${STAGE}\ids_records.exe"
  File "${STAGE}\ids_records_server.exe"
  File "${STAGE}\ids_instructor_start.cmd"
  ; the station list is the instructor's own: write the template only on first install
  SetOverwrite off
  File "${STAGE}\stations.txt"
  SetOverwrite on
  CreateShortCut "${SMDIR}\IDS Instructor Station.lnk" "$INSTDIR\ids_instructor_start.cmd" "" "$INSTDIR\ids_instructor.exe" 0
  CreateShortCut "${SMDIR}\IDS Scenario Editor.lnk" "$INSTDIR\ids_scenario.exe" "" "$INSTDIR\ids_scenario.exe" 0
  CreateShortCut "${SMDIR}\Edit instructor station list.lnk" "$WINDIR\notepad.exe" '"$INSTDIR\stations.txt"'
  CreateShortCut "$DESKTOP\IDS Instructor Station.lnk" "$INSTDIR\ids_instructor_start.cmd" "" "$INSTDIR\ids_instructor.exe" 0
SectionEnd

Section "Road Studio and road import tools" SecRoads
  SectionIn 1 2 3
  SetOutPath "$INSTDIR"
  File "${STAGE}\ids_roadstudio.exe"
  File "${STAGE}\ids_roadimport.exe"
  SetOutPath "$INSTDIR\tools"
  File /r "${STAGE}\tools\*.*"
  SetOutPath "$INSTDIR"
  CreateShortCut "${SMDIR}\IDS Road Studio.lnk" "$INSTDIR\ids_roadstudio.exe" "" "$INSTDIR\ids_roadstudio.exe" 0
SectionEnd

Section "Allow station-instructor traffic through Windows Firewall" SecFirewall
  SectionIn 1 2 3
  ; Program rules (not port rules) so any configured instructor/telemetry port works.
  !macro IDS_FW NAME EXE
    nsExec::ExecToLog 'netsh advfirewall firewall delete rule name="${NAME}"'
    Pop $0
    ${If} ${FileExists} "$INSTDIR\${EXE}"
      nsExec::ExecToLog 'netsh advfirewall firewall add rule name="${NAME}" dir=in action=allow program="$INSTDIR\${EXE}" protocol=UDP enable=yes profile=any'
      Pop $0
    ${EndIf}
  !macroend
  !insertmacro IDS_FW "IDS Driver Station" "ids_viewer.exe"
  !insertmacro IDS_FW "IDS Network Station" "ids_headless.exe"
  !insertmacro IDS_FW "IDS Instructor Station" "ids_instructor.exe"
  ; shared records server (TCP 9300), used when one PC keeps the records for several instructor stations
  nsExec::ExecToLog 'netsh advfirewall firewall delete rule name="IDS Records Server"'
  Pop $0
  ${If} ${FileExists} "$INSTDIR\ids_records_server.exe"
    nsExec::ExecToLog 'netsh advfirewall firewall add rule name="IDS Records Server" dir=in action=allow program="$INSTDIR\ids_records_server.exe" protocol=TCP enable=yes profile=any'
    Pop $0
  ${EndIf}
SectionEnd

Section "-finish"
  ${GetSize} "$INSTDIR" "/S=0K" $0 $1 $2
  IntFmt $0 "0x%08X" $0
  WriteRegDWORD HKLM "${UNINSTKEY}" "EstimatedSize" "$0"
SectionEnd

LangString DESC_Core ${LANG_ENGLISH} "Vehicles, lessons, Kaduna roads and elevation, device profiles and the guides. Always installed."
LangString DESC_Station ${LANG_ENGLISH} "ids_viewer (driver's 3D view, mirrors, dashboard, wheel force feedback) and ids_headless (network station without graphics). Install on every rig PC."
LangString DESC_Instructor ${LANG_ENGLISH} "ids_instructor (watch and control several stations, replay, assessment) ids_records (records, PDF/HTML/CSV export) and ids_records_server (shared records for several instructor stations)."
LangString DESC_Roads ${LANG_ENGLISH} "Road Studio (import OpenStreetMap/OpenDRIVE/SRTM, draw roads, build route lessons) and ids_roadimport."
LangString DESC_Firewall ${LANG_ENGLISH} "Adds inbound UDP rules so the instructor station can reach driver stations on the local network (port 9100 by default, 9100 + slot for shared driving, telemetry 9200), and inbound TCP for the shared records server (port 9300)."
!insertmacro MUI_FUNCTION_DESCRIPTION_BEGIN
  !insertmacro MUI_DESCRIPTION_TEXT ${SecCore} $(DESC_Core)
  !insertmacro MUI_DESCRIPTION_TEXT ${SecStation} $(DESC_Station)
  !insertmacro MUI_DESCRIPTION_TEXT ${SecInstructor} $(DESC_Instructor)
  !insertmacro MUI_DESCRIPTION_TEXT ${SecRoads} $(DESC_Roads)
  !insertmacro MUI_DESCRIPTION_TEXT ${SecFirewall} $(DESC_Firewall)
!insertmacro MUI_FUNCTION_DESCRIPTION_END

Function .onInit
  ${IfNot} ${RunningX64}
    MessageBox MB_ICONSTOP "IDS Simulator needs 64-bit Windows 10 or 11."
    Abort
  ${EndIf}
  SetRegView 64
  SetShellVarContext all
  ; /TYPE=station|instructor|full picks the install type (useful with /S for silent rig rollout).
  ${GetParameters} $R0
  ClearErrors
  ${GetOptions} $R0 "/TYPE=" $R1
  ${IfNot} ${Errors}
    ${If} $R1 == "station"
      SetCurInstType 0
    ${ElseIf} $R1 == "instructor"
      SetCurInstType 1
    ${ElseIf} $R1 == "full"
      SetCurInstType 2
    ${EndIf}
  ${EndIf}
FunctionEnd

Function OpenGuide
  Exec '"$WINDIR\notepad.exe" "$INSTDIR\docs\WINDOWS_INSTALL.md"'
FunctionEnd

Function un.onInit
  SetShellVarContext all
FunctionEnd

Function RunDeviceCheck
  ${If} ${FileExists} "$INSTDIR\ids_viewer.exe"
    SetOutPath "$INSTDIR"
    Exec '"$SYSDIR\cmd.exe" /K ids_viewer.exe --list-devices'
  ${EndIf}
FunctionEnd

; ---------------------------------------------------------------------------------------------
Section "Uninstall"
  SetRegView 64
  nsExec::ExecToLog 'netsh advfirewall firewall delete rule name="IDS Driver Station"'
  Pop $0
  nsExec::ExecToLog 'netsh advfirewall firewall delete rule name="IDS Network Station"'
  Pop $0
  nsExec::ExecToLog 'netsh advfirewall firewall delete rule name="IDS Instructor Station"'
  Pop $0
  nsExec::ExecToLog 'netsh advfirewall firewall delete rule name="IDS Records Server"'
  Pop $0

  Delete "$INSTDIR\ids_viewer.exe"
  Delete "$INSTDIR\ids_headless.exe"
  Delete "$INSTDIR\ids_instructor.exe"
  Delete "$INSTDIR\ids_scenario.exe"
  Delete "$INSTDIR\ids_records.exe"
  Delete "$INSTDIR\ids_records_server.exe"
  Delete "$INSTDIR\ids_instructor_start.cmd"
  Delete "$INSTDIR\ids_shared.cmd"
  Delete "$INSTDIR\ids_roadstudio.exe"
  Delete "$INSTDIR\ids_roadimport.exe"
  Delete "$INSTDIR\ids_update.exe"
  Delete "$INSTDIR\ids_licence.exe"
  Delete "$INSTDIR\README.md"
  RMDir /r "$INSTDIR\docs"
  RMDir /r "$INSTDIR\tools"

  ; data\ can hold maps, lessons and rig calibration made on this PC; records\ and sessions\
  ; hold trainee results. Keep them unless the user explicitly asks (never in silent mode).
  MessageBox MB_YESNO|MB_ICONQUESTION|MB_DEFBUTTON2 "Also delete the simulator data folder (maps, lessons and wheel calibration made on this PC)?$\r$\n$\r$\nTrainee records and session recordings are always kept." /SD IDNO IDNO keepdata
    RMDir /r "$INSTDIR\data"
  keepdata:

  Delete "$INSTDIR\uninstall.exe"
  RMDir "$INSTDIR\records"
  RMDir "$INSTDIR\sessions"
  RMDir "$INSTDIR"

  RMDir /r "${SMDIR}"
  Delete "$DESKTOP\IDS Driver Station.lnk"
  Delete "$DESKTOP\IDS Instructor Station.lnk"
  DeleteRegKey HKLM "${UNINSTKEY}"
SectionEnd
