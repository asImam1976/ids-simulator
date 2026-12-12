# Night, rain, fog and harmattan driving

Every lesson can run at any time of day and in rain, fog or harmattan dust haze. The conditions
change how the vehicle grips, what the trainee can see, how the AI traffic drives and how the drive is
scored. The instructor can change them during a lesson, and a replay reproduces them exactly.
Dry and rainy seasons and river floods are covered in [SEASONS.md](SEASONS.md).

![Night drive in rain, driver's view](images/weather_night_rain.png)

| | |
|---|---|
| ![Heavy rain at night, chase view](images/weather_storm_chase.png) | ![Fog, 150 m visibility](images/weather_fog.png) |
| ![Dense harmattan haze, early morning](images/weather_harmattan.png) | ![Dusk](images/weather_dusk.png) |

## 1. What changes

| Condition | Physics | What the trainee sees | AI traffic | Scoring |
|---|---|---|---|---|
| **Time of day** | none | Sun position for Kaduna on the lesson's date (sunset about 18:05 in December). Twilight, then night: the scene is lit only by headlights, street lamps and other vehicles' lights. | Headlights on from dusk and in poor visibility; slower when dipped headlights limit what they can see. | Headlights from sunset to sunrise. Main beam that dazzles. Speed for the distance lit. |
| **Rain** (0 to 1) | The road gets wet (grip falls to the surface's wet value), then standing water builds up on asphalt and concrete. On standing water the tyres lose grip progressively above about 55 % of their aquaplaning speed (about 100 km/h for a car tyre, 165 km/h for twin truck tyres). | Falling rain, murk (heavy rain: about 220 m visibility), glossy road, tyre spray, drops on the windscreen that the wipers clear. | 18 % slower in a storm, longer gaps, gentler cornering and braking on wet roads. | Wipers. Following distance 1.5 times the dry gap. Speed for the wet stopping distance. |
| **Fog** (visibility in metres) | none | Grey fog, the sky hidden. | Slower so they can stop within the distance they see. | Headlights below 300 m visibility. Speed for the conditions. Fog lamps left on in clear weather. |
| **Harmattan haze** (visibility in metres) | The road dries faster. | Tan dust haze and a weak, orange sun. | As for fog. | As for fog. |
| **Road wetness** (0 to 1) | Wet grip, as above. It follows the rain and dries in about 5 minutes of sun (longer at night). | Darker, shinier road surface. | Wet-road driving. | Wet stopping distance. |

The **speed for the conditions** is the speed at which the vehicle can stop within the distance the
driver can see: a 1.5 s reaction, then 6 m/s² on a dry road or 4 m/s² on a wet one. At night with
dipped headlights (about 60 m lit) that is about 69 km/h dry and 60 km/h wet. Main beam lights about
150 m, and street lighting about 120 m. In fog the distance is the visibility. The fault is scored when
the trainee stays more than 10 km/h above it for 3 s, and again each time after slowing down.

Street lamps come only from real map data: `highway=street_lamp` nodes and roads tagged `lit=yes`
in OpenStreetMap (a lit road without lamp positions gets a lamp drawn every 35 m). The current Kaduna
export has neither, so the Kaduna routes are unlit at night until those tags are added in OpenStreetMap
and the map is imported again (see [ROADS.md](ROADS.md)).

## 2. Driver station keys

| Key | Control |
|---|---|
| V | headlights (dipped beam) on/off |
| X | main beam on/off (only lights with the headlights on) |
| F | fog lamps |
| ; (semicolon) | wipers: off, intermittent, normal, fast (Y is taken by the trailer lines) |

On a rig with a light or wiper stalk, bind the buttons in the calibration profile: `headlights`,
`high_beam`, `fog_lights` (held switch positions), and `wipers_intermittent`, `wipers_normal`,
`wipers_fast`. Without a binding the keyboard keys stay in charge. The dashboard shows LIGHTS, MAIN
BEAM, FOG and WIPERS lamps and the current conditions.

`ids_viewer --weather "night rain"` and `ids_headless --weather "time 05:50 fog 120"` start a lesson in
those conditions (recorded like an instructor command).

## 3. Instructor station

![Instructor station with the weather panel](images/instructor_weather.png)

The **Weather and light** panel (right-hand column of the live view) shows the conditions at the
station and changes them at once:

* **Day, Dawn, Dusk, Night**: set the clock to 12:00, 06:20, 18:15 or 21:30.
* **Clear, Rain, Storm, Harmattan**: clear sky, steady rain (0.45), a tropical storm (1.0), dense
  harmattan haze (800 m; press again to clear it).
* **Time**: hour and minute, then **Set time**.
* **Fog m** and **Fog**: fog with that visibility (press again to clear it).
* **Road: wet / dry**: soak the road (it then stays wet) or dry it.

Every change goes into the recording, so a replay shows the same conditions at the same moment.

The same is available as a text command on the instructor port (UDP 9100 + slot), for scripts and
other instructor software:

```
weather night rain                 presets: day dawn dusk night clear drizzle rain storm fog dense_fog
weather time 21:30 rain 0.6        harmattan dense_harmattan wet dry
weather fog 80                     visibility in metres (0 = no fog); haze N for harmattan dust
weather wetness 1 drying off       road water 0..1; drying on/off
weather time 18:00 rate 60         clock speed: 0 frozen (default), 1 real time, 60 = a minute per second
weather street_lights off          street lamps that exist in the map data switch on at dusk unless off
weather moon 0.5                   moonlight 0..1 (presets moonless, half_moon, full_moon); see BLACKOUT.md
```

The reply carries the new `environment`. `info` replies always include `environment`: `time`,
`time_h`, `time_rate`, `rain`, `fog_m`, `haze_m`, `wetness`, `sun_elevation_deg`, `daylight`,
`visibility_m`, `water_film_mm`, `headlights_required` and a `summary` line. In a shared session the
weather is the same for every station, whichever slot's port the command arrives on.

## 4. Lessons

Any lesson (or a shared lesson, for all its drivers) may carry:

```json
"environment": { "preset": "night rain", "time": "21:30", "time_rate": 0, "day_of_year": 345,
                 "rain": 0.45, "fog_m": 0, "haze_m": 0, "wetness": 0.8, "road_dries": true,
                 "street_lights": true },
"conditions": {
    "lights":    { "penalty": 5, "grace_s": 10 },
    "high_beam": { "penalty": 3, "range_m": 150, "grace_s": 2 },
    "fog_lights":{ "penalty": 2, "clear_visibility_m": 1000, "grace_s": 30 },
    "wipers":    { "penalty": 2, "min_rain": 0.1, "grace_s": 15 },
    "speed":     { "penalty": 5, "tolerance_kph": 10, "min_duration_s": 3, "min_kph": 30,
                   "reaction_s": 1.5, "dry_decel": 6.0, "wet_decel": 4.0, "critical": false },
    "following": { "wet_factor": 1.5, "fog_factor": 1.5 }
}
```

Every key is optional. `preset` is applied first, then the other keys. Rain without `wetness` starts
on a road that has already been rained on. `"conditions": {"enabled": false}` turns the conditions
scoring off. The values above are the defaults, and they are starting points for NDA/NASST to confirm
or change. Without an `environment` block a lesson runs at noon, dry and clear, exactly as before. The
older `"wet": true` still means a fixed wet surface that does not dry.

New lessons on the real Kaduna roads:

* `night_rain_kaduna_unguwar_sarki`: the Maska Rd to Ahman Pategi Rd route with traffic at 21:30 in
  steady rain.
* `harmattan_kaduna_ali_akilu`: the Ali Akilu Rd route (Hiace) with traffic at 07:15 in dense harmattan
  haze (250 m).

The reference driver (`--auto`) switches its lights and wipers on as needed and keeps to the speed for
the conditions, so both lessons can be demonstrated and tested unattended.

## 5. Determinism and replay

The conditions are part of the simulation state. They change only through the lesson, recorded
`weather` commands and a fixed step at the 100 Hz control rate (the clock and the road drying), so a
replay re-simulates the same grip, AI behaviour and scores, and the state hash matches. Rain drops,
spray and the wipers on screen are decoration in the viewer and never feed back into the simulation.
Joined driver stations receive the host's conditions in every world snapshot (`IDSW`), and every
vehicle's lights and wipers in its vehicle packet (`IDSB`).

## 6. Graphics quality

At `--quality low` the extra work is held down: at most 4 local lights (own headlights first), 600
rain streaks, tyre spray only from the trainee's own vehicle, and no sun shadow pass at night. On the
software renderer used for testing, a low-quality frame in a night storm took about 12 % longer than a
clear day (135 ms against 120 ms); a night frame at high quality was cheaper than a day frame because
there are no sun shadows. This still needs checking on the stations' real graphics cards.

## 7. Limits and next steps

* The Kaduna OpenStreetMap export has no street lamp or `lit` tags, so there is no street lighting on
  the shipped routes yet.
* Wet friction uses one wet value per surface type (asphalt 0.70 of dry). The aquaplaning model uses
  Horne's formula with typical tyre pressures (250 kPa car, 690 kPa truck). A vehicle file can give
  `"pressure_kpa"` per axle tyre.
* Moonlight is a setting (`moon`, see [BLACKOUT.md](BLACKOUT.md)) but the moon and stars are not drawn yet. No lightning,
  puddle splash sound or glare from low sun yet.
* The sun disc and its glow are no longer drawn after sunset (they showed in rear-facing mirrors at night).
