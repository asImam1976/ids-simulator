#!/usr/bin/env python3
"""Download OpenStreetMap roads for a bounding box (Overpass API) as an .osm file for ids_roadimport.

Run this on a machine with internet access. Standard library only.

  python tools/fetch_osm.py --bbox SOUTH,WEST,NORTH,EAST --out data/maps/osm/area.osm
  python tools/fetch_osm.py --center LAT,LON --radius-km 3 --out data/maps/osm/area.osm

Then:  ids_roadimport map data/maps/osm/area.osm data/maps/area.json --data data

Data (c) OpenStreetMap contributors, ODbL 1.0 - keep the attribution with any map you build.
Please keep requests small (a few km across) and occasional: the public Overpass servers are shared.
"""
import argparse
import math
import sys
import urllib.parse
import urllib.request

ENDPOINT = "https://overpass-api.de/api/interpreter"


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    g = ap.add_mutually_exclusive_group(required=True)
    g.add_argument("--bbox", help="SOUTH,WEST,NORTH,EAST in degrees")
    g.add_argument("--center", help="LAT,LON in degrees")
    ap.add_argument("--radius-km", type=float, default=2.0, help="half-size of the box around --center (default 2)")
    ap.add_argument("--out", required=True, help="output .osm file")
    ap.add_argument("--endpoint", default=ENDPOINT)
    a = ap.parse_args()
    if a.bbox:
        s, w, n, e = (float(v) for v in a.bbox.split(","))
    else:
        lat, lon = (float(v) for v in a.center.split(","))
        dlat = a.radius_km / 110.574
        dlon = a.radius_km / (111.320 * math.cos(math.radians(lat)))
        s, w, n, e = lat - dlat, lon - dlon, lat + dlat, lon + dlon
    if (n - s) * (e - w) > 0.25:
        sys.exit("bounding box is very large; split it into smaller areas")
    q = f"""[out:xml][timeout:120];
(
  way["highway"~"^(motorway|trunk|primary|secondary|tertiary|unclassified|residential|living_street|service|track|road)(_link)?$"]({s},{w},{n},{e});
);
(._;>;);
out body;"""
    data = urllib.parse.urlencode({"data": q}).encode()
    req = urllib.request.Request(a.endpoint, data=data, headers={"User-Agent": "ids-roadimport/0.1"})
    with urllib.request.urlopen(req, timeout=180) as r:
        body = r.read()
    # Overpass omits <bounds> for this query form; add it so the importer centres the projection.
    text = body.decode("utf-8")
    marker = text.find(">", text.find("<osm")) + 1
    text = text[:marker] + f'\n  <bounds minlat="{s:.7f}" minlon="{w:.7f}" maxlat="{n:.7f}" maxlon="{e:.7f}"/>' + text[marker:]
    with open(a.out, "w", encoding="utf-8") as f:
        f.write(text)
    print(f"wrote {a.out} ({len(text) // 1024} KB). Road data (c) OpenStreetMap contributors, ODbL 1.0")


if __name__ == "__main__":
    main()
