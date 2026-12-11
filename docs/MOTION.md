# Motion platform output

The simulator can drive a motion platform. It is **off by default**: nothing moves and no motion packets are sent unless a station is started with `--motion CONFIG.json`.

The Nigerian Army has not chosen a platform yet, so this layer is vendor-neutral. The simulator works out the motion cues itself (washout filtering) and sends them over UDP in an open, documented format. Whichever platform is bought then needs only one of these:

* motion software that can read a custom UDP source (floats at fixed offsets), or
* a small plugin or bridge from the vendor that reads the `IDSM` packet below, or
* a controller that reads a configurable text line (the `text` output).

All gains and limits in the shipped configs are **placeholders**. They must be retuned on the real platform (see "When a platform is bought").

## Running it

```sh
# single station: viewer with motion
ids_viewer --lesson data/lessons/basic_moveoff_stop.json --motion data/motion/generic_6dof.json

# headless network station (instructor screen controls it)
ids_headless --serve --lesson data/lessons/route_kaduna_ali_akilu.json --motion data/motion/generic_6dof.json

# check the feed without a platform
python3 tools/motion_monitor.py --port 4123
```

`--motion` can be given more than once, for example one platform config per driver slot at a shared session. At a shared session the cueing runs on the **host** (`ids_headless --serve`): set `"slot": N` and point the output at the motion PC of station N. A joined station (`ids_viewer --join`) refuses `--motion`.

The older `--telemetry HOST:PORT` feed (`IDS1`, docs/INTERFACES.md §2) is unchanged. It carries raw vehicle motion for software that does its own washout. `--motion` adds the cued, platform-ready pose.

## What the cueing does

A platform has only a few centimetres and degrees of travel, so it cannot reproduce a vehicle's motion. It shows the parts a driver notices:

| Cue | How |
|---|---|
| Onset of acceleration, braking, cornering, bumps | high-pass (washout) filters on the vehicle's specific force, then double integration to a displacement. A third-order washout (2nd-order high-pass plus a 1st-order return filter) brings the platform back to centre during a sustained acceleration |
| Sustained acceleration and braking, sustained cornering | **tilt coordination**: the low-passed force becomes a pitch or roll tilt, so gravity stands in for the acceleration. The tilt rate is limited (3°/s by default, about the rotation perception threshold) so the trainee feels the push, not the rotation |
| Body rotation (pitch over bumps, roll, yaw) | 2nd-order high-pass on the vehicle's angular rates, integrated to angles |
| Road feel | high-passed suspension movement added to heave (`road_feel`, 0 turns it off) |

Then every axis goes through a soft (tanh) limit so the pose never exceeds the configured travel, and the whole pose is faded in and out.

Inputs come from the same vehicle state as the instrument telemetry: specific force and angular velocity in the body frame, attitude, and mean suspension compression. Spikes (collisions) are clamped to `clamp_g` before filtering.

### Safety behaviour

* **Fade in**: after start, a lesson load or a resume, cues ramp in over `start_ramp_s` (3 s).
* **Fade out**: pause, emergency stop or an input fault fades the platform to neutral over `stop_ramp_s` (1.5 s). The last cue is held and faded, so there is no jolt.
* **Settle**: after a lesson load, a reset or an instructor move (a jump of more than 3 m), the platform stays neutral for `settle_s` (1 s) while the vehicle settles on its suspension.
* **Status bits** in every packet tell the motion software what is happening (below). On a normal exit the station sends one last neutral packet with the "station closing" bit.
* **Signal loss**: if packets stop for 100 ms, the motion software or controller **must** wash out to neutral on its own. The simulator cannot do this for it. This is the same contract as the `IDS1` telemetry.
* The platform's own e-stop, interlocks and travel limits stay in charge. This feed is a request, not a safety system.

## Pose convention

Platform frame = vehicle body frame: x forward, y left, z up.

| Axis | Unit | Positive |
|---|---|---|
| surge | m | forward |
| sway | m | left |
| heave | m | up |
| roll | rad (deg in text) | right side down |
| pitch | rad (deg in text) | nose up |
| yaw | rad (deg in text) | nose left |

If a platform uses other signs, set `"invert": true` on that axis rather than changing the filters.

## Packet `IDSM` (UDP, binary, little-endian, 116 bytes)

After the 12-byte header every field is a 4-byte float, so software that reads floats at fixed offsets can pick any of them. `tools/motion_monitor.py` is a reference decoder.

| Offset | Type | Field |
|---|---|---|
| 0 | char[4] | magic `IDSM` |
| 4 | uint32 | sequence (+1 per packet) |
| 8 | uint32 | status bits: 0 paused, 1 emergency stop, 2 lesson finished, 3 input fault, 4 fading (gain < 1), 5 station closing |
| 12 | float | simulation time [s] |
| 16 | float[6] | **cued pose**: surge, sway, heave [m]; roll, pitch, yaw [rad]. Already faded, limited and inverted as configured |
| 40 | float[6] | **normalised pose**: the same divided by each axis limit, −1..1 |
| 64 | float[3] | vehicle specific force, body frame [m/s²], reads (0, 0, 9.81) at rest |
| 76 | float[3] | vehicle angular velocity, body frame [rad/s] |
| 88 | float[3] | vehicle roll, pitch, yaw [rad] |
| 100 | float | speed [m/s] |
| 104 | float | engine speed [rpm] |
| 108 | float | gear (−1 R, 0 N, 1..n) |
| 112 | float | gain, 0 neutral .. 1 fully cueing |

Most platform software expects either the normalised pose (offsets 40 to 60), which it scales to its own actuators, or the pose in metres and radians (offsets 16 to 36). Software with its own washout can take the raw vehicle signals at 64 to 96 instead.

## Text output

For controllers that read lines, an output with `"format": "text"` sends one datagram per packet built from a field list:

```json
{ "format": "text", "host": "192.168.1.50", "port": 4124,
  "fields": ["pitch_n", "roll_n", "status"], "separator": ",", "prefix": "", "suffix": "\n", "decimals": 3 }
```

Fields: `surge`, `sway`, `heave` (m), `roll`, `pitch`, `yaw` (deg), `surge_n` .. `yaw_n` (−1..1), `accel_x`, `accel_y`, `accel_z` (m/s²), `roll_rate`, `pitch_rate`, `yaw_rate` (deg/s), `vehicle_roll`, `vehicle_pitch`, `vehicle_yaw` (deg), `speed_kph`, `rpm`, `gear`, `gain`, `status`, `sequence`, `time`.

## Config file

Shipped examples in `data/motion/`:

* `generic_6dof.json`: a small 6-DOF (Stewart) platform, ±10 cm surge and sway, ±8 cm heave, ±15° roll, pitch and yaw.
* `generic_2dof.json`: a 2-DOF pitch and roll seat mover, plus a text output.

| Key | Meaning |
|---|---|
| `name`, `tuning_status`, `notes` | free text; keep `tuning_status` saying PLACEHOLDER until tuned on the platform |
| `slot` | driver slot this platform follows (0 = Station 1) |
| `rate_hz` | packet rate, 1 to 100 (the cueing always runs at 100 Hz) |
| `axes.<axis>.enabled` | false for axes the platform does not have |
| `axes.<axis>.limit_m` / `limit_deg` | travel from centre, used for the soft limit and the normalised pose |
| `axes.<axis>.invert` | flip that axis in every output |
| `axes.<surge/sway/heave>.scale, hp_omega, hp_zeta, return_omega` | force gain; high-pass natural frequency [rad/s] and damping; return-to-centre frequency [rad/s] |
| `axes.<roll/pitch/yaw>.scale, hp_omega, hp_zeta` | angular-rate gain; high-pass natural frequency [rad/s] and damping |
| `tilt_coordination.enabled, scale, omega, zeta, rate_limit_deg_s, max_deg` | sustained-force tilt: gain, low-pass [rad/s], tilt rate limit, largest tilt |
| `input.lowpass_hz` | pre-filter on the vehicle signals (chassis buzz) |
| `input.clamp_g` | specific force is clamped to this before filtering |
| `input.road_feel` | gain of the suspension movement added to heave |
| `safety.start_ramp_s, stop_ramp_s, settle_s` | fade in, fade out, neutral hold after load or reset |
| `safety.soft_limit` | soft limiting starts at this fraction of each limit |
| `outputs[]` | one or more destinations: `format` (`idsm` or `text`), `host`, `port`, and the text keys above |

A config with an unknown text field, a bad format, a zero limit or no outputs is refused at start-up with a message.

Tuning guide, in order: set the limits to the platform's real travel (less a margin); turn off axes it lacks; raise `scale` until onsets are clear but the soft limit is rarely reached on the route lessons; lower `hp_omega` for longer onsets (needs more travel); keep `rate_limit_deg_s` at or below 3 to 4 unless trainees say tilts feel like rotation.

## When a platform is bought

Ask the vendor, and record in the platform's config file:

1. **Degrees of freedom and travel** for each axis (± from neutral), plus the speed and acceleration limits of the actuators.
2. **Payload**: the cab or seat, wheel, pedals, shifter, screens and the trainee, and where the centre of rotation is relative to the driver's head. Cues feel most natural with the rotation centre near the head.
3. **What input the motion software accepts**: a custom UDP source reading floats at fixed offsets (the `IDSM` packet works as it is), a vendor SDK or plugin (the vendor or we write a small bridge that reads `IDSM`), or a text line (the `text` output).
4. **Which values it wants**: a pose in metres and degrees, a normalised −1..1 pose, or raw accelerations and rates (if it runs its own washout, use those raw fields or the `IDS1` telemetry and set our gains low or disable our cueing axes).
5. **Sign conventions and units** for each axis, to set `invert`.
6. **Safety**: how it parks on signal loss (it must, within about 100 ms), where the e-stop is, and whether it can read our status bits (pause, e-stop, closing) to park itself.
7. **Network**: the motion PC's IP address and port. Use the platform PC's address, not 127.0.0.1, unless the motion software runs on the simulator PC.
8. **Rate and latency**: 100 Hz is the default; lower `rate_hz` if the software wants less.

Then: copy a generic config, fill in the limits and output, run `tools/motion_monitor.py` on the motion PC to see packets arrive, start with low `scale` values and the platform's own limits set conservatively, and tune on the route lessons with experienced drivers. Change `tuning_status` to say who tuned it and when.

## Limits of this version

* Not tested on a real platform (none available yet). Tested with unit tests (`ids_motion_tests`) and the reference decoder.
* Classical washout only. Optimal or model-predictive cueing can be added later behind the same packet.
* Tracked vehicles get the same cueing; track vibration is not yet a separate cue.
* No instructor-station control for motion yet beyond pause and e-stop (which fade it out).
