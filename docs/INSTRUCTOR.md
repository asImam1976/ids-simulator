# IDS instructor station and trainee records

`ids_instructor` is the instructor's screen. It controls one or more driver stations over the network, shows what the trainee is doing, replays sessions for debriefing and keeps the trainee records. It covers the specification's §3 requirement to "provide instructor control of scenarios and events, synchronised replay, and export of performance records", and to keep trainee records, scoring rules and reports in the IDS application rather than in the simulation engine.

![Instructor station, live view](images/instructor_live.png)

## 1. Starting it

The instructor station talks to a driver station on UDP port 9100. Both `ids_viewer` (the 3D station) and `ids_headless --serve` (no graphics) accept it.

```bash
# driver station (3D, wheel and pedals)
ids_viewer --lesson data/lessons/basic_moveoff_stop.json --devices data/devices/example_mixed_brand.json

# instructor station on the same PC
ids_instructor --instructor "Sgt Okafor"

# instructor station on another PC, two driver stations
ids_instructor --station 192.168.1.21 --station 192.168.1.22 --records D:/IDS/records

# a station without graphics (testing, classroom demos), driven by the reference driver
ids_headless --lesson data/lessons/basic_moveoff_stop.json --auto --serve
```

| Option | Default | Meaning |
|---|---|---|
| `--station HOST[:PORT]` | `127.0.0.1:9100` | a driver station; repeat for several stations (tabs along the top) |
| `--records DIR` | `records` | the trainee records folder (back it up; see §5) |
| `--data DIR` | `data` | lessons, maps and vehicles, used to draw maps and to re-simulate replays |
| `--telemetry-port N` | `9200` | where this PC receives live telemetry (station 2 uses N+10, and so on) |
| `--instructor NAME` | | the name written into each saved session |
| `--replay FILE` | | open a replay recording straight away |

Allow UDP 9100 inbound on driver PCs and UDP 9200–9250 inbound on the instructor PC in Windows Firewall. The instructor station asks each driver station to send it telemetry (`subscribe`), so you do not need to set `--telemetry` on the station for the instructor. That option stays free for the motion platform.

The coloured dot on each station tab shows its state: green means commands and telemetry are flowing, amber means commands work but no telemetry is arriving (usually a firewall), and red means the station is not answering.

## 2. Live view

**Session.** Choose the trainee from the list (it is sent to the station and written into the recording), pick a lesson and press **Load lesson**. **Restart** starts the same lesson again. The station loads only lessons from its own `data/lessons` folder.

**Control.** **Pause** freezes the simulation clock and **E-STOP** pauses with the emergency flag set, so motion platforms wash out to neutral. Press Resume or Clear E-stop to continue. The shortcuts are F3 and F12.

**Fault injection.** Engine stall, steering assist loss, ABS failure, oil pressure and overheat warnings, a puncture on any wheel (0 front left, 1 front right, 2 rear left, 3 rear right, and so on along the axles), and brake fade as a percentage loss. Active faults are shown in amber. **Clear all faults** repairs the vehicle.

**Conditions.** Wet surface on or off, and the payload in kg. On a map with traffic signals, **Normal / Failed / Flashing** sets every signal to normal operation, dark (failed) or flashing amber for signal-failure drills; the map shows each signal head in its current colour ([SIGNALS.md](SIGNALS.md)).

**Assessment.** Add a penalty with points and a reason, or record a critical error, which fails the lesson. Notes are timestamped in the event log and kept in the record. Every one of these is recorded for replay at the exact 10 ms tick it took effect.

**Records.** When a lesson finishes, the session is saved automatically, with its report, its full replay and any remarks you typed. Untick **Auto-save** to save by hand, or press **Save to records** to save an unfinished attempt. **Replay this run now** downloads the run so far and opens it in the replay view, which is useful for an immediate debrief at the station.

The centre map shows the lesson area from above: lanes, surfaces, the hill, cones, stop lines, parking bays, the finish zone, scripted fault areas (purple) and the vehicle with its track. Use the mouse wheel to zoom and drag to pan. **Follow** re-centres on the vehicle. Below the map are the speed (with throttle and brake) and score traces for the last two minutes. On the right are live readouts and the station's event log.

## 3. Replay and after-action review

![Replay view](images/instructor_replay.png)

Open a saved session, replay the station's current run, or drop any `*_replay.json` file (for example from a station's `sessions/` folder) onto the window. The replay is **re-simulated** from the recorded inputs and instructor commands rather than played back from stored positions. This gives three benefits:

* You can scrub the timeline as soon as the first seconds are re-simulated.
* Scoring events appear as marks on the timeline and the map. Click one to jump to two seconds before it.
* When re-simulation finishes, the station's recorded final state hash is compared with the replayed one. **VERIFIED** means the replay, score and event log are exactly what the station produced (spec §4.5, assessment integrity). **MISMATCH** means the recording was made with a different engine build or different data files, or has been altered. The result is stored with the session and printed on the trainee record.

Speeds run from ×0.25 to ×8. Space plays and pauses.

## 4. Trainees

![Trainee records](images/instructor_trainees.png)

Add trainees by service number (letters, digits, `/`, `-` and `_`), with rank, name, unit, course, training level and notes. Records are never deleted: untick **Active** to hide someone who has left the course. For the selected trainee, the screen shows:

* **Lesson progress:** attempts, passes, best and latest score per lesson.
* **Session history:** every saved session with its result, replay check and instructor. Select one to see its events, notes and remarks, or open it in the replay view.
* **Export:** a PDF record (with signature lines for instructor, trainee and chief instructor), a printable HTML record, a sessions CSV and an events CSV (every scoring event and note). **Export all sessions** writes one CSV for every trainee, ready for a spreadsheet. Exports go to `records/exports/`.

Every report carries the line "Simulator assessment record. Final qualification requires actual-vehicle assessment under applicable Nigerian Army rules." This follows spec §1.

## 5. The records folder

```
records/
  trainees.json                 trainee profiles
  sessions/<session id>.json    one per assessed session: report, events, metrics, notes, remarks, instructor, station
  replays/<session id>.json     the replay recording for that session
  exports/                      PDF, HTML and CSV exports
```

Everything is plain JSON, written atomically (to a temporary file first, then renamed), so a power cut cannot leave a half-written record. Back up the whole folder. The same folder can be used from the command line:

```bash
ids_records add-trainee NA/12345 --rank Cpl --name "Amina Bello" --unit "NASST Ojo" --course "Basic driver 1/26"
ids_records import sessions/20261210_093012_basic_hill_start_report.json --trainee NA/12345 --instructor "Sgt Okafor"
ids_records history NA/12345
ids_records verify all                   # re-simulate every stored replay and check its hash
ids_records export-pdf NA/12345 record.pdf
ids_records export-csv all_sessions.csv
```

Use `import` for sessions run without the instructor station: each `ids_viewer` session writes `sessions/<time>_<lesson>_report.json` and `_replay.json`.

## 6. Protocol additions

The instructor station uses the existing UDP command set (docs/INTERFACES.md §1) plus these commands, which never change the running simulation: `info`, `lessons`, `load <lesson id>`, `trainee <service no> [name]`, `log <from>`, `fetch_recording <offset>`, and `subscribe` / `unsubscribe <port>`. A recording is downloaded in 8 KB chunks over the same UDP port, with retries, so no shared folder is needed between PCs. They are documented in INTERFACES.md §1.1.
