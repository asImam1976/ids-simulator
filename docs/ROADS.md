# Real roads: OpenStreetMap and OpenDRIVE import, and the Road Studio

IDS lessons can run on real road networks. You can bring in roads in two ways:

* **OpenStreetMap (`.osm`)**: free, worldwide, and good coverage of Kaduna and most Nigerian towns. It is converted to OpenDRIVE internally. Elevation can come from SRTM tiles.
* **ASAM OpenDRIVE (`.xodr`)**: the simulation industry format, produced by survey companies, RoadRunner, CARLA, BeamNG exports and others. Use it when surveyed road geometry is available.

Either one becomes an IDS map: lane surfaces with elevation, lane centrelines with travel direction and speed limits, and map bounds. Lessons then run on that map exactly as they do on the training ground: same physics, scoring, replay, instructor commands and viewer.

Traffic is **right-hand** (Nigeria). On OpenDRIVE roads marked `rule="LHT"`, the travel directions are swapped.

## Road Studio (adding roads and routes on a deployed station)

`ids_roadstudio` is part of the installed software. With it, instructors and technical staff can add roads and route lessons **without rebuilding anything**. Everything it writes goes into the `data/` folder, which the driver stations and the instructor station read when they load a lesson.

```bash
ids_roadstudio                       # run from the folder that contains data/
ids_roadstudio --data D:/IDS/data --open kaduna_unguwar_sarki
```

![Road Studio, drawing a new road](images/roadstudio_draw.png)

**Bring roads in.** Drag files onto the window, or type a path and press *Import*:
* `.osm`: an OpenStreetMap export (openstreetmap.org → Export). It becomes a new project in `data/maps/osm/<name>.osm` and is built straight away. Tick *Merge .osm into this project* to add a neighbouring export to the open project instead.
* `.xodr`: an OpenDRIVE file, copied to `data/maps/` and opened for viewing and route lessons. Edit its roads in the tool that made it.
* `.hgt`: an SRTM elevation tile, copied to `data/elevation/`. Every map it covers gets real heights from then on. `N10E007.hgt` (Kaduna, Zaria and the NDA area) is already included.
* *Create blank area* starts an empty project at a latitude and longitude, for drawing a training ground or a planned road layout from scratch.

**Draw roads** (*Draw* tab). Choose the road class, lanes each way, one-way, speed limit (up to 200 km/h; empty means the class default), surface (laterite counts as dirt) and name. Then click points on the map, and right-click or press Enter to finish. A point near an existing node joins it. A point near an existing road inserts a junction into that road. The cursor shows "join at node" or "junction on road" when this will happen. Backspace removes the last point and Esc cancels.

**Change roads.** In the *View* tab, click a road to see its details and delete it (or press Delete). The *Delete* tab deletes whatever road you click.

**Save map** (Ctrl+S) writes the editable source (`data/maps/osm/<name>.osm`) and the drivable map (`data/maps/<name>.json` and `<name>.xodr`). The source stays a normal OSM file, so you can also open it in JOSM.

**Route lessons** (*Route* tab). Click the start, any via points and the end, each on the lane you drive in (keep right). The route follows lanes legally: it respects one-way streets and makes no U-turns. If a click cannot be reached, it is refused with a message. Choose the vehicle and a title, then press *Save lesson*. That writes `data/lessons/route_<title>.json`, which appears in the instructor station's lesson list straight away.

![Road Studio, route lesson](images/roadstudio_route.png)

## Shipped Kaduna routes

`data/maps/kaduna_unguwar_sarki.json` is built from a real OpenStreetMap export of central Kaduna (bounds 10.5426–10.5463 N, 7.4381–7.4434 E, with the full length of every road that crosses it). It covers Ali Akilu Road (dual carriageway, 2 lanes each way), the one-way pairs of Alkali Road and Isa Kaita Road, Maska Road, Sani Sambo Avenue, Ahman Pategi Road, Waziri Road and the local service roads. The source export is kept at `data/maps/osm/kaduna_unguwar_sarki.osm`, and the OpenDRIVE version at `data/maps/kaduna_unguwar_sarki.xodr`. Elevation comes from `data/elevation/N10E007.hgt` (SRTM 1 arc-second, from the public AWS Terrain Tiles mirror). Heights are averaged over 150 m to remove tree and roof noise. Over this area the roads range from 617 m to 647 m above sea level, with grades up to 4 %.

| Lesson | Route | Vehicle |
|---|---|---|
| `route_kaduna_unguwar_sarki` | Maska Rd south-east → right onto Isa Kaita Rd (westbound) → Alkali Rd north-west → right onto Ahman Pategi Rd. About 1.1 km with three right turns at junctions. | Hilux |
| `route_kaduna_ali_akilu` | Alkali Rd north-west → right onto Ali Akilu Rd dual carriageway (north-east, 80 km/h) → right onto Maska Rd south-east. About 0.9 km. | Hiace |
| `route_kaduna_waziri_pategi` | Waziri Rd north-east to Ahman Pategi Rd. About 620 m. | Coaster |
| `route_kaduna_ali_akilu_north` | Alkali Rd onto the north end of Ali Akilu Rd. About 710 m. | TATA LPT 1618 |

The last two were added for shared driving. `shared_kaduna_traffic` puts all four routes on the road at once, with AI traffic and pedestrians, and `traffic_kaduna_unguwar_sarki` runs route 1 in traffic (see [MULTIDRIVER.md](MULTIDRIVER.md)).

The reference driver passes the first two with no penalties (this is checked by `ids_roadnet_tests`). Speed limits come from the defaults table because the OSM ways have no `maxspeed` tags. Confirm them before you use these routes for assessment.

![Kaduna route 1 in the viewer](images/kaduna_route.png)

## Quick start

```bash
# 1. Get roads for an area (needs internet). Keep areas a few km across.
python tools/fetch_osm.py --center 10.6,7.4 --radius-km 2 --out data/maps/osm/my_area.osm
#    ...or export from https://www.openstreetmap.org/export (Export button), which saves map.osm.

# 2. Convert to an IDS map (optionally also keep the OpenDRIVE file, and add SRTM elevation)
build/ids_roadimport map data/maps/osm/my_area.osm data/maps/my_area.json --data data \
    --xodr data/maps/my_area.xodr --srtm N10E007.hgt

# 3. Look at what you got
build/ids_roadimport info data/maps/my_area.json

# 4. Make a route lesson between two points (map metres, or --from-geo/--to-geo LAT,LON)
build/ids_roadimport route data/maps/my_area.json --from-geo 10.601,7.401 --to-geo 10.612,7.415 \
    --via-geo 10.605,7.409 --lesson data/lessons/route_my_area.json --id route_my_area \
    --title "Route drive: my area" --map-ref maps/my_area.json --vehicle vehicles/toyota_hiace.json

# 5. Run it
build/ids_headless --lesson data/lessons/route_my_area.json --data data --auto --report report.json
build/ids_viewer   --lesson data/lessons/route_my_area.json --data data
```

A lesson can also point its `"map"` straight at a `.xodr` or `.osm` file, and it is converted when the lesson loads. Converting ahead of time (step 2) loads faster and lets you check and edit the result.

## What the importer does

**OpenStreetMap → OpenDRIVE** (`osmToOpenDrive`, `core/src/osm.cpp`)
* Keeps drivable `highway=*` ways: motorway, trunk, primary, secondary, tertiary, unclassified, residential, living_street, road and the `_link` roads. It also keeps `service` and `track` unless you pass `--no-service` / `--no-tracks`. Footpaths, cycleways and areas are skipped.
* Splits ways where they share a node (junctions), so routes can turn there.
* Projects WGS84 to metres with a transverse Mercator centred on the data (or `--origin LAT,LON`). The PROJ string is stored as the OpenDRIVE `geoReference` and in the map's `geo` block, so positions can be converted back to latitude/longitude.
* Builds a smooth reference line: straight lines joined by circular arcs at every bend, with a corner radius by road class.
* Lanes come from `lanes`, `lanes:forward`, `lanes:backward`, `oneway`, `junction=roundabout` and `width`. Speeds come from `maxspeed`, `maxspeed:forward` and `maxspeed:backward`. Surfaces come from `surface` (laterite, earth and dirt map to dirt; unpaved, compacted and gravel map to gravel). Primary, trunk and secondary roads get shoulders.
* Anything missing comes from `data/roads/nigeria_defaults.json`: lane widths, lanes per direction, speed limits, shoulder widths, surfaces and corner radii per road class. Limits from 5 to 200 km/h are supported. A posted-speed lesson rule fails the lesson as critical at 40 km/h over the posted limit (`critical_margin_kph`). **Check the default limits in that file with the training authority.** The current values are the commonly cited FRSC car limits (50 km/h built-up, 80 km/h highways, 100 km/h expressways).
* With `--srtm` tiles (or tiles in `data/elevation/` when you use the Road Studio), each road gets an elevation profile sampled every 20 m from a 150 m box-averaged height field. Roads that meet at a junction therefore get the same height there. SRTM is a surface model, so trees and buildings add a few metres of noise. Surveyed OpenDRIVE heights are better where you have them.

**OpenDRIVE → IDS map** (`roadNetworkToMap`, `core/src/roadmap.cpp`)
* Reads planView `line`, `arc`, `spiral`, `poly3` and `paramPoly3`, plus `elevationProfile`, `laneOffset`, lane sections, lane `width` (and `border`), lane `speed`, lane `material`, road `type`/`speed`, and the header `offset` and `geoReference`.
* Samples each lane adaptively (chord error 2 cm, at most 5 m apart) into a **road strip** (`"roads"` in the map: `[x, y, z, width]` points with a surface) and, for driving lanes, a **lane** (`"lanes"`: centreline in the direction of travel, with width and speed limit).
* Lane surfaces: the material wins, otherwise the lane type (shoulder → gravel, sidewalk → concrete, median → grass), otherwise asphalt.
* Elevations are shifted so the lowest road point is z = 0. The shift is kept in `geo.elevation_offset_m`.
* Traffic signals and signs (OSM nodes, OpenDRIVE `<signal>`/`<controller>`) are imported; see [SIGNALS.md](SIGNALS.md).
* Not used yet: superelevation and road shape, objects, junction priorities, and lane links (routing joins lane ends by proximity instead).

**Ground and physics** (`Terrain`, `core/src/terrain.cpp`)
* On a road strip, the ground height is the road's own height. Away from roads it blends smoothly into the open-ground height (`ground_height`, the median road height) over 100 m. The blend is cached on a 2 m grid, so a vehicle on an imported map simulates almost as fast as on the training ground.
* Surface and friction come from the strip under each wheel. Open ground uses the map's base surface (grass by default).
* Limitation: grade-separated crossings (bridges and flyovers) blend the two levels. Split such areas into separate maps for now.

**Routes and lessons** (`planRoute`, `makeRouteLesson`)
* The route planner runs a shortest-path search over lanes in their legal direction. One-way streets are respected, and U-turns are not used. It joins a lane's end to the next lane's start within 12 m (`--join`) and a 120° heading change.
* The reference driver slows for bends and junction turns (`corner_lat_accel`, 1.5 m/s²), and lane keeping is not judged within 12 m of a lane's start or end, where the turning path leaves the centrelines (`ignore_lane_ends_m`).
* A generated lesson contains: the start pose; the auto-driver path; a finish box (handbrake on); the move-off procedure; **posted speed limits per lane** (`use_lane_limits`); lane keeping; a new **`wrong_way`** rule (driving against the lane direction, critical by default); stalls; gear grinds; harsh braking; and collisions. Edit it like any other lesson to add stop lines, scripted faults or weather.

## Licensing

OpenStreetMap data is © OpenStreetMap contributors under the Open Database Licence (ODbL) 1.0. Imported maps carry an `attribution` field. Keep that attribution visible wherever the maps or screenshots are shown. A map you derive from OSM and share must also be offered under the ODbL. SRTM elevation is public domain (NASA/USGS). The shipped tile came from the AWS Terrain Tiles open dataset (https://registry.opendata.aws/terrain-tiles/).
