#!/usr/bin/env python3
"""Download OpenStreetMap roads and water for a box from the Overture Maps open data mirror and
write them as an ordinary OpenStreetMap XML file (.osm) that ids_roadimport and Road Studio read.

Why: openstreetmap.org, Overpass and Geofabrik are not reachable from every network (the build
servers used for IDS cannot reach them). Overture Maps publishes the OpenStreetMap road network and
water features, updated monthly, as GeoParquet files on a public Amazon S3 bucket. Each road keeps
its OpenStreetMap way id, class, name, surface, one-way rule, speed limit and bridge flags.

    pip install pyarrow shapely
    python tools/fetch_overture.py --bbox 13.158,11.836,13.174,11.852 --out data/maps/osm/borno_maiduguri_ngadda.osm

--bbox is WEST,SOUTH,EAST,NORTH in degrees. Roads are clipped to the box plus --margin-m.
Data: (c) OpenStreetMap contributors, ODbL 1.0, distributed by the Overture Maps Foundation.
"""
import argparse, math, sys, xml.sax.saxutils as su

RELEASE = "2026-11-18.0"
BUCKET = "overturemaps-us-west-2/release/{rel}/theme={theme}"

# Overture road class -> OSM highway tag
HIGHWAY = {"motorway", "trunk", "primary", "secondary", "tertiary", "residential", "living_street",
           "unclassified", "service", "pedestrian", "footway", "steps", "path", "track", "cycleway",
           "bridleway"}
WATER_LINES = {"river": "river", "stream": "stream", "canal": "canal", "drain": "drain", "ditch": "ditch"}


def fetch(theme, bbox, release):
    import pyarrow as pa, pyarrow.compute as pc, pyarrow.fs as fs, pyarrow.parquet as pq
    import concurrent.futures as cf
    W, S, E, N = bbox
    s3 = fs.S3FileSystem(anonymous=True, region="us-west-2")
    root = BUCKET.format(rel=release, theme=theme)
    files = [i.path for i in s3.get_file_info(fs.FileSelector(root)) if i.type == fs.FileType.File]

    def one(path):
        f = pq.ParquetFile(path, filesystem=s3)
        md = f.metadata
        idx = {md.schema.column(i).path: i for i in range(md.num_columns)}
        groups = []
        for r in range(md.num_row_groups):
            rg = md.row_group(r)
            st = lambda c: rg.column(idx[c]).statistics
            try:
                if st("bbox.xmin").min <= E and st("bbox.xmax").max >= W and st("bbox.ymin").min <= N and st("bbox.ymax").max >= S:
                    groups.append(r)
            except (KeyError, AttributeError):
                groups.append(r)
        if not groups:
            return None
        t = f.read_row_groups(groups)
        b = t.column("bbox").combine_chunks()
        m = pc.and_(pc.and_(pc.less_equal(b.field("xmin"), E), pc.greater_equal(b.field("xmax"), W)),
                    pc.and_(pc.less_equal(b.field("ymin"), N), pc.greater_equal(b.field("ymax"), S)))
        t = t.filter(m)
        return t if t.num_rows else None

    with cf.ThreadPoolExecutor(16) as ex:
        parts = [t for t in ex.map(one, files) if t is not None]
    if not parts:
        return []
    return pa.concat_tables(parts, promote_options="default").to_pylist()


def osm_way_id(rec):
    for s in rec.get("sources") or []:
        rid = s.get("record_id") or ""
        if rid.startswith("w"):
            try:
                return int(rid[1:].split("@")[0])
            except ValueError:
                pass
    return None


def ranges(rules, value_key):
    """[(a, b, value)] from Overture 'between' rules (whole segment when between is null)."""
    out = []
    for r in rules or []:
        b = r.get("between") or [0.0, 1.0]
        out.append((b[0], b[1], r.get(value_key)))
    return out


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--bbox", required=True, help="WEST,SOUTH,EAST,NORTH in degrees")
    ap.add_argument("--out", required=True)
    ap.add_argument("--margin-m", type=float, default=150.0, help="keep roads this far outside the box")
    ap.add_argument("--water-margin-m", type=float, default=1500.0, help="keep rivers/streams this far outside the box (flood model)")
    ap.add_argument("--water-only", action="store_true", help="only the water features (to add a flood-model layer to an existing map)")
    ap.add_argument("--release", default=RELEASE)
    a = ap.parse_args()
    import shapely
    from shapely.geometry import box
    from shapely.ops import substring

    W, S, E, N = map(float, a.bbox.split(","))
    lat = 0.5 * (S + N)
    dlat = lambda m: m / 110574.0
    dlon = lambda m: m / (111320.0 * math.cos(math.radians(lat)))
    rbox = box(W - dlon(a.margin_m), S - dlat(a.margin_m), E + dlon(a.margin_m), N + dlat(a.margin_m))
    wbox = box(W - dlon(a.water_margin_m), S - dlat(a.water_margin_m), E + dlon(a.water_margin_m), N + dlat(a.water_margin_m))

    nodes = {}          # (lon, lat) rounded -> id
    ways = []           # (id, [node ids], {tags})
    used_ids = set()
    next_id = [9_000_000_000]

    def node(x, y):
        k = (round(x, 7), round(y, 7))
        if k not in nodes:
            nodes[k] = len(nodes) + 1
        return nodes[k]

    orig = {}           # generated way id -> OpenStreetMap way id

    def new_way_id(pref):
        next_id[0] += 1
        if pref is not None:
            orig[next_id[0]] = pref
        return next_id[0]

    def add_lines(geom, tags, pref_id):
        geoms = [geom] if geom.geom_type == "LineString" else list(getattr(geom, "geoms", []))
        for g in geoms:
            if g.geom_type != "LineString" or len(g.coords) < 2:
                continue
            nd = []
            for x, y in g.coords:
                n = node(x, y)
                if not nd or nd[-1] != n:
                    nd.append(n)
            if len(nd) >= 2:
                ways.append((new_way_id(pref_id), nd, tags))

    # ---- roads
    segs = [] if a.water_only else fetch("transportation/type=segment", rbox.bounds, a.release)
    nroads = 0
    for r in segs:
        if r.get("subtype") != "road":
            continue
        cls = r.get("class")
        if cls not in HIGHWAY:
            continue
        g = shapely.from_wkb(r["geometry"])
        tags = {"highway": cls}
        if r.get("subclass") == "link" and cls in ("motorway", "trunk", "primary", "secondary", "tertiary"):
            tags["highway"] = cls + "_link"
        nm = (r.get("names") or {}).get("primary")
        if nm:
            tags["name"] = nm
        # surface: longest covered value
        surf = {}
        for s0, s1, v in ranges(r.get("road_surface"), "value"):
            if v and v != "unknown":
                surf[v] = surf.get(v, 0) + (s1 - s0)
        if surf:
            tags["surface"] = max(surf, key=surf.get)
        # one-way: travel against the geometry denied for everyone
        for ar in r.get("access_restrictions") or []:
            when = ar.get("when") or {}
            if ar.get("access_type") == "denied" and when.get("heading") == "backward" and not when.get("mode") and not ar.get("between"):
                tags["oneway"] = "yes"
        for sl in r.get("speed_limits") or []:
            mx = sl.get("max_speed") or {}
            if mx.get("value") and not sl.get("when") and not sl.get("between"):
                tags["maxspeed"] = str(int(mx["value"])) + ("" if mx.get("unit") == "km/h" else " mph")
        # bridges / tunnels: split the segment where the flag applies
        cuts = {0.0, 1.0}
        flags = []
        for f0, f1, vals in ranges(r.get("road_flags"), "values"):
            vals = vals or []
            if "is_bridge" in vals or "is_tunnel" in vals:
                flags.append((f0, f1, "bridge" if "is_bridge" in vals else "tunnel"))
                cuts.update((f0, f1))
        cuts = sorted(cuts)
        pref = osm_way_id(r)
        for c0, c1 in zip(cuts, cuts[1:]):
            if c1 - c0 < 1e-6:
                continue
            piece = substring(g, c0, c1, normalized=True) if (c0, c1) != (0.0, 1.0) else g
            t = dict(tags)
            for f0, f1, kind in flags:
                if f0 <= c0 + 1e-9 and c1 <= f1 + 1e-9:
                    t[kind] = "yes"
                    t["layer"] = "1" if kind == "bridge" else "-1"
            clipped = piece.intersection(rbox)
            if clipped.is_empty:
                continue
            add_lines(clipped, t, pref if (c0, c1) == (0.0, 1.0) else None)
            nroads += 1

    # ---- water (for the seasonal flood model): rivers/streams as lines; water areas, wetlands and sand as outlines
    nwater = 0
    for theme in ("base/type=water", "base/type=land"):
        for r in fetch(theme, wbox.bounds, a.release):
            st, cl = r.get("subtype"), r.get("class")
            g = shapely.from_wkb(r["geometry"])
            tags = {}
            if theme.endswith("water"):
                if st in ("human_made",) or cl in ("swimming_pool", "fountain", "wastewater"):
                    continue
                if g.geom_type in ("LineString", "MultiLineString"):
                    tags["waterway"] = WATER_LINES.get(cl, WATER_LINES.get(st, "stream"))
                else:
                    tags["natural"] = "water"
                    if st in ("river", "lake", "pond", "reservoir", "canal", "stream", "lagoon"):
                        tags["water"] = st
            else:
                if st == "sand" or cl in ("sand", "dune"):
                    tags["natural"] = "sand"
                elif st == "wetland" or cl in ("wetland", "swamp", "marsh", "mangrove", "bog"):
                    tags["natural"] = "wetland"
                    if cl and cl != "wetland":
                        tags["wetland"] = cl
                else:
                    continue
            if r.get("is_intermittent"):
                tags["intermittent"] = "yes"
            nm = (r.get("names") or {}).get("primary")
            if nm:
                tags["name"] = nm
            if g.geom_type in ("Polygon", "MultiPolygon"):
                g = g.boundary
            clipped = g.intersection(wbox)
            if clipped.is_empty:
                continue
            add_lines(clipped, tags, osm_way_id(r))
            nwater += 1

    # Overture splits each OpenStreetMap way at every junction; join the pieces of a way back together
    # (same OSM id and tags, end of one = start of the next) so the file matches the original data.
    groups, order = {}, []
    for wid, nd, tags in ways:
        key = (orig.get(wid, wid), tuple(sorted(tags.items())))
        if key not in groups:
            groups[key] = []
            order.append(key)
        groups[key].append(list(nd))
    merged = []
    for key in order:
        pieces = groups[key]
        changed = True
        while changed and len(pieces) > 1:
            changed = False
            for i in range(len(pieces)):
                for j in range(len(pieces)):
                    if i != j and pieces[i][-1] == pieces[j][0] and pieces[i][0] != pieces[j][-1]:
                        pieces[i] = pieces[i] + pieces[j][1:]
                        del pieces[j]
                        changed = True
                        break
                if changed:
                    break
        oid = key[0]
        for k, nd in enumerate(pieces):
            merged.append((oid if k == 0 and oid < 9_000_000_000 else new_way_id(None), nd, dict(key[1])))
    ways = merged

    with open(a.out, "w", encoding="utf-8") as f:
        f.write('<?xml version="1.0" encoding="UTF-8"?>\n')
        f.write('<osm version="0.6" generator="ids fetch_overture.py (Overture Maps %s)" copyright="OpenStreetMap and contributors" '
                'attribution="http://www.openstreetmap.org/copyright" license="http://opendatacommons.org/licenses/odbl/1-0/">\n' % a.release)
        f.write(' <bounds minlat="%.7f" minlon="%.7f" maxlat="%.7f" maxlon="%.7f"/>\n' % (S, W, N, E))
        for (x, y), i in nodes.items():
            f.write(' <node id="%d" visible="true" version="1" lat="%.7f" lon="%.7f"/>\n' % (i, y, x))
        for wid, nd, tags in ways:
            f.write(' <way id="%d" visible="true" version="1">\n' % wid)
            for n in nd:
                f.write('  <nd ref="%d"/>\n' % n)
            for k, v in sorted(tags.items()):
                f.write('  <tag k=%s v=%s/>\n' % (su.quoteattr(k), su.quoteattr(v)))
            f.write(' </way>\n')
        f.write('</osm>\n')
    print("wrote %s: %d road pieces, %d water features, %d nodes, %d ways" % (a.out, nroads, nwater, len(nodes), len(ways)))


if __name__ == "__main__":
    sys.exit(main())
