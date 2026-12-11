# Blackout driving and night vision

Armoured and tactical vehicles can be driven under **light discipline**: the headlamps stay dark,
and the driver sees through **night-vision goggles** (head out, or in a cab) or the **driver's night
periscope** (hatch down). The simulator models the blackout lights, moonlight, what a night-vision
device lets the driver see, and how the drive is scored. It is built on the night and weather work in
[WEATHER.md](WEATHER.md) and the vision blocks and hatch view in [ARMOURED.md](ARMOURED.md).

| | |
|---|---|
| ![Night-vision goggles, MRAP, half moon](images/blackout_nvg_goggles.png) | ![Hatch down: the night periscope through the vision blocks, VP1, moonless](images/blackout_nvg_periscope.png) |
| ![Blackout lights from behind: blackout drive lamp and the red rear markers](images/blackout_chase.png) | ![Hatch up with goggles, VP1](images/blackout_nvg_hatch_up.png) |

The night-vision look is a **generic image intensifier** built only from public descriptions of
generation II/III devices. It is not a model of any particular goggle or periscope, and none of the
numbers below come from a device's data sheet. They are starting points for the Nigerian Army to
confirm or change.

## 1. What the trainee has

| Control | Key | What it does |
|---|---|---|
| Blackout lights | `'` (apostrophe) | The light switch's blackout position. Headlamps, main beam and fog lamps stay dark whatever their own switches say (switching blackout off brings back what was on). The vehicle shows only small blackout markers (front pair, red rear pair), a dim blackout stop lamp, no indicators or reversing lamp, and a hooded **blackout drive lamp** low on the left front that lights a short pool of road. |
| Night vision | `/` | The driver uses a night-vision device. In the driver's view: **hatch down** in a vehicle with vision blocks, the vision blocks show the intensified picture (the night periscope); **hatch up** or in an ordinary cab, the goggles show a round picture of about 40 degrees. |
| Phosphor colour | `\` | Green phosphor (default) or "white phosphor" tubes. `ids_viewer --nvg-white` starts with white. |

The dashboard shows **BLACKOUT** and **NVG** lamps above the speedometer while they are on. On a rig
with a real light switch or a goggle switch, bind the calibration buttons `blackout` and
`night_vision` (held positions); without a binding the keys stay in charge. `ids_viewer --blackout`
and `--nvg` start a lesson with them on.

### What the picture does

* **Automatic brightness control.** The gain is highest on a moonless night and falls as the scene gets
  brighter. In daylight the picture whites out and the screen says to take the device off.
* **Halos.** Every bright light (headlights, street lamps, the blackout drive lamp) blooms into a
  disc, so another vehicle's headlights can wash out the view.
* **Scintillation.** Sparkling noise that gets stronger as the gain rises (darker nights).
* **Limited resolution** and a darker edge to the picture.
* **No better than the air.** Fog, rain and harmattan haze limit night vision exactly as they limit
  the eye ([WEATHER.md](WEATHER.md)).

The look is decoration in the viewer. What counts for scoring is the **night-vision reach** used by
the simulation (section 3), which is the same on every station and in replays.

## 2. Moonlight

Night vision needs some natural light, so the conditions now include the moon:

* Lesson: `"environment": { "time": "22:00", "moon": 0.5 }` (0 moonless, 1 full moon high in a clear
  sky). The default is 0, so older lessons are unchanged.
* Instructor station: **Moon: None / Half / Full** in the Weather and light panel.
* Command: `weather moon 0.5`, or the presets `moonless`, `half_moon`, `full_moon`.

Rain cloud hides the moon and stars (a storm night is darker than starlight). Moonlight also lights
an unlit road a little for the naked eye. The moon itself is not drawn in the sky yet.

## 3. What the driver can see (simulation)

The **speed for the conditions** rule ([WEATHER.md](WEATHER.md), section 1) uses the distance the
driver can see. At night it is now:

| Driver's lights and device | Seeing distance (defaults) |
|---|---|
| No lights at all | 15 m moonless, up to about 40 m in full moonlight |
| Blackout drive lamp | 20 m (`drive_lamp_m`) |
| Dipped / main beam | 60 m / 150 m (as before) |
| Night vision | 150 m by starlight (`nvg_starlight_m`) to 300 m under a full moon (`nvg_moonlight_m`); less under rain cloud |

Whatever gives the longest distance counts, and the result is never more than the visibility in fog,
rain or haze. With a 1.5 s reaction and 6 m/s² braking that means about 32 km/h on the blackout drive
lamp alone and about 125 km/h with night vision by starlight, on a dry surface. Off-road lessons keep
their own speed limits on top.

## 4. Lessons and scoring

A lesson becomes a **blackout drive** with a `blackout` block in its `conditions`:

```json
"environment": { "time": "22:00", "moon": 0.5 },
"conditions": {
    "blackout": { "required": true, "penalty": 10, "grace_s": 3, "critical": false,
                  "markers_penalty": 3, "markers_grace_s": 10,
                  "nvg_required": true, "nvg_penalty": 3, "nvg_grace_s": 20,
                  "drive_lamp_m": 20, "nvg_starlight_m": 150, "nvg_moonlight_m": 300 },
    "speed": { "penalty": 5, "tolerance_kph": 5, "min_duration_s": 3, "min_kph": 8 }
}
```

From dusk (and while it is dark) the ordinary headlight, main-beam and fog-lamp rules are replaced by:

| Fault | When | Default |
|---|---|---|
| `light_discipline`: white lights showing during a blackout drive | headlamps, main beam or fog lamps lit while moving, for more than `grace_s` | 10 points (critical if `"critical": true`) |
| `blackout_markers`: every light off | moving with neither blackout lights nor headlamps (the vehicle behind cannot see you) | 3 points |
| `night_vision`: driving blacked out without night vision | only with `"nvg_required": true`, when it is dark | 3 points |
| `speed_for_conditions` | as in [WEATHER.md](WEATHER.md), with the seeing distances above | 5 points |

Each fault is scored once per episode and can be scored again after the trainee puts it right. By day
none of these apply. On an ordinary lesson (no `blackout` block) blackout lights at night are not
headlights, so the usual "driving without headlights" fault is scored.

The report adds the metrics `blackout_drive_s`, `white_light_in_blackout_s` and `night_vision_s`.
The instructor station shows "BLACKOUT lights" and "night vision" in the trainee's active list, and
`info` replies carry a `lights` object (`headlights`, `high_beam`, `fog`, `blackout`, `night_vision`).

New lessons on the off-road training area:

* `blackout_mrap_nvg`: the protected off-road course in the STREIT Typhoon at 22:00, half moon, with
  goggles.
* `blackout_tracked_apc_periscope`: the tracked APC course in the VP1 Type 89 at 02:30, moonless,
  hatch down with the night periscope.

The reference driver (`--auto`) selects blackout lights and night vision on these lessons, so both
can be demonstrated and are covered by the tests (`ids_blackout_tests`, 43 checks).

## 5. Recordings, replay and shared sessions

The blackout switch and the night-vision device are driver inputs: they are recorded (`"bo"`, `"nvg"`,
written only when used, so older recordings are unchanged) and a replay reproduces the same score and
state hash. Joined driver stations send them in the input packet (`IDSI` byte 37, which was
padding), the host sends every vehicle's in its vehicle packet (`IDSB` flag bits 26 and 27), and the
moonlight travels in the world snapshot (`IDSW`, the former padding byte). Packet sizes are
unchanged, and older stations simply send zeros.

## 6. Limits and next steps

* All reaches and the look are generic and **provisional**. The Army should give the reaches it
  teaches for its own goggles and periscopes, and the blackout drive lamp it fits, and say whether
  white phosphor tubes are in service.
* Infrared driving lights and thermal driver's viewers are not modelled.
* The mirrors show the naked-eye view, not the intensified one.
* Vehicles do not yet differ in which blackout lamps they carry; every vehicle gets the same set.
* There is no moon in the sky, no stars and no depth-perception loss.
* Convoy spacing on blackout drives (following the rear markers) belongs with the convoy driving work.
* The night-vision pass costs one extra full-screen draw; checked only on the software renderer.
