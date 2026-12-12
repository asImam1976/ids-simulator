# Seasons: Sahel dry season, rainy season and river floods

Any lesson can now run in the **dry season** or the **rainy season**, and a map with river data can
**flood**. The season changes what unsealed roads and open ground are made of. A flood puts water on
the low parts of the road network, and the vehicle wades through it with the same physics as a ford
(buoyancy, drag, bow wave, drowned engine, wet brakes; see [OFFROAD.md](OFFROAD.md)).

![Ngadda river flood in central Maiduguri, DICON Ezugwu MRAP at walking pace](images/seasons_maiduguri_flood.png)

## 1. New maps

All three are real OpenStreetMap roads and water features with SRTM elevation. Nothing was drawn by hand.

| Map | Area | What it is for | Route lesson | Seasonal lesson |
|---|---|---|---|---|
| `borno_maiduguri_ngadda` | Central Maiduguri where the Ngadda river crosses the city (11.836–11.852 N, 13.158–13.174 E, about 2 × 2 km) | River flooding (the September 2024 Alau dam flood hit this area), harmattan | `route_borno_maiduguri_ngadda` (2361 m, 100) | `season_maiduguri_ngadda_flood`: Ezugwu MRAP, flood stage 0.8 m (100) |
| `borno_gubio` | Gubio town, northern Borno Sahel (12.489–12.505 N, 12.773–12.789 E) | Deep sand: 814 of 1146 road strips are unpaved | `route_borno_gubio` (1140 m, 100) | `season_gubio_dry_sand`: Hilux, dry season and harmattan (100) |
| `bayelsa_yenagoa_epie` | Yenagoa beside Epie Creek, Niger Delta (4.922–4.938 N, 6.282–6.298 E) | Creek flooding, clay mud | `route_bayelsa_yenagoa_epie` (2209 m, 100) | `season_yenagoa_rainy_flood`: Hilux, rain, flood stage 0.3 m (97: the reference driver does not dry its brakes) |

The figures in brackets are the reference driver's scores (`ids_headless --auto`).

**Where the data came from.** openstreetmap.org and Overpass are blocked from the build servers, so
these areas were downloaded with the new `tools/fetch_overture.py`. It reads the Overture Maps
monthly release (release 2026-11-18.0) from its public Amazon S3 bucket. Overture redistributes the
OpenStreetMap road network and water features under the same ODbL licence. The script writes an
ordinary `.osm` file with the original OpenStreetMap way ids, classes, names, surfaces, one-way rules,
speed limits and bridges. Those files are `data/maps/osm/borno_maiduguri_ngadda.osm`,
`borno_gubio.osm` and `bayelsa_yenagoa_epie.osm`. A normal export from openstreetmap.org works just as
well.

```
pip install pyarrow shapely
python tools/fetch_overture.py --bbox 13.158,11.836,13.174,11.852 --out data/maps/osm/borno_maiduguri_ngadda.osm
build/ids_roadimport map data/maps/osm/borno_maiduguri_ngadda.osm data/maps/borno_maiduguri_ngadda.json \
    --data data --srtm N11E013.hgt --soil sand --name "Borno: Maiduguri, Ngadda river (OpenStreetMap + SRTM)"
```

**Existing maps.** River data was added to eight maps from the earlier batch: Maiduguri city centre,
Monguno, Damasak, Baga, Warri, Port Harcourt, Makurdi and New Bussa. Their roads were not changed.
Their water sources are in `data/maps/osm/water/`. The Baga map has no water features close enough to
its roads, so it does not flood.

## 2. Soil types

Each map has a `"soil"`. It decides what the seasons do to its unsealed roads (OSM
`surface=unpaved/gravel/dirt/ground`, and `highway=track`) and to the open ground.

| Soil | Maps | Dry season | Rainy season |
|---|---|---|---|
| `sand` | Gubio, Maiduguri (both maps), Monguno, Damasak | Dirt, gravel and grass become **loose sand** (high rolling resistance and sinkage; lower tyre pressure helps) | **Wet sand**, which is firmer (half the sinkage) |
| `clay` | Yenagoa, Warri, Port Harcourt | Hard dirt (no change) | Dirt and open ground become **mud**. Gravel stays gravel. |
| `laterite` (default) | All other maps | No change | Dirt becomes **mud** |

In the rainy season the ground is soaked, so unsealed surfaces stay wet between showers. Tarred roads
are wet only while it rains, as before.

The soil assignments are **provisional**. They follow the broad soil zones of Nigeria: aeolian sands
of the Chad Basin in northern Borno, and hydromorphic alluvial clays in the Niger Delta. They are not
from a survey of each town, so the school should confirm them. To change one, run
`ids_roadimport soil data/maps/NAME.json sand|clay|laterite`.

## 3. The flood model

A flood **stage** is given in metres above the river's water line. Where the water lies comes from the
map's real data:

1. **Water features** from OpenStreetMap: rivers, streams, canals, drains, lakes, ponds and wetlands
   within 1.5 km (2.5 km for the older maps). At import, each one is sampled every 25 m. Each sample
   gets the height of its **water line**, which is the lowest smoothed SRTM ground within 100 m. These
   are the same 150 m-smoothed heights the roads use, so the two can be compared. They are stored as
   the map's `"drainage"` block.
2. **Height above nearest drainage (HAND).** In the simulator, a point's HAND is its ground height
   minus the water line of the nearest water feature. HAND is a standard flood-mapping index (Rennó et
   al. 2008; Nobre et al. 2011).
3. A stage of **S** metres puts **S − HAND** metres of water on every point whose HAND is below S.

The flood is modelled along the road corridors only (up to 15 m from a road edge), because only the
roads carry real heights. The open ground between roads is a flat stand-in.

How much of each map's lane length is under water at each stage (`ids_roadimport info`):

| Map | 0.5 m | 1 m | 2 m | 3 m |
|---|---|---|---|---|
| Yenagoa, Epie Creek | 16 % | 29 % | 48 % | 65 % |
| Warri | 26 % | 39 % | 66 % | 83 % |
| Monguno | 2 % | 11 % | 44 % | 73 % |
| Damasak | 5 % | 12 % | 29 % | 39 % |
| Maiduguri, Ngadda river | 1 % | 5 % | 22 % | 38 % |
| Maiduguri city centre | 0 % | 1 % | 4 % | 10 % |
| Makurdi | 2 % | 4 % | 10 % | 19 % |
| Port Harcourt | 1 % | 4 % | 10 % | 15 % |
| Gubio | 0 % | 0 % | 4 % | 7 % |
| New Bussa | 0 % | 1 % | 2 % | 6 % |

**Limits. Read before using a flood for assessment.**
* This is a **model**, not an observed flood extent. SRTM has 30 m cells and several metres of noise
  from trees and roofs. That noise is worst in the forested Delta, where some road points come out
  slightly *below* the creek's water line. The stages to use for a given place should be checked
  against real flood reports or satellite flood maps (for example the Copernicus EMS and UNOSAT maps of
  the 2024 Maiduguri and 2022 Bayelsa floods) before the drives are used for assessment.
* The water is still: there is no current pushing the vehicle sideways.
* The rule for flood crossings is the same `water_crossing` rule as fords. All its thresholds are
  placeholders for the school to set: 8 km/h, no stopping in the water, dry the brakes within 100 m.

## 4. Using it

**Lesson file.** Use the `environment` block:

```json
"environment": { "season": "rainy", "preset": "rain", "flood_m": 0.3, "time": "16:00" }
```

**Instructor station.** The WEATHER AND LIGHT panel has two new rows:
* **Season**: None, Dry or Rainy.
* **Flood cm**: a number box and a **Flood** button that toggles the flood on and off.

**Commands.** These work over UDP, from `tools/instructor.py`, and with `--weather` on the headless
station and the viewer. They are recorded, so a replay matches.

```
season dry | season rainy | season none
flood 0.6                       # stage in metres, 0 = no flood (0 to 5)
weather rainy_season rain flood 0.5
weather dry_season harmattan
```

**Scenario Editor.** `dry_season` and `rainy_season` are in the Weather list.

**What the trainee sees.** Sand, mud and wet ground take their own colours, and the colours change
when the instructor changes the season. Flood water is drawn as a muddy, reflective surface up to
320 m around the camera.

**Reference driver and AI traffic.** The reference driver now slows gently to walking pace before
water it can see ahead, and holds that pace through the water. A launch that drags (sand, mud) gets
more revs after 3 s. On soft ground it holds a low gear until the vehicle is moving, and it eases off
the throttle when the driven wheels spin. AI traffic drives 20 % slower while a map is flooded.

## 5. What was checked

* `ids_season_tests` (68 checks): the settings and commands; what each soil becomes in each season;
  the HAND model on a test map; the drainage layer built from an OSM file with the shipped SRTM tile;
  soils, drainage and flood exposure on six real maps; the Ngadda river and Epie Creek being present;
  and the three seasonal lessons passing with the reference driver.
* All 22 test programs pass.
* On the Gubio sand, the Hilux (then simulated in 2H only; now 4H, see [FOURWD.md](FOURWD.md)) and the Prado finish the route at 25 km/h. The MRAPs
  are too wide for Gubio's 3 m sand streets and leave their lane. At flood stage 1.0 m on the Ngadda
  route, the Hilux's engine drowns, while the Ezugwu MRAP gets through. The lesson uses 0.8 m because
  the MRAP's 0.8 m fording depth is a class placeholder.

## 6. Open items

* The school should confirm the soil types and calibrate the flood stages against real events.
* Road Studio does not yet keep water features, so maps rebuilt there have no flood layer. Use
  `ids_roadimport drainage MAP.json WATER.osm --srtm TILE.hgt` to add one.
* (Done: the Hilux now has a 2H/4H/4L selector, see [FOURWD.md](FOURWD.md). The Gubio lesson's
  reference driver uses 4H and the lesson scores driving the sand in 2H.)
* SRTM tiles are not committed (about 25 MB each). Download them as described in [ROADS.md](ROADS.md).
