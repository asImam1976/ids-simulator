# IDS instructor station and trainee records

`ids_instructor` is the instructor's screen. It controls one or more driver stations over the network, shows what the trainee is doing, replays sessions for debriefing and keeps the trainee records. It covers the specification's §3 requirement to "provide instructor control of scenarios and events, synchronised replay, and export of performance records", and to keep trainee records, scoring rules and reports in the IDS application rather than in the simulation engine.

Instructors log in with their own accounts (§7). Chief instructors sign sessions and training levels off against the syllabus, which sets the lesson order, the pass criteria and the progression from level to level (§8). Several instructor PCs can share one set of records through the records server (§9). The **REPORTS** tab shows each trainee's progress over time and gives chief instructors course reports as PDF and CSV (§11).

![Instructor station, live view](images/instructor_live.png)

## 1. Starting it

The instructor station talks to a driver station on UDP port 9100. Both `ids_viewer` (the 3D station) and `ids_headless --serve` (no graphics) accept it.

```bash
# driver station (3D, wheel and pedals)
ids_viewer --lesson data/lessons/basic_moveoff_stop.json --devices data/devices/example_mixed_brand.json

# instructor station on the same PC (asks for a log-in)
ids_instructor

# instructor station on another PC, two driver stations
ids_instructor --station 192.168.1.21 --station 192.168.1.22 --records D:/IDS/records

# instructor station using the shared records server on 192.168.1.5 (§9)
ids_instructor --station 192.168.1.21 --records ids://192.168.1.5:9300

# a station without graphics (testing, classroom demos), driven by the reference driver
ids_headless --lesson data/lessons/basic_moveoff_stop.json --auto --serve
```

| Option | Default | Meaning |
|---|---|---|
| `--station HOST[:PORT]` | `127.0.0.1:9100` | a driver station; repeat for several stations (tabs along the top) |
| `--records DIR` | `records` | the trainee records folder (back it up; see §5), or `ids://HOST[:PORT]` for a shared records server (§9) |
| `--data DIR` | `data` | lessons, maps and vehicles, used to draw maps and to re-simulate replays |
| `--telemetry-port N` | `9200` | where this PC receives live telemetry (station 2 uses N+10, and so on) |
| `--user NAME` | | fills in the user name on the log-in screen |
| `--replay FILE` | | open a replay recording straight away; a saved session id opens that session for debrief (§12) |
| `--view V` | `live` | start on `live`, `class` (class dashboard, §13), `replay`, `trainees`, `reports` or `accounts` |
| `--select ID` | | select a trainee (on the TRAINEES tab and for the trainee dashboard) |
| `--course NAME` | | open the course report for this course on the REPORTS tab (`--view reports`) |

The saved sessions carry the logged-in instructor's name and user name. For unattended demonstrations and screenshots only, `--user NAME` together with the environment variable `IDS_PASSWORD` logs in without the log-in screen. Do not use that on a working instructor PC.

Allow UDP 9100 inbound on driver PCs and UDP 9200–9250 inbound on the instructor PC in Windows Firewall. The instructor station asks each driver station to send it telemetry (`subscribe`), so you do not need to set `--telemetry` on the station for the instructor. That option stays free for the motion platform.

The coloured dot on each station tab shows its state: green means commands and telemetry are flowing, amber means commands work but no telemetry is arriving (usually a firewall), and red means the station is not answering.

**Building your own scenarios.** The Scenario Editor (`ids_scenario`, Start menu **IDS Scenario Editor**) lets you place obstacles, mud and water, hazards, vehicle faults, traffic, weather and triggers on any map and save the result as a lesson that appears in the lesson list here. See [SCENARIOS.md](SCENARIOS.md).

## 2. Live view

**Session.** Choose the trainee from the list (it is sent to the station and written into the recording), pick a lesson and press **Load lesson**. **Restart** starts the same lesson again. The station loads only lessons from its own `data/lessons` folder.

Each lesson in the list is marked with its syllabus state for the trainee at the station: `[open]`, `[1/2]` (approved passes so far), `[sign-off]` (passed, waiting for a chief instructor), `[done]`, `[locked]` (a prerequisite or the level is not complete) and `[practice]` (not in the syllabus, so it can always be loaded). An instructor cannot load a locked lesson. A chief instructor can: type the reason and press **Override + load**, and the override is stored on the trainee's record and in the audit log.

**Control.** **Pause** freezes the simulation clock and **E-STOP** pauses with the emergency flag set, so motion platforms wash out to neutral. Press Resume or Clear E-stop to continue. The shortcuts are F3 and F12.

**Fault injection.** Engine stall, steering assist loss, ABS failure, oil pressure and overheat warnings, a puncture on any wheel (0 front left, 1 front right, 2 rear left, 3 rear right, and so on along the axles), and brake fade as a percentage loss; also a tyre **Blowout** on the same wheel number, **Engine failure** (will not restart; power steering and brake servo go), **Brake failure**, **Stuck throttle 50%** and **Limp mode 40%** ([FAULTS.md](FAULTS.md)). Active faults are shown in amber. **Clear all faults** repairs the vehicle.

**Recovery.** In towing and winching lessons a RECOVERY panel shows the winch and tow state and has buttons for the crew's actions: attach the winch to the nearest anchor (or through a snatch block), winch in, stop, winch out, detach, and attach or detach the tow ([RECOVERY.md](RECOVERY.md)).

**Four-wheel drive.** On a vehicle with a 4x4 selector, a FOUR-WHEEL DRIVE panel shows the mode the trainee has engaged (2H, 4H, 4L or H4, H4L, L4L), whether the selector is waiting to engage, and the rear differential lock. Its buttons set the mode or the lock ([FOURWD.md](FOURWD.md)).

**Conditions.** Wet surface on or off, and the payload in kg. On a map with traffic signals, **Normal / Failed / Flashing** sets every signal to normal operation, dark (failed) or flashing amber for signal-failure drills; the map shows each signal head in its current colour ([SIGNALS.md](SIGNALS.md)).

**Weather and light** (right-hand column). Time of day (Day, Dawn, Dusk, Night or any time), clear, rain, storm, harmattan haze and fog with a chosen visibility, and a wet or dry road, applied at once and recorded for replay. See [WEATHER.md](WEATHER.md).

**Assessment.** Add a penalty with points and a reason, or record a critical error, which fails the lesson. Notes are timestamped in the event log and kept in the record. Every one of these is recorded for replay at the exact 10 ms tick it took effect.

**Records.** When a lesson finishes, the session is saved automatically, with its report, its full replay and any remarks you typed. Untick **Auto-save** to save by hand, or press **Save to records** to save an unfinished attempt. **Replay this run now** downloads the run so far and opens it in the replay view, which is useful for an immediate debrief at the station.

The centre map shows the lesson area from above: lanes, surfaces, the hill, cones, stop lines, parking bays, the finish zone, scripted fault areas (purple) and the vehicle with its track. Use the mouse wheel to zoom and drag to pan. **Follow** re-centres on the vehicle. Below the map are the speed (with throttle and brake) and score traces for the last two minutes. On the right are live readouts and the station's event log.

## 3. Replay and after-action review

![Replay view](images/instructor_replay.png)

Open a saved session, replay the station's current run, or drop any `*_replay.json` file (for example from a station's `sessions/` folder) onto the window. The replay is **re-simulated** from the recorded inputs and instructor commands rather than played back from stored positions. This gives three benefits:

* You can scrub the timeline as soon as the first seconds are re-simulated.
* Faults appear as numbered marks on the timeline and the map, with the instructor's notes. Click one to jump to two seconds before it. See §12 for the debrief tools (next / previous fault, stop at each fault, typed and voice notes, PDF handout).
* When re-simulation finishes, the station's recorded final state hash is compared with the replayed one. **VERIFIED** means the replay, score and event log are exactly what the station produced (spec §4.5, assessment integrity). **MISMATCH** means the recording was made with a different engine build or different data files, or has been altered. The result is stored with the session and printed on the trainee record.

Speeds run from ×0.25 to ×8. Space plays and pauses.

## 4. Trainees

![Trainee records](images/instructor_trainees.png)

Add trainees by service number (letters, digits, `/`, `-` and `_`), with rank, name, unit, course, training level and notes. New trainees start at the first level of the syllabus. Only a chief instructor can enrol someone at a higher level (the levels below are then credited) or change a level by hand; normally the level moves up when a chief instructor signs the current level off. Records are never deleted: untick **Active** to hide someone who has left the course. For the selected trainee, the screen shows:

* **Lesson progress:** attempts, passes, best and latest score per lesson.
* **Session history:** every saved session with its result, replay check and instructor. Select one to see its events, notes and remarks, or open it in the replay view.
* **Syllabus progress** (§8): every level and lesson with its state, the approved passes against the passes needed, and the best score. Hover over a lesson to see why it is locked or what is missing. A chief instructor gets a comment box, a **Sign off level** button when every lesson of a level is complete, and an **Allow** button (on hover) to override a locked lesson.
![Syllabus progress and sign-off](images/instructor_signoff.png)

* **Sign-off:** a chief instructor selects a session and presses **Approve** or **Reject** (rejecting needs a reason in the comment box). A session cannot be signed off by the instructor who ran it, and a sign-off is final: the session can no longer be edited, except for the replay check. The trainee list shows `[N to sign]` against trainees with passed sessions awaiting sign-off.
* **Export:** a PDF record (with signature lines for instructor, trainee and chief instructor, the syllabus progress and every sign-off), a printable HTML record, a sessions CSV and an events CSV (every scoring event and note). **Export all sessions** writes one CSV for every trainee, ready for a spreadsheet. Exports go to `records/exports/`.

Every report carries the line "Simulator assessment record. Final qualification requires actual-vehicle assessment under applicable Nigerian Army rules." This follows spec §1.

## 5. The records folder

```
records/
  trainees.json                 trainee profiles, level sign-offs and prerequisite overrides
  users.json                    instructor accounts (roles and salted password keys, never passwords)
  audit.jsonl                   one line per log-in, session saved, sign-off, override and account change
  sessions/<session id>.json    one per assessed session: report, events, metrics, notes, remarks, instructor, station
  replays/<session id>.json     the replay recording for that session
  tests/<attempt id>.json       one per driving test attempt: parts driven, examiner, frozen result (docs/DRIVING_TEST.md)
  debrief/<session id>/<n>.wav  voice notes recorded during a debrief (§12); the notes themselves are in the session file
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

Once accounts exist, every command that changes the records needs `--user NAME`; the password is asked for without echo (or read from standard input with `--password-stdin`, for scripts). Commands that only read (`list`, `history`, `syllabus`, exports) do not. `--db ids://HOST:9300` works with the records server in the same way as a folder.

## 6. Protocol additions

The instructor station uses the existing UDP command set (docs/INTERFACES.md §1) plus these commands, which never change the running simulation: `info`, `lessons`, `load <lesson id>`, `trainee <service no> [name]`, `exam <text>` (driving test conditions, docs/DRIVING_TEST.md), `log <from>`, `fetch_recording <offset>`, and `subscribe` / `unsubscribe <port>`. A recording is downloaded in 8 KB chunks over the same UDP port, with retries, so no shared folder is needed between PCs. They are documented in INTERFACES.md §1.1.

## 7. Log-ins and roles

Every instructor has an account. The station opens on a log-in screen, and the name of the person logged in is written into every session they save, every sign-off and the audit log. **Sign out** (top right) returns to the log-in screen, so instructors can hand over a station during a shift.

| Role | May |
|---|---|
| Instructor | run lessons, faults, penalties and notes; save sessions and remarks (their own sessions); add trainees and edit profiles; export records |
| Chief instructor | everything an instructor may, plus: approve or reject sessions (never their own), sign levels off and so move trainees up, override a prerequisite, change a trainee's level, edit any unsigned session, read the audit log, course reports (§11) |
| Administrator | everything a chief instructor may, plus: add accounts, change roles, disable accounts and reset passwords |

**First start.** When the records folder has no accounts, the station asks for the first administrator account. The administrator then adds the other accounts on the **ACCOUNTS** tab (or with `ids_records add-user`). Until that first account exists, the records are open to anyone, as they were before accounts existed. Existing records folders keep all their trainees and sessions.

```bash
ids_records add-user admin --role admin --name "Records admin"                      # first account: no --user needed
ids_records --user admin add-user musa --role chief_instructor --rank WO1 --name "Musa Danladi"
ids_records --user admin add-user okafor --role instructor --rank Sgt --name Okafor
ids_records users
ids_records --user admin set-user okafor --disable           # stops a log-in; the account and its history stay
ids_records --user admin passwd okafor                       # administrator password reset
ids_records --user okafor passwd                             # change your own password (asks for the current one)
ids_records --user musa audit 50
```

![Accounts and audit log](images/instructor_accounts.png)

**ACCOUNTS tab.** Everyone can change their own password there. Administrators also see the account list with a form to add accounts, change name, rank and role, disable an account and reset a password. Chief instructors and administrators see the audit log.

**Passwords.** A password needs at least 8 characters. Only a salted PBKDF2-HMAC-SHA-256 key (40,000 rounds) is stored in `users.json`. Five wrong passwords in a row lock the account for five minutes. At least one active administrator must always remain. Accounts are never deleted: disable them instead, so the names in old records stay meaningful.

## 8. Syllabus: prerequisites, pass criteria and progression

The syllabus says which lessons make up each training level, the order they may be taken in, what counts as a pass and when a trainee moves up. It is a JSON file in `data/syllabus/` that the school can edit without rebuilding anything. `data/syllabus/nasst_driver.json` covers the lessons that ship with IDS. Its pass rules were confirmed on 11 December 2026: every basic lesson needs 2 approved passes in a row, every intermediate lesson a score of at least 75 (70 for the route drive with traffic), no critical errors in any qualifying pass, and chief instructor sign-off of each qualifying pass and of each level. Edit the file when lessons are added or the rules change.

```json
{
  "id": "nasst_driver",
  "title": "NASST driver training",
  "default": true,
  "pass_criteria": { "min_score": -1, "passes_required": 1, "consecutive": false,
                     "max_critical_errors": 0, "require_signoff": true, "require_verified_replay": false },
  "levels": [
    { "id": "basic", "title": "Basic", "require_signoff": true,
      "pass_criteria": { "passes_required": 2, "consecutive": true },
      "lessons": [
        { "lesson": "basic_moveoff_stop" },
        { "lesson": "basic_hill_start",   "requires": ["basic_moveoff_stop"] },
        { "lesson": "basic_reverse_park", "requires": ["basic_moveoff_stop"] }
      ] },
    { "id": "intermediate", "title": "Intermediate", "pass_criteria": { "min_score": 75 },
      "lessons": [ { "lesson": "route_kaduna_unguwar_sarki" },
                   { "lesson": "route_kaduna_waziri_pategi", "optional": true } ] }
  ]
}
```

**Pass criteria** can be set for the whole syllabus, for a level, or for one lesson (the most specific wins):

| Key | Meaning |
|---|---|
| `min_score` | the score a pass needs; `-1` uses the lesson's own pass mark |
| `passes_required` | how many qualifying passes complete the lesson |
| `consecutive` | the passes must be the latest attempts in a row; a fail starts the count again |
| `max_critical_errors` | critical errors allowed in a qualifying pass (normally 0) |
| `require_signoff` | each qualifying pass counts only once a chief instructor approves it |
| `require_verified_replay` | the stored replay must have been re-simulated and matched (VERIFIED) |

A session qualifies when it finished, passed, met `min_score` and `max_critical_errors`, and was not rejected. A rejected session never counts.

**Prerequisites.** `requires` lists lessons that must be complete first (from any level). A lesson in a level that is not unlocked is locked too. Lessons marked `optional` do not hold up the level.

**Progression.** The first level is open. When every non-optional lesson of a level is complete, a chief instructor signs the level off (button on the trainee's syllabus panel, or `ids_records signoff-level NA/12345 basic`). That records who signed and when, and moves the trainee's level up to the next one, which unlocks it. A trainee enrolled at a higher level has the levels below credited.

```bash
ids_records syllabus NA/12345                                             # lesson states and level status
ids_records --user musa queue                                             # passed sessions awaiting sign-off
ids_records --user musa signoff 20261211_101418_NA-12345_basic_moveoff_stop approve --comment "Clean stop"
ids_records --user musa signoff-level NA/12345 basic --comment "Ready for intermediate"
ids_records --user musa override NA/12345 route_kaduna_ali_akilu --reason "Experienced HGV driver, remedial session"
```

With several files in `data/syllabus/`, the one with `"default": true` applies to every trainee unless their record names another (`"syllabus": "<id>"` in `trainees.json`). The syllabus is read when a program starts; restart the instructor stations and the records server after editing it. A syllabus that names a missing lesson or an unknown prerequisite is reported at start-up and not used.

## 9. Shared records server

When there is more than one instructor PC, run `ids_records_server` on one PC (the records PC) and point every instructor station at it. They then see the same trainees, sessions, sign-offs and accounts, and changes made on one station appear on the others within a few seconds.

```bash
# on the records PC: create the first administrator, then start the server
ids_records --db records add-user admin --role admin --name "Records admin"
ids_records_server --records records --data data --port 9300

# on each instructor PC
ids_instructor --station 192.168.1.21 --records ids://192.168.1.5:9300
ids_records --db ids://192.168.1.5:9300 --user musa queue
```

On Windows and Ubuntu, add a line `ids://192.168.1.5:9300` to `stations.txt` and the **IDS Instructor Station** shortcut uses the server. Allow inbound TCP 9300 on the records PC (the installer's firewall option adds a rule for `ids_records_server.exe`; on Ubuntu, `sudo ufw allow "IDS Simulator"` opens it too).

* The server keeps the ordinary records folder (§5), so backups, `ids_records verify` and exports work on it as before. Stop the server before editing the folder by hand.
* The server, not the instructor station, checks every change against the logged-in user's role, so a modified station cannot sign sessions off or add accounts.
* Session replays stay on the server and are downloaded when you open one.
* If the server cannot be reached, the status bar says **SERVER NOT REACHABLE** and changes are refused until it is back. The station reconnects and logs back in by itself.
* The first administrator must be created on the records PC with `ids_records add-user`; the server will not create it over the network.

**Protocol** (`ids-records-1`, for integrators): TCP, each message a 4-byte big-endian length followed by a JSON object with an `op` field; each reply has `ok` and, on failure, `error`. Requests: `hello` (returns a random nonce), `salt`, `login` (proof = HMAC-SHA-256 of the nonce with the PBKDF2 key), `logout`, `sync` (`since` revision; returns changed trainees and sessions and the account list), `recording`, `save_trainee`, `add_session`, `update_session`, `signoff_session`, `signoff_level`, `override_lesson`, `add_user`, `update_user`, `set_password` (new key, plus proof of the current password for your own), `audit`.

## 10. Security notes

* Passwords never leave the instructor PC: the log-in is a challenge and response, and a new password travels as a salted key. The records traffic itself is **not encrypted**, so keep the records server on the closed training network, not on the internet.
* Anyone who can write the records folder directly can change it. On the records PC, limit the folder to the account that runs the server and to administrators. On Ubuntu the shared workspace `/var/lib/ids-simulator` is writable by every local user, so run the records server from a folder of its own (for example `--records /srv/ids-records`) on a PC where trainees do not log in.
* Every log-in (including failed ones), saved session, sign-off, override, level change and account change is appended to `audit.jsonl` with the user and the time.

## 11. Dashboards and course reports

The **REPORTS** tab and the `ids_records` commands below turn the saved sessions into progress dashboards and course reports. Nothing new is stored: every figure is worked out from the session history when you open it, so a report always matches the records. It works the same with a local records folder and with the shared records server.

### Trainee dashboard

![Trainee dashboard](images/reports_dashboard.png)

Pick **Trainee** at the top left and choose a trainee. The dashboard shows:

* **Figures:** sessions, share passed, average score, average of the last 5, the trend and how much of the syllabus is complete.
* **Score per session:** every session in the order it was driven, green for a pass and red for a fail, with the pass mark as a dashed line. Point at the chart to read a session's date and score.
* **Most common faults:** every scoring event that cost points or was critical, counted by rule (stall, lane position, speed and so on).
* **Needs attention:** the reasons this trainee may need help (see the flags below).
* **Syllabus:** required lessons complete, the current level and lessons waiting for a chief instructor's sign-off.

**Progress report (PDF)** writes a one-page progress report with the score chart, the faults and the lesson table, ready to print and sign. **Open trainee record** goes to the full record on the TRAINEES tab. Any logged-in instructor may open any trainee's dashboard.

**Trend** is the least-squares slope of the score over the last 10 sessions, in points per session: +1 or more is *improving*, -1 or less is *declining*, anything between is *steady*. It needs at least 3 sessions.

**Flags.** A trainee is flagged when any of these is true:

| Flag | When |
|---|---|
| N fails in a row | the latest 3 or more sessions were all fails |
| critical error in the last 3 sessions | any of the latest 3 sessions had a critical error |
| pass rate N% | at least 4 sessions and fewer than half passed |
| scores declining | the trend is -1 point per session or worse |
| N attempts at LESSON without a pass | 5 or more tries at one lesson and no pass yet |
| no session for N days | an active trainee has not driven for 14 days or more (counted to the end of the report period, or today) |
| no sessions yet | an active trainee has no session in the period |

These thresholds are starting points chosen for this release, not Nigerian Army policy. Tell us the figures the school uses and they will be changed.

### Course report

![Course report](images/reports_course.png)

Pick **Course** at the top left (chief instructors and administrators only) and choose a course, or **All courses**. Courses come from the *Course* field of each trainee's profile; spelling in capitals or small letters does not matter. The report shows the course figures, the weekly average score, weekly share passed and weekly faults per session (weeks start on Monday), the most common faults across the course and a table of every trainee with their trend, syllabus progress, top fault and flags. Click a trainee's row to open their dashboard.

**From** and **To** limit the report to sessions in that period (YYYY-MM-DD, both days included; **Last 7 days**, **Last 30 days** and **All** fill them in). **Include inactive trainees** adds trainees marked inactive. Syllabus progress is always shown as it stands today, because sign-offs do not depend on the period.

**Course PDF** writes the course report: the figures, the three weekly charts, the most common faults, the trainee table, the trainees needing attention with their reasons, a lesson table (tries, share passed, average score, how many trainees have passed, first-time passes and average tries to the first pass), the faults in detail, an instructor table (sessions run, trainees, share passed, average score, sessions approved by a chief instructor) and signature lines. **CSV tables** writes five files for Excel: `_trainees.csv`, `_lessons.csv`, `_faults.csv`, `_weekly.csv` (with a column for each of the five most common faults) and `_instructors.csv`. Exports go to the `exports` folder shown under the buttons.

### From the command line

```bash
ids_records dashboard NA/12345                                   # progress summary in the terminal
ids_records dashboard NA/12345 --from 2026-11-01 --pdf bello_progress.pdf
ids_records courses                                              # course names with trainee counts
ids_records --user musa course-report --course "Basic driver 1/26" --from 2026-11-01 --to 2026-12-11 \
            --pdf course.pdf --csv course                         # writes course_trainees.csv and the other four
ids_records --user musa course-report --level basic --unit "NASST Ojo"     # other filters; --inactive adds inactive trainees
```

`course-report` needs a chief instructor or administrator log-in (`--user`). With a shared records server, add `--db ids://HOST:9300` as usual.

**Limits.** Course reports are refused to instructor accounts on the station and in `ids_records`, but an instructor station that is connected to the records already holds every session, so this is a matter of keeping the screens tidy, not of secrecy. The fault labels are made from the rule names in the lesson files (`lane_position` becomes *Lane position*).

## 12. Session debrief

![Debrief in the replay view](images/instructor_debrief.png)

Open a saved session on the REPLAY tab (or start the station with `--replay SESSION_ID`) and go through it with the trainee:

* **Numbered faults.** Every penalty and critical error is numbered in time order (#1, #2 ...) and shown with that number on the map, as an orange (red if critical) mark on the timeline and in the **DEBRIEF** list. Notes typed during the run and debrief notes are listed and drawn in purple (N1, N2 ...). Zero-point advisories are shown faintly and not numbered.
* **Next fault / Prev fault** (keys **N** and **P**) jump to two seconds before the next or previous fault. Tick **Stop at faults** and press Play: the replay pauses at each fault, so you can talk it through and press Play again.
* **FAULTS BY RULE** (left) groups the faults: critical errors first, then the rules that cost most points.
* **Typed notes.** Type in the box and press **Add at m:ss** to pin the note to the playhead time.
* **Voice notes.** Press **Record voice**, speak, then press **Stop + save**. The note is pinned to the time where recording started and any text in the box is saved with it. A level meter shows the microphone is picking you up. Recordings are 16 kHz mono WAV, two minutes at most. Select a `[voice]` note in the list and press **Play voice** to hear it through the speakers. The station uses the default Windows microphone; if there is none, it says so and nothing is recorded.
* **Delete note** removes a debrief note. Only its author or a chief instructor can remove it. Notes typed during the run belong to the assessed session and cannot be removed here.
* **Export debrief PDF** writes a handout to the exports folder: the driven route with the numbered faults and notes, a speed trace with the faults marked, the debrief points, faults by rule, the instructor's remarks and signature lines for the trainee and instructor.

![Debrief PDF](images/debrief_pdf.png)

Debrief notes never change the score, the replay or its integrity check, so they can be added after a chief instructor has signed the session off. Each one is recorded in the audit log, travels to the other instructor stations through the shared records server, and appears in the debrief PDF.

A run that has not been saved (**Replay the station's current run**) shows the numbered faults and can be exported, but notes need a saved session.

From the command line:

```bash
ids_records debrief 20261211_091402_NA-23-4471_route_kaduna_ali_akilu                   # numbered faults and notes
ids_records debrief 20261211_091402_NA-23-4471_route_kaduna_ali_akilu --pdf debrief.pdf # handout (re-simulates for the route)
ids_records --user okafor debrief-note SESSION_ID 33.5 "Mirror, signal, mirror, move" [--wav note.wav]
ids_records --user okafor debrief-remove SESSION_ID n2
```

## 13. Class dashboard

![Class dashboard](images/instructor_class.png)

The **CLASS** tab shows every driver station on one screen, so one instructor can watch a whole class. Each tile shows the trainee, lesson and vehicle, the live score against the pass mark, speed, gear and lesson time, the latest scoring event or instructor action, and a small map that follows the vehicle (wheel to zoom, drag to pan). The state in the tile header is **DRIVING**, **PAUSED**, **E-STOP**, **FINISHED - PASS / FAIL**, **NO LESSON**, **WAITING** (no telemetry yet) or **STATION LOST**.

A tile gets a flashing red border when the station needs attention: a critical error in the last 12 seconds, an emergency stop, an input fault (wheel or pedals disconnected) or a station that stopped answering. The summary line counts the stations online, driving, paused and finished, and gives the class average score.

* **Pause** / **Resume** and **E-STOP** on each tile act on that station.
* **Pause all**, **Resume all** and **E-STOP ALL** (with a confirmation; F12 on this tab asks for it too) act on every station that is answering.
* **Open** switches to that station's LIVE view for lessons, faults, weather and assessment.
* **Auto-save runs** is the same setting as on the LIVE view. Finished runs are now saved from every station whichever tab is showing, not only from the station on screen.

The grid picks the layout that gives the largest tiles, so 2 stations sit side by side, 4 make a 2 × 2 grid and 9 a 3 × 3. Start the station with `--view class` to open on this tab.

