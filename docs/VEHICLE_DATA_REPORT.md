# Vehicle data update: fleet reference annex (10 Dec 2026)

Source: *IDS Reference Vehicle Data* annex. Updated profiles are in `data/vehicles/`. Validation was run with `ids_headless --validate-vehicle`, and the test suite (`ids_tests`) passes 66 of 66 checks.

## Applied from the annex
| Profile file | Variant | Taken from annex |
|---|---|---|
| toyota_hilux.json | Hilux 2.7 petrol Low Grade Double Cab 4x4, 5MT | 5,325 × 1,815 × 1,815 mm, WB 3,085, kerb/gross 1,900/2,800 kg, 122 kW @ 5,200 / 245 N·m @ 4,000, 205R16C, front discs / rear drums, 6.4 m turning radius |
| toyota_hiace.json | Hiace 2.7 petrol 16-seat bus, manual | 4,840 × 1,880 × 2,105, WB 2,570, 1,895/3,100 kg, 111 kW @ 4,800 / 241 N·m @ 3,800, 195R15C, 5.3 m radius |
| toyota_prado.json | Prado 2.7 TX-L petrol 6AT, full-time 4x4 | 4,925 × 1,940 × 1,984, WB 2,850, 2,320/3,000 kg, 122 kW @ 5,200 / 246 N·m @ 3,900, 245/70 R18, discs all round |
| toyota_coaster.json | Coaster 4.2 diesel Deluxe 30-seat, manual | 6,990 × 2,275 × 2,635, WB 3,935, 3,630/5,670 kg, 96 kW @ 3,800 / 285 N·m @ 2,000–2,700, 215/70 R17.5, 6.5 m radius |
| tata_lpt1618.json (new, provisional) | TATA LPT 1618 4x2 cargo, 4,800 WB | Cummins B180 5.9 L, 132 kW @ 2,500 / 650 N·m @ 1,500, GBS-600 6F+1R, full-air S-cam, 11R22.5, width 2,440, length 8,665, 20.86 m published turning diameter |
| tata_lpt1613.json (alternate) | TATA LPT 1613 King | 697 TCIC, 130 hp @ 2,400 / 490 N·m @ 1,400–1,800, GBS-600, 5.86:1 rear axle, air S-cam with ABS, 10R20 |

The fault-response lesson now uses the LPT 1618, as the annex directs.

## Validation results
| Vehicle | Turning circle sim / ref | Stop 50→0 km/h | 0→50 km/h* | 20 % handbrake hold |
|---|---|---|---|---|
| Hilux | 12.93 m / 12.8 m (+1.0 %) | 12.4 m (0.79 g) | 8.3 s | 0.018 m |
| Hiace | 10.25 m / 10.6 m (−3.3 %) | 12.5 m (0.79 g) | 8.1 s | 0.004 m |
| Prado | 11.66 m / not published | 12.8 m (0.77 g) | 4.7 s | 0.016 m |
| Coaster | 13.48 m / 13.0 m (+3.7 %) | 14.2 m (0.69 g) | 11.3 s | 0.006 m |
| LPT 1618 | 20.70 m / 20.86 m (−0.8 %) | 16.2 m (0.61 g) | 12.0 s | 0.021 m |
| LPT 1613 King | 16.27 m / 16.5 m (old estimate) | 15.0 m | 16.1 s | 0.003 m |

\* Acceleration depends on the reference driver's shift points (about 2,300 rpm), so it is not a vehicle reference value.

## Mismatches and open items
1. **Turning-circle convention.** The annex gives radii for the Toyotas and a diameter for the TATA. The simulator measures the outer front wheel path diameter plus tyre width (about kerb-to-kerb). Toyota references were doubled. Confirm whether each figure is kerb-to-kerb or wall-to-wall before treating ±4 % as a pass.
2. **LPT 1618 steering lock was tuned to match 20.86 m** (36° → 31° road-wheel angle). The published figure may belong to the 5,195 mm wheelbase variant. If it does, the lock should go back up once the fleet wheelbase is confirmed.
3. **Not in the annex, so still estimates:** gear and final-drive ratios (except the 1613 King's 5.86), front and rear axle masses and CG, suspension, brake torque split, driver eye point and mirror positions. These match the measurement list in annex §4.
4. **LPT 1618 kerb mass is an estimate (6,300 kg).** The annex says to weigh the vehicle. Gross mass is set at 16.2 t from the designation and should be verified against the plate.
5. **Prado length** uses 4,925 mm from the Nigeria listing. The CFAO regional sheet gives 4,930 mm, and the 5 mm difference has no effect on behaviour.
6. **Prado acceleration (4.7 s to 50 km/h) still looks quick** for a 2.3 t petrol automatic. The torque-converter multiplication was reduced. Final tuning needs a measured run, or the gear and final-drive ratios.
7. **Hilux part-time 4x4** is simulated in 2H. 4H/4L selection is not modelled yet.
8. The Hiace and Coaster stay separate profiles, as spec §1 requires.

## Update: turning convention, TATA wheelbase and high speed (10 Dec 2026)
* **Convention, as set by the project:** kerb-to-kerb is recorded for the tyre path and wall-to-wall for the vehicle's outer clearance. Profiles now carry `reference.kerb_to_kerb_m` and `reference.wall_to_wall_m`, and `--validate-vehicle` reports both.
* The Toyota radii from the annex are treated as kerb-to-kerb and doubled to diameters. No wall-to-wall figures have been recorded for the Toyotas yet.
* **LPT 1618 is now the 5,195 mm wheelbase / 9,047 mm length variant**, paired with 20.86 m kerb-to-kerb and 22.55 m wall-to-wall. The road-wheel lock was retuned to 33.5°.
* **High speed:** speed limits on real roads can reach 200 km/h. A test checks that the engine stays stable through a lane change at 200 km/h. The validation run also reports top speed and high-speed stability.

| Vehicle | Kerb-to-kerb sim / ref | Wall-to-wall sim / ref | Top speed (sim) |
|---|---|---|---|
| Hilux | 12.93 / 12.8 m (+1.0 %) | 13.98 m / not recorded | 175 km/h |
| Hiace | 10.25 / 10.6 m (−3.3 %) | 11.35 m / not recorded | 160 km/h |
| Prado | 11.66 m / not published | 12.67 m / not recorded | 155 km/h |
| Coaster | 13.48 / 13.0 m (+3.7 %) | 14.96 m / not recorded | 122 km/h |
| LPT 1618 (5,195 WB) | 20.84 / 20.86 m (−0.1 %) | 22.40 / 22.55 m (−0.7 %) | 110 km/h |
| LPT 1613 King | 16.27 m / estimate only | 17.71 m / not recorded | 99 km/h |

The simulated wall-to-wall value comes from the body lattice corners. Mirrors and bumper overhang are not modelled, so it reads slightly low; this is the most likely cause of the −0.7 % on the TATA. Top speeds depend on the gear and final-drive ratios, which are still estimates. The Prado's 155 km/h is low for the real vehicle and should be revisited once ratios are measured.

## Update: Toyota turning conventions, provisional ratios, Prado top-speed diagnosis (10 Dec 2026)
**Turning references.** `reference.turning_convention_status` now records each status, and `--validate-vehicle` prints it.
| Vehicle | Status |
|---|---|
| Hilux | kerb-to-kerb, confirmed by the project (6.4 m radius → 12.8 m) |
| Coaster | kerb-to-kerb, provisional (6.5 m radius → 13.0 m) |
| Hiace | convention **unconfirmed** (CFAO does not say how its 5.3 m radius was measured). Compared as 10.6 m for now. |
| Prado | not published: measure on the vehicle |
| All Toyotas | no annex figure is confirmed as wall-to-wall (`wall_to_wall_m` = 0, meaning not recorded) |

**Gear ratios.** Every profile now carries `gearbox.ratios_status` = PROVISIONAL until the gearbox ratios, final-drive ratio and tyre rolling circumference are verified for the exact variant.

**Prado 2.7 TX-L top speed: diagnosis.**
* *Before:* 155 km/h in 5th at about 3,300 rpm, far below the 5,600 rpm limit and still rising slowly when the 150 s test ended. Engine output was only about 82 of the 122 kW available. The limit was neither gearing nor the rev limiter. The automatic's shift logic had upshifted into 5th and had no full-throttle kickdown, so the engine was held far below its power peak. The short test straight also cut the run off.
* *Fix (engine core, `Powertrain::autoShift`):* at wide-open throttle, the automatic now picks the gear that gives the most engine power (kickdown) and only upshifts when the next gear delivers at least as much power, or at the rev limit. The test straight was lengthened to 9.8 km, with up to 240 s per run.
* *After:* **179 km/h in 4th at about 5,345 rpm**, levelled off below the 5,600 rpm limit. At that speed engine power (about 112 kW at the flywheel) balances road load (about 101 kW aerodynamic plus rolling) and driveline losses, so the top speed is **power versus road load, not gearing or the limiter**. The road-load inputs are Cd 0.40 × 2.95 m² and rolling coefficient 0.012. Both are estimates, along with the ratios. No speed limiter is modelled.
* The validator now reports `top_speed_gear`, `top_speed_rpm` and `top_speed_limited_by` for every vehicle:

| Vehicle | Top speed | Gear / rpm | Limited by |
|---|---|---|---|
| Prado (auto) | 179 km/h | 4th / 5,346 | power vs road load |
| Hilux | 178 km/h | 5th / 4,905 | power vs road load |
| Hiace | 160 km/h | 5th / 4,967 | power vs road load |
| Coaster | 123 km/h | 5th / 3,109 | power vs road load |
| LPT 1618 | 110 km/h | 6th / 2,570 | power vs road load |
| LPT 1613 King | 99 km/h | 6th / 2,482 | engine speed limit (governor), so gearing-limited |

For the manual vehicles, the result also depends on the reference driver's shift points.

## Update: articulated combination (11 Dec 2026)

Added for heavy-vehicle training (see [ARTICULATED.md](ARTICULATED.md)), both outside the annex and therefore provisional:

| Profile | Basis | Status |
|---|---|---|
| tata_lps4018_tractor.json | TATA LPS 4018 4x2 tractor unit, 3,200 mm wheelbase, GCW 40.2 t class, Cummins 5.9 L 180 hp / 700 N·m, 6F+1R, full air | PROVISIONAL: public dealer listings only. Kerb mass and axle split, fifth-wheel height (1.25 m) and lead (1.3 m behind the body centre), gearbox and final-drive ratios are estimates |
| semitrailer_flatbed_12m_triaxle.json | Generic 40 ft tri-axle flatbed container trailer | GENERIC: kingpin setback 1.2 m, axle group 7.8 m behind the kingpin, 6.5 t tare, landing legs 2.4 m behind the kingpin are representative values |

To confirm on the school's vehicles: tractor variant and identification plate, front and drive axle weights, fifth-wheel height and lead, kingpin setback and axle positions of the trailer actually used, trailer tare, and the combination's turning and swept-path measurements.

