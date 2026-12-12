# Four-wheel drive: the 2H / 4H / 4L selector

Pick-ups and light armoured vehicles with a two-speed transfer case now have a working 4x4
selector. The trainee chooses the drive for the ground, and the simulator scores how it is used.

## 1. What is modelled

| Kind | Vehicles | Positions | What each does |
|------|----------|-----------|----------------|
| Part-time | Toyota Hilux, DICON Vanquisher (Land Cruiser 79 base), Streit Spartan and Proforce Viper (Ford F-550 base) | **2H**, **4H**, **4L** | 2H drives the rear wheels only. 4H also drives the front axle, locked to the rear (no centre differential). 4L does the same through the low-range gears. |
| Full-time | Toyota Prado | **H4**, **H4L**, **L4L** | H4 drives all four wheels through an open centre differential. H4L locks the centre. L4L is low range with the centre locked. |

* **Low range** multiplies every gear by the transfer case's low ratio, giving about 2.5 times the
  pull at the wheels and lower speeds in each gear.
* **Locked centre** (part-time 4H/4L, full-time H4L/L4L): the front and rear axles turn together.
  On sand and mud that stops one axle spinning while the other stalls. On a grippy road the two
  axles fight each other in turns (driveline wind-up), which scrubs the tyres and is scored.
* **Rear differential lock**, where fitted: the two rear wheels turn together. On Toyota part-time
  systems it works only in 4L.
* Within an axle the wheels still turn at their own speeds (open differentials). Other vehicles
  (MRAPs, 8x8s, trucks) are unchanged: their driven axles are always driven.

### Shift rules

| Change | Allowed when |
|--------|--------------|
| 2H ↔ 4H, H4 ↔ H4L | below `high_shift_max_kph` (100 km/h on the Hilux, 80 km/h on the Vanquisher) |
| any high ↔ low range change | stopped (below 2 km/h) with the clutch pressed or the gearbox in neutral (automatics: selector in N or P) |
| rear diff lock | below 8 km/h, and only in 4L where `diff_lock_low_only` is set |

If the trainee moves the selector when it is not allowed, the transfer case stays where it was and
the HUD mode text blinks yellow. The change completes as soon as the conditions are met, for
example once the vehicle stops and the clutch goes down.

## 2. Controls

| Control | Keyboard | Wheel / button box (calibration file `buttons`) |
|---------|----------|-------------------------------------------------|
| Selector one step towards 4L | `[` | `transfer_down` (press to step) |
| Selector one step towards 2H | `]` | `transfer_up` (press to step) |
| Selector as a lever or rotary switch | | `transfer_2h`, `transfer_4h`, `transfer_4l` (held positions) |
| Rear differential lock | `=` (toggle) | `diff_lock` (held switch) or `diff_lock_toggle` (press) |

The HUD shows the engaged mode above the rev counter: grey for 2H, green for 4H, H4 or H4L, orange
for low range, and a DIFF LOCK lamp on vehicles that have one. The text is in all four screen
languages (Hausa, Yoruba and Igbo are drafts awaiting native review, as before).

**Instructor station.** A FOUR-WHEEL DRIVE panel on the live view shows the engaged mode, whether
the selector is waiting to engage, and the rear lock. Its buttons set the mode or the lock directly.
Station commands: `transfer 4H` (or `2H`, `4L`, `H4`, `H4L`, `L4L`) and `difflock on|off`. `info`
replies carry a `four_wd` object.

**Recordings and shared sessions.** The selector and lock switch are recorded with the other inputs
and sent between stations. Older recordings and stations behave as before (no selector).

## 3. Lessons

```json
"four_wd": { "start": "4H",
             "wind_up":         { "penalty": 3, "grace_s": 20 },
             "diff_lock":       { "penalty": 3, "grace_s": 5 },
             "refused":         { "penalty": 2 },
             "soft_ground_2wd": { "penalty": 3, "grace_s": 10 } }
```

Every key is optional. Without the block, the vehicle starts in its own `start` mode (2H or H4) and
the default scoring below applies to any vehicle with a selector.

| Rule | Scored when | Default |
|------|-------------|---------|
| `four_wd_wind_up` | front and rear locked together (4H, 4L, H4L, L4L) for `grace_s` while moving on a dry sealed road | 3 points after 20 s |
| `four_wd_diff_lock` | rear diff lock engaged for `grace_s` while moving on a sealed road | 3 points after 5 s |
| `four_wd_selector` | the selector was forced (into low range while moving, or with the clutch up) | 2 points |
| `four_wd_soft_ground` | driving on sand or mud in 2H for `grace_s` (part-time vehicles) | off (0 points); on in the Gubio sand lesson |

All penalties and grace times are PLACEHOLDER training values for the school to set. The advice
behind them comes from the makers' handbooks: don't use 4H on dry hard roads, stop and press the
clutch for 4L, and use the diff lock only to get through, not on hard surfaces.

**Reference driver.** A leg in a lesson's `autodriver` list can say `"transfer": "4H"` (or any
mode), and it is engaged while stopped before moving off. Without that, on a part-time 4x4 the
reference driver selects 4H on reaching sand or mud and goes back to 2H after 5 s on tar. If it bogs
down in 4H, it stops, selects 4L with the clutch down and moves off again.

## 4. Data (vehicle file `transfer_case` block)

```json
"transfer_case": { "type": "part_time", "low_ratio": 2.566, "high_shift_max_kph": 100,
                   "rear_diff_lock": false, "diff_lock_low_only": true, "start": "2H", "status": "..." }
```

The front axle of a part-time vehicle carries `"driven": true, "selectable": true`.

| Vehicle | Low ratio | Source and status |
|---------|-----------|-------------------|
| Toyota Hilux | 2.566 | ENGINEERING ESTIMATE. This is Toyota's published low ratio for its current VF4BM transfer case (Prado / Lexus GX). For the 2015-on Hilux, 4x4 Australia says only that its low range is lower than the previous model's. The 100 km/h shift-on-the-fly figure is from GoAuto's Hilux review. No rear lock on this Low Grade: 4x4 Australia lists it as standard on SR/SR5 but not on Workmate. |
| Toyota Prado | 2.566 | PROVISIONAL. Toyota VF4BM technical overview: Torsen centre differential, lockable. Rear lock only on some grades (off here). |
| DICON Vanquisher | 2.488 | ENGINEERING ESTIMATE. Land Cruiser 79 HF1A original ratio (Marks 4WD). Rear lock assumed fitted, 4L only. |
| Streit Spartan, Proforce Viper | 2.64 | ENGINEERING ESTIMATE. Ratio reported for recent Ford Super Duty transfer cases (BorgWarner 44-06/44-16) on owner forums and a parts table; older NP271/273 units are 2.71 to 2.72. No locking rear differential. |

Check each vehicle's transfer case code (and whether it has a diff lock switch) on the fleet
vehicles, and replace these figures.

The coupling of locked shafts is rigid (a PLACEHOLDER capacity well above tyre torque).
Free-wheeling front hubs, the Prado's option of low range with the centre open, traction control
and ABS changes in 4L are not modelled.

## 5. How it was tested

`ids_fourwd_tests` (40 checks):

* transfer-case data for the five vehicles;
* which wheels are driven in each mode, and the low ratio in the driveline;
* the shift rules: 2H to 4H at 30 km/h works, 4L is refused while moving and engages once stopped
  with the clutch down, and the rear lock waits for 4L and drops out with it;
* on loose sand, 4H goes further than 2H in 15 s with less wheelspin;
* on a 12 % mud slope, 2H gets 0.2 m up and 4L reaches the top. In 4H the petrol engine stalls in
  first gear, which is why low range is needed. At 20 % the PROVISIONAL mud grip (0.35) is below
  the grade plus mud rolling resistance, so no wheeled vehicle climbs it.
* in a tight turn on tarmac, 4H loads the tyres far more than 2H (wind-up);
* the scoring of 4H on a sealed yard and of a forced lever, the instructor command and `info`;
* the recording and network round trips;
* the reference driver choosing 4H for sand and 2H back on tar.

Reference driver on the Gubio dry-season sand lesson (1.1 km of sand streets): 513 s in 2H, 295 s
in 4H and 204 s in 4L, all completed. The lesson now has the reference driver in 4H and scores
driving the sand in 2H (3 points per sand stretch). The Yenagoa and Maiduguri flood lessons still
pass, and the Yenagoa run uses 4H for 29 s in the mud.
