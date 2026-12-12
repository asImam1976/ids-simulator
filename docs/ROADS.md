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

## Shipped Abuja and Lagos routes

Both maps are built from real OpenStreetMap exports that the training team downloaded from openstreetmap.org (about 1 km square each, plus the full length of every road that crosses the box). Elevation comes from SRTM 1 arc-second tiles (AWS Terrain Tiles), averaged over 150 m as for Kaduna.

**Abuja, Wuse 2** (`data/maps/abuja_wuse2.json`, source `data/maps/osm/abuja_wuse2.osm`, bounds 9.0760–9.0850 N, 7.4660–7.4760 E). Aminu Kano Crescent (dual carriageway), Ahmadu Bello Way and Kashim Ibrahim Way (dual carriageways), and the Wuse 2 side streets: Monrovia, Embu, Dar es Salaam, Oda, Agadez and Alexandria. It includes 7 traffic-signal groups. Roads range from 463 m to 506 m above sea level.

**Lagos, Ikeja** (`data/maps/lagos_ikeja_allen.json`, source `data/maps/osm/lagos_ikeja_allen.osm`, bounds 6.5960–6.6050 N, 3.3500–3.3600 E). Allen Avenue and Toyin Street (both dual carriageways), the Allen roundabout signals, and the residential streets of Ikeja east of Allen Avenue. Roads range from 8 m to 40 m above sea level.

| Lesson | Route | Vehicle |
|---|---|---|
| `route_abuja_aminu_kano` | Aminu Kano Crescent north-east, then right into Monrovia Street. About 910 m. | Hilux |
| `route_abuja_embu_oda` | Embu Street onto Aminu Kano Crescent, across Ahmadu Bello Way, then Dar es Salaam Street to Oda Crescent. About 990 m with several junction turns. | Hiace |
| `route_abuja_ahmadu_bello_south` | Ahmadu Bello Way south-east through the Kashim Ibrahim Way junction (80 km/h). About 1.0 km. | TATA LPT 1618 |
| `route_lagos_adeboye_solanke` | Allen Avenue, then right into Adeboye Solanke Avenue and Dotun JolaOsho Close. About 720 m. | Hilux |
| `route_lagos_toyin_allen` | Toyin Street east, through the Allen roundabout signals, then the full length of Allen Avenue north-west. About 2.0 km. | Hiace |
| `route_lagos_allen_ogundana` | Allen Avenue north-west, then right into Ogundana Street. About 990 m. | Coaster |

The reference driver passes all six with `ids_headless --auto` (scores 97 to 100). `ids_roadnet_tests` checks five of them. Speed limits come from the defaults table because these OSM ways have no `maxspeed` tags, so the dual carriageways are 80 km/h and the side streets 50 km/h. Confirm them before you use these routes for assessment.

Known limits of these maps:
* In Abuja, the west end of Aminu Kano Crescent, where its south-west carriageway meets Ahmadu Bello Way, makes the reference driver leave its lane. No shipped route uses that turn.
* Turns across the median of Allen Avenue are only possible where OSM joins the side street to both carriageways.
* The SRTM tiles used (`N09E007.hgt`, `N06E003.hgt`) are not in the repository, because the heights are already stored in the maps. To re-import or edit these maps in the Road Studio with heights, download the tile from `https://elevation-tiles-prod.s3.amazonaws.com/skadi/N09/N09E007.hgt.gz` (or `N06/N06E003`), unzip it and put it in `data/elevation/`.

## More Nigerian areas

31 more maps were built from OpenStreetMap exports the training team downloaded for barracks towns and operation areas (about 1 km boxes). Each source file in `data/maps/osm/` keeps only the roads, clipped to 1 km around the export box, so the maps stay small. Elevation is from SRTM, as above. Every map has a title in the form *State: town*.

Each map with enough connected roads has one Hilux route lesson, made with `ids_roadimport route` between two points on the network and passed by the reference driver (`ids_headless --auto`). Most of these OSM roads have no names or speed limits, so the defaults table applies. Treat the routes as starting points: an instructor can draw better ones in the Road Studio *Route* tab.

| Lesson | Map | Length | Reference driver |
|---|---|---|---|
| `route_abuja_asokoro` | Abuja: Asokoro | 1735 m | 100 |
| `route_kaduna_jaji` | Kaduna: Jaji | 1138 m | 100 |
| `route_zaria_sabon_gari` | Zaria: Sabon Gari | 1339 m | 100 |
| `route_adamawa_madagali` | Adamawa: Madagali | 1050 m | 97 |
| `route_adamawa_michika` | Adamawa: Michika | 697 m | 100 |
| `route_borno_gwoza` | Borno: Gwoza | 1361 m | 100 |
| `route_borno_maiduguri` | Borno: Maiduguri city centre | 1322 m | 100 |
| `route_borno_konduga` | Borno: Konduga | 1494 m | 100 |
| `route_borno_dikwa` | Borno: Dikwa | 851 m | 100 |
| `route_borno_monguno` | Borno: Monguno | 1189 m | 100 |
| `route_borno_damasak` | Borno: Damasak | 645 m | 100 |
| `route_borno_biu` | Borno: Biu | 869 m | 97 |
| `route_zamfara_gusau` | Zamfara: Gusau | 1215 m | 100 |
| `route_zamfara_tsafe` | Zamfara: Tsafe | 900 m | 100 |
| `route_kaduna_birnin_gwari` | Kaduna: Birnin Gwari | 1036 m | 97 |
| `route_katsina_kankara` | Katsina: Kankara | 779 m | 100 |
| `route_katsina_faskari` | Katsina: Faskari | 916 m | 100 |
| `route_sokoto_sabon_birni` | Sokoto: Sabon Birni | 413 m | 100 |
| `route_plateau_bokkos` | Plateau: Bokkos | 655 m | 100 |
| `route_benue_makurdi` | Benue: Makurdi | 1384 m | 100 |
| `route_niger_new_bussa` | Niger: New Bussa (Kainji) | 1200 m | 100 |
| `route_imo_orlu` | Imo: Orlu | 1383 m | 100 |
| `route_imo_okigwe` | Imo: Okigwe | 791 m | 100 |
| `route_anambra_ihiala` | Anambra: Ihiala | 1758 m | 97 |
| `route_rivers_port_harcourt` | Rivers: Port Harcourt Old GRA | 2199 m | 100 |
| `route_delta_warri` | Delta: Warri | 1276 m | 100 |

Maps with no route lesson yet (drivable in free drive and in the Road Studio):

* `abuja_kugbo_expressway`: Abuja: Kugbo, Abuja-Keffi Expressway, the reference driver could not finish any route in the estate streets; the expressway itself has no turn within the box.
* `borno_baga`: Borno: Baga, only 18 short roads mapped.
* `yobe_buni_yadi`: Yobe: Buni Yadi, no route between mapped roads could be planned.
* `plateau_jos`: Plateau: Jos city centre, few connected roads inside the box.
* `anambra_nnewi`: Anambra: Nnewi, the reference driver could not finish any route (steep, 74 m of relief).

Notes on the exports:
* The box meant for Mogadishu Cantonment covers Kugbo on the Abuja–Keffi Expressway instead, and the box meant for Depot NA Zaria covers Sabon Gari. Neither barracks is inside its box.
* No export for Bama was received, and the Gusau export arrived twice.
* Kaduna–Abuja highway (Katari, Rijana), Agatu, Mariga and Gbaramatu were not exported.
* The SRTM tiles for these areas are not in the repository (about 25 MB each). Download them as described above if you re-import a map.

## Seasonal maps (Maiduguri Ngadda river, Gubio, Yenagoa)

Three more maps carry river data for the flood model and a soil type for the seasons: `borno_maiduguri_ngadda`, `borno_gubio` and `bayelsa_yenagoa_epie`, with route lessons `route_borno_maiduguri_ngadda` (2361 m), `route_borno_gubio` (1140 m) and `route_bayelsa_yenagoa_epie` (2209 m), all 100 with the reference driver. They were downloaded with `tools/fetch_overture.py`, which reads the OpenStreetMap roads and water that Overture Maps redistributes on a public S3 bucket. Use it when openstreetmap.org is not reachable. Eight older maps also got river data. See [SEASONS.md](SEASONS.md).

Map commands for the seasons:

```
ids_roadimport map IN.osm OUT.json --srtm TILE.hgt --soil sand|clay|laterite   # rivers become the "drainage" layer
ids_roadimport drainage MAP.json WATER.osm --srtm TILE.hgt                      # add river data to an existing map
ids_roadimport soil MAP.json clay                                               # set the soil type
python tools/fetch_overture.py --bbox W,S,E,N --out area.osm [--water-only]
```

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
