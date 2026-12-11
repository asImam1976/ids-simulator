# Vehicle faults

The instructor can break the trainee's vehicle at any moment, or a lesson can do it at a set time or place. The trainee is scored on how they handle it. All figures below are **PROVISIONAL training values**: they give the right feel and the right order of size, but they have not been measured on the Nigerian Army fleet. Change them in `core/src/vehicle.cpp` once the Army's figures are known.

## Faults

| Command | What happens | Correct response |
|---|---|---|
| `fault blowout N` | Tyre N bursts (0 front left, 1 front right, 2 rear left, 3 rear right, then along the axles). For 0.8 s the flailing tread drags hard and a front blowout tugs the steering about 2.5 degrees towards that side, then the flat keeps pulling about 0.8 degrees and drags (extra rolling resistance 0.10). Grip on that wheel falls to 45 %. Run-flat tyres behave like a puncture. Tracked vehicles are not affected. | Hold the wheel firmly, do not brake hard, ease off, brake gently once straight, stop at the side, hazards, handbrake. |
| `fault engine_failure` | The engine stops and will not restart: the starter turns it but it never fires. With the engine off, power steering is lost (the steering is slower and heavier) and on hydraulic brakes the vacuum servo has about three assisted applications left, then braking falls to about 30 %. Air-braked vehicles use their own air reserve, already modelled. | Steer firmly, plan the stop, brake in one firm steady application, stop at the side, hazards, handbrake. |
| `fault stuck_throttle F` | The accelerator stays at least F open (0.05 to 1, default 0.5) while the ignition is on. | Clutch down or neutral, brake to a stop, ignition off, hazards, handbrake. |
| `fault power_loss F` | Limp mode: only F of the engine power is left (0 to 1, default 0.4). | Keep left, avoid overtaking, find a safe place to stop. |
| `fault brake_failure` | Service brakes almost gone (5 % left, as after a fluid leak). The handbrake still works. | Use the gears and the handbrake progressively, warn others (horn, hazards). |
| `fault brake_fade K [RAMP_S]` | Brakes keep K of their effect (0 to 1). With RAMP_S the fade grows over that many seconds, as when brakes overheat on a long descent. Without it, the fade is immediate, as before. | Lower gear, engine braking, stop safely. |

The faults that existed before stay as they were: `engine_stall`, `assist_loss`, `abs_failure`, `oil_warning`, `overheat` and `puncture N`. `clear_faults` repairs everything, including blown tyres and the servo.

On the instructor station the **FAULT INJECTION** panel has buttons for every fault. **Blowout** uses the same wheel number as **Puncture**. Active faults show in amber and in the *Active* line under the score.

## Scoring the response

The `fault_response` rule scores the safe stop after a fault:

```json
{ "type": "fault_response", "name": "fault_response", "event": "blowout_fr", "max_s": 40,
  "penalty": 30, "critical": true, "handbrake": true, "ignition_off": false,
  "max_decel_g": 0.45, "penalty_harsh": 15, "ends_lesson": true }
```

* `event` names a scripted event in the lesson, or `"any"` to score any fault the instructor injects from the station.
* The trainee must be stopped with the hazard lights on within `max_s` seconds. `handbrake` and `ignition_off` add those steps to the safe stop.
* `max_decel_g` with `penalty_harsh` scores braking harder than that while the fault is live (once).
* `ends_lesson` finishes the lesson when the fault has been handled.

## Lessons

| Lesson | Vehicle | Fault |
|---|---|---|
| `intermediate_fault_response` (existing) | TATA LPT 1618, laden | brake fade at 40 km/h |
| `intermediate_tyre_blowout` | Hilux | front right blowout at 60 km/h |
| `intermediate_engine_failure` | Hiace | engine failure at 50 km/h |
| `intermediate_stuck_throttle` | Hilux | accelerator stuck half open at 40 km/h |

All run on the training ground main road. The pass criteria are the same placeholders as the other intermediate lessons until the Army sets its own.

## For the scenario editor

Faults are ordinary instructor commands, so a lesson `events` entry can run any of them: `{"id": "...", "command": "fault engine_failure", "area": {...}}` or `"at_time": 30`.
