# Driver displays: one monitor, triple screen, VR headset

The driver station (`ids_viewer`) can show the road on:

| Display | How to start it | What the trainee gets |
|---|---|---|
| One monitor, built-in view | `ids_viewer ...` (no change) | 65° view, mirrors as pictures on the screen |
| One monitor, true size | `--display data/display/single_27in.json` | The world at its real size for the eye distance |
| Three monitors (triple screen) | `--display data/display/triple_27in_45deg.json` | About 150° of view, side windows and door mirrors where they really are |
| VR headset | `--vr` (or `--display data/display/vr_headset.json`) | Full head tracking: look over the shoulder, into the mirrors, around the A-pillars |

If `data/display/station.json` exists, the viewer uses it whenever `--display` is not given, so a rig can be set once.

![Triple screen, three 27 inch monitors turned in 45 degrees](images/triple_screen.png)

## Triple screen

### How it works

Each monitor gets its own camera looking from the driver's eye through that monitor, with an off-axis (asymmetric) frustum to the monitor's four corners. So:

* straight lines, kerbs and road markings run on from one screen to the next without a kink, whatever the angle of the side monitors;
* the monitor frames (bezels) act like window posts: the strip of world behind them is not drawn, so nothing jumps across the gap;
* objects have their true size and direction for the driver's eye, which matters for judging gaps, speed and the position of the vehicle in the lane.

This only looks right if the numbers in the display file match the rig. Measure once and keep the file with the rig.

### Measuring the rig

Copy `data/display/triple_27in_45deg.json` to `data/display/station.json` and change these values (millimetres):

| Field | Measure |
|---|---|
| `screen_width_mm`, `screen_height_mm` | The **visible picture** of one monitor, not the frame. A 27 inch 16:9 picture is 597.9 x 336.3, 32 inch is 708.4 x 398.5. Instead you can give `"screen_diagonal_in": 27` (and `"aspect": [16, 9]`). |
| `bezel_mm` | The frame beside the picture on **one** monitor (the gap between two pictures is twice this). Set 0 if the graphics driver already does bezel correction. |
| `eye_distance_mm` | From the driver's eyes, seated normally, straight ahead to the centre monitor. |
| `side_angle_deg` | How far each side monitor is turned in towards the driver. 0 = flat row. Most rigs use 45 to 60. |
| `eye_height_mm` | How far the eyes are above the middle of the centre picture (negative if below). |
| `eye_right_mm` | Only if the seat is not centred on the centre monitor. |
| `look_down_deg` | Leave 0. Tilting the view breaks the true geometry; raise `eye_height_mm` instead if the bonnet is not visible. |
| `mirrors` | `world`: mirrors drawn on the vehicle, where they are. A mirror that no monitor can show (often a low door mirror) is still shown as a picture on the panel screen. `overlay`: all mirrors as pictures. |
| `hud_screen` | Which monitor carries the speed, gear and lesson panels: `left`, `centre` or `right`. |

When the viewer starts it prints the view each screen covers, for example `147 deg across [47 x 28 deg] [49 x 29 deg] [47 x 28 deg]`. Wrong measurements are reported as warnings.

### Windows and monitors

The three monitors must sit side by side, left to right, at the same resolution. With `"window": "span"` the viewer opens one borderless window over all monitors. That works with:

* three separate monitors in Windows display settings (arranged left, centre, right), or
* one combined display made by NVIDIA Surround or AMD Eyefinity.

The Start-menu shortcut **IDS Driver Station (triple screen)** uses `data\display\triple_27in_45deg.json`; **Edit triple-screen measurements** opens it in Notepad.

### Graphics load

Three views cost about three times the drawing work of one. On a mid-range GPU use `--quality medium` or `--quality low` if the frame rate falls below 60.

## VR headset (OpenXR)

### What is needed

* A PC VR headset and its software, set as the **active OpenXR runtime**: SteamVR (Valve Index, HTC Vive, most others), Meta Quest Link / Air Link (Meta app: Settings > General > OpenXR runtime), Windows Mixed Reality, Pimax or Varjo.
* A graphics card that the headset maker supports (VR draws two views at high resolution, usually at 80 to 120 frames per second).

The OpenXR loader is built into `ids_viewer.exe`; nothing else needs installing. If no runtime or headset is found, the viewer says why in the console and carries on on the monitor.

### Using it

1. Start the headset software (SteamVR, Meta Link ...) and put on the headset.
2. Start **IDS Driver Station (VR headset)** from the Start menu, or `ids_viewer --vr ...`.
3. Sit in the normal driving position and press **Home** to re-centre the seat (the viewer also centres itself when the headset first tracks). The runtime's own re-centre button works too.

In the headset:

* the driver sits at the vehicle's eye point and can lean and look around; head-out-of-hatch (`U`) on armoured vehicles moves the seat to the hatch eye point;
* the door and interior mirrors show the live view where they are on the vehicle;
* a small panel below the windscreen shows speed, gear, score and the latest lesson message (`F11` hides it);
* turning the head to look into a mirror (within about 15°) counts as the mirror observation check, like `J`, `K` and `L` on the keyboard;
* the desktop window shows the left eye with the normal panels, for the instructor.

`vr_supersample_percent` in `data/display/vr_headset.json` sets the render size (100 = the headset's recommended size; lower it on a slower GPU).

### What has been tested and what has not

* Tested here (Linux, software graphics): the whole OpenXR path (instance, session, swapchains, head pose, frame submission, re-centre, clean shutdown) against Monado's simulated headset, and the fallback when no runtime is installed. The triple-screen geometry has 38 automated checks (`ids_display_tests`) and was checked visually.
* **Not tested: a real headset.** Please check on the rig:
  1. The picture in the headset is upright, level and sharp, and the world has the right scale (a door should look about an arm's length away).
  2. The brightness looks the same as on the monitor (not washed out or too dark).
  3. Head movement is smooth (no judder) on the Hilux route lesson at `--quality high`, then `medium`.
  4. Home re-centres the seat; looking into each mirror ticks the mirror check in the lesson log.
* **Not tested: a physical triple-monitor rig.** Please check that lines on the road run straight across the screen joins with your measurements, and that the window covers all three monitors.

### Limits

* No anti-aliasing in the headset yet (the monitor view has 4x MSAA). Raise `vr_supersample_percent` to 130 to 150 if edges shimmer and the GPU allows.
* No hand controllers: the trainee drives with the wheel, pedals and shifter as usual.
* On Linux VR needs an X11 session (not Wayland).
* Night vision (`/`) on three monitors or in the headset brightens the scene like the intensifier but does not draw the round goggle picture or phosphor colour; that look is only on the single-monitor view.
