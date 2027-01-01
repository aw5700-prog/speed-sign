#!/usr/bin/env python3
"""Build map.bin + manifest.txt for the speed sign.

  python build_map.py --nsw speed_zones.geojson --schools schoolzones.zip --osm australia-latest.osm.pbf --out dist

Every input is optional, so one source can be built on its own. Format is described in docs/FORMAT.md.
Contains data from Transport for NSW (CC BY 4.0, modified) and OpenStreetMap contributors (ODbL).
"""
import argparse, datetime as dt, hashlib, json, math, os, re, struct, sys, zipfile
from collections import Counter

CELL = 10000                 # cell size, micro-degrees (about 1 km)
PAD = 700                    # each cell also holds lines up to ~70 m outside it, so the sign reads ONE cell
LAT0, LON0, NCOL = -45_000_000, 110_000_000, 4600
MAX_PER_CELL = 3000          # must match MAX_RECS in firmware/src/mapfile.h
EPOCH = dt.date(1970, 1, 1)

# record flags (match firmware/src/mapfile.h)
F_ONEWAY, F_SCHOOL, F_OSM, F_VARIABLE, F_ASSUMED = 1, 2, 4, 8, 16
TZ = {"SYD": 0, "BNE": 1, "ADL": 2, "DRW": 3, "PER": 4}
CALS = ["NSW_E", "NSW_W", "QLD"]
CAL_UNKNOWN = 255
NSW_BASE = {"Default", "Ordinary Permanent", "High Pedestrian", "Shared", "Local Traffic", "Variable", "Toll Plaza"}
NSW_IGNORE = {"School Bus", "Wet Weather", "Truck & Bus", "Truck & bus"}
STD = (480, 570, 870, 960)   # 8:00-9:30, 14:30-16:00

# Default area taken from OpenStreetMap: south-east Queensland (S, W, N, E).
DEFAULT_OSM_BBOX = "-29.3,151.5,-26.0,153.7"
ROADS = {"motorway", "trunk", "primary", "secondary", "tertiary", "unclassified", "residential", "living_street",
         "motorway_link", "trunk_link", "primary_link", "secondary_link", "tertiary_link"}


def simplify(pts, tol_m=1.0):
    """Douglas-Peucker on (lat, lon) micro-degrees."""
    if len(pts) < 3:
        return pts
    ky = 0.1111
    kx = 0.1113 * math.cos(math.radians(pts[0][0] / 1e6))
    keep = {0, len(pts) - 1}
    stack = [(0, len(pts) - 1)]
    while stack:
        i, j = stack.pop()
        ay, ax = pts[i]
        dy, dx = (pts[j][0] - ay) * ky, (pts[j][1] - ax) * kx
        L2 = dx * dx + dy * dy
        best, k = tol_m, -1
        for m in range(i + 1, j):
            py, px = (pts[m][0] - ay) * ky, (pts[m][1] - ax) * kx
            t = max(0.0, min(1.0, (px * dx + py * dy) / L2)) if L2 else 0.0
            d = math.hypot(px - t * dx, py - t * dy)
            if d > best:
                best, k = d, m
        if k >= 0:
            keep.add(k)
            stack += [(i, k), (k, j)]
    return [pts[i] for i in sorted(keep)]


def clip(a, b, lo_y, lo_x, hi_y, hi_x):
    """Liang-Barsky. Points are (lat, lon). None if the segment misses the box."""
    t0, t1 = 0.0, 1.0
    dy, dx = b[0] - a[0], b[1] - a[1]
    for p, q in ((-dy, a[0] - lo_y), (dy, hi_y - a[0]), (-dx, a[1] - lo_x), (dx, hi_x - a[1])):
        if p == 0:
            if q < 0:
                return None
        else:
            r = q / p
            if p < 0:
                if r > t1: return None
                t0 = max(t0, r)
            else:
                if r < t0: return None
                t1 = min(t1, r)
    return (round(a[0] + t0 * dy), round(a[1] + t0 * dx)), (round(a[0] + t1 * dy), round(a[1] + t1 * dx))


class Map:
    def __init__(self):
        self.cells = {}
        self.scheds = [(CAL_UNKNOWN, 0, 0, 0, 0, 0, 0)]   # entry 0 = none
        self.sched_id = {}
        self.stats = Counter()

    def sched(self, cal, tz, times, caution=0):
        key = (cal, tz, caution, *times)
        if key not in self.sched_id:
            self.sched_id[key] = len(self.scheds)
            self.scheds.append(key)
        return self.sched_id[key]

    def line(self, pts, speed, flags, sched=0):
        """pts: [(lat, lon)] micro-degrees, in direction of travel."""
        pts = simplify(pts)
        for a, b in zip(pts, pts[1:]):
            if a == b:
                continue
            r0 = (min(a[0], b[0]) - PAD - LAT0) // CELL
            r1 = (max(a[0], b[0]) + PAD - LAT0) // CELL
            c0 = (min(a[1], b[1]) - PAD - LON0) // CELL
            c1 = (max(a[1], b[1]) + PAD - LON0) // CELL
            for r in range(r0, r1 + 1):
                y = LAT0 + r * CELL
                for c in range(c0, c1 + 1):
                    x = LON0 + c * CELL
                    s = clip(a, b, y - PAD, x - PAD, y + CELL + PAD, x + CELL + PAD)
                    if not s or s[0] == s[1]:
                        continue
                    cy, cx = y + CELL // 2, x + CELL // 2
                    rec = struct.pack("<hhhhBBH", s[0][0] - cy, s[0][1] - cx, s[1][0] - cy, s[1][1] - cx, speed, flags, sched)
                    self.cells.setdefault(r * NCOL + c, {})[rec] = None   # dict = ordered set
        self.stats["lines"] += 1

    def write(self, path, version, cals):
        # school calendars: one bit per day from base day, plus a "known" bitmap
        base = dt.date(2026, 12, 1)
        ndays = 800
        nb = (ndays + 7) // 8
        calbytes = b""
        for name in CALS:
            on, known = bytearray(nb), bytearray(nb)
            c = cals[name]
            cov = [dt.date.fromisoformat(x) for x in c["covers"]]
            terms = [[dt.date.fromisoformat(x) for x in t] for t in c["terms"]]
            hol = {dt.date.fromisoformat(x) for x in c["holidays"]}
            for i in range(ndays):
                d = base + dt.timedelta(i)
                if cov[0] <= d <= cov[1]:
                    known[i >> 3] |= 1 << (i & 7)
                    if d.weekday() < 5 and d not in hol and any(a <= d <= b for a, b in terms):
                        on[i >> 3] |= 1 << (i & 7)
            calbytes += bytes(on) + bytes(known)
        sched = b"".join(struct.pack("<BBBBHHHH", s[0], s[1], s[2], 0, *s[3:]) for s in self.scheds)
        if len(self.scheds) > 2000:
            raise SystemExit("GATE: more than 2000 different school schedules")
        keys = sorted(self.cells)
        worst = max((len(self.cells[k]) for k in keys), default=0)
        if worst > MAX_PER_CELL:
            raise SystemExit(f"GATE: a cell holds {worst} lines, the sign can take {MAX_PER_CELL}")
        sched_off = 64
        cal_off = sched_off + len(sched)
        index_off = (cal_off + len(calbytes) + 3) & ~3
        data_off = index_off + 12 * len(keys)
        size = data_off + 12 * sum(len(self.cells[k]) for k in keys)
        if size >= 2**32:
            raise SystemExit("GATE: file over 4 GB")
        head = struct.pack("<8sIIIIIIHHIH", b"SPDMAP1\0", version, size, len(keys), index_off, sched_off, cal_off,
                           len(self.scheds), len(CALS), (base - EPOCH).days, ndays).ljust(64, b"\0")
        with open(path, "wb") as f:
            f.write(head + sched + calbytes)
            f.write(b"\0" * (index_off - f.tell()))
            off = data_off
            for k in keys:
                n = len(self.cells[k])
                f.write(struct.pack("<III", k, off, n))
                off += 12 * n
            for k in keys:
                f.write(b"".join(self.cells[k]))
            assert f.tell() == size
        self.stats.update(cells=len(keys), busiest_cell=worst, bytes=size, schedules=len(self.scheds) - 1)


# ------------------------------------------------------------------ NSW
def parse_time(s, pm):
    m = re.fullmatch(r"\s*(\d{1,2})(?:[:.](\d{2}))?(?::\d{2})?\s*([AaPp][Mm])?\s*", str(s or ""))
    if not m:
        return None
    h, mi, ap = int(m[1]), int(m[2] or 0), (m[3] or "").lower()
    if ap == "pm" and h < 12 or (not ap and pm and h < 8):
        h += 12
    if ap == "am" and h == 12:
        h = 0
    return h * 60 + mi if h < 24 and mi < 60 else None


def load_schools(path):
    if not path:
        return []
    with zipfile.ZipFile(path) as z:
        name = [n for n in z.namelist() if n.lower().endswith(".json")]
        if len(name) != 1:
            raise SystemExit(f"GATE: expected one .json in {path}, found {name}")
        recs = json.loads(z.read(name[0]))
    return [r for r in recs if r.get("json_geometry")]


def micro(coords):
    return [(round(p[1] * 1e6), round(p[0] * 1e6)) for p in coords]


def add_nsw(m, features, schools):
    from shapely.geometry import shape, LineString
    from shapely.strtree import STRtree
    import ast
    polys, info = [], []
    for r in schools:
        g = r["json_geometry"]
        if isinstance(g, str):
            try: g = json.loads(g)
            except ValueError: g = ast.literal_eval(g)
        t = [parse_time(r.get(k), k.endswith("PM")) for k in ("START_TIME_AM", "END_TIME_AM", "START_TIME_PM", "END_TIME_PM")]
        if None in t or not (t[0] < t[1] <= t[2] < t[3]):
            m.stats["school_times_defaulted"] += 1
            t = STD
        west = r.get("LATE_OPENING_SCHOOL") == "Y"
        p = shape(g)
        polys.append(p)
        tz = TZ["ADL"] if west and p.centroid.x < 142.2 and -32.5 < p.centroid.y < -31.3 else TZ["SYD"]  # Broken Hill
        info.append(m.sched(CALS.index("NSW_W" if west else "NSW_E"), tz, t))
    tree = STRtree(polys) if polys else None
    std = m.sched(CALS.index("NSW_E"), TZ["SYD"], STD)
    lines = []
    for f in features:
        p, g = f.get("properties") or {}, f.get("geometry")
        typ = p.get("Type") or p.get("sz_type")
        if not g or typ in NSW_IGNORE:
            m.stats["nsw_skipped"] += 1
            continue
        sp = re.match(r"\s*(\d{1,3})", str(p.get("Speed") or p.get("sz_speed") or ""))
        sp = int(sp[1]) if sp else 0
        if (typ not in NSW_BASE and typ != "School") or not 5 <= sp <= 130:
            m.stats["nsw_unrecognised"] += 1
            continue
        flags = F_ONEWAY if p.get("Direction") == "One Way" else 0
        if typ == "Variable":
            flags |= F_VARIABLE
        for coords in [g["coordinates"]] if g["type"] == "LineString" else g["coordinates"]:
            if len(coords) < 2:
                continue
            sid = 0
            if typ == "School":
                flags |= F_SCHOOL
                sid = std
                if tree:
                    ls = LineString([c[:2] for c in coords])
                    i = tree.query_nearest(ls, max_distance=0.0006)
                    if len(i): sid = info[int(i[0])]
                    else: m.stats["school_line_without_zone"] += 1
                m.stats["nsw_school_lines"] += 1
            else:
                lines.append([c[:2] for c in coords])
            m.line(micro(coords), sp, flags, sid)
            m.stats["nsw_lines"] += 1
    return lines


# ------------------------------------------------------------------ OpenStreetMap
def state_of(lat, lon):
    """Rough, used only away from NSW data, to choose a time zone and school calendar."""
    if lon < 129: return "WA"
    if lat > -26 and lon < 138: return "NT"
    if lon < 141: return "SA"
    if lat > -29.3: return "QLD"
    if lat < -39.3: return "TAS"
    if -35.95 < lat < -35.1 and 148.7 < lon < 149.45: return "ACT"
    return "VIC"


STATE_TZ = {"NSW": "SYD", "VIC": "SYD", "TAS": "SYD", "ACT": "SYD", "QLD": "BNE", "SA": "ADL", "NT": "DRW", "WA": "PER"}
STATE_CAL = {"NSW": 0, "QLD": 2}


def parse_conditional(s):
    """'40 @ (Mo-Fr 07:00-09:00,14:00-16:00; PH off; SH off)' -> (40, (420,540,840,960), caution)"""
    m = re.match(r"\s*(\d{2,3})\s*@\s*(.*)", s or "")
    if not m:
        return None
    if re.search(r"children", m[2], re.I):
        return int(m[1]), (0, 0, 0, 0), 1
    if "SH off" not in m[2] and "PH off" not in m[2]:
        return None                       # not a school-day rule (night limits, wet weather, trucks...)
    w = [(int(a) * 60 + int(b), int(c) * 60 + int(d)) for a, b, c, d in re.findall(r"(\d{1,2}):(\d{2})\s*-\s*(\d{1,2}):(\d{2})", m[2])]
    if not 1 <= len(w) <= 2:
        return None
    if len(w) == 1:
        w.append((0, 0))
    return int(m[1]), (*w[0], *w[1]), 0


def osm_lines(tags, pts):
    """Yield (pts, speed, flags, conditional string) for one way."""
    hw = tags.get("highway")
    def num(v):
        r = re.fullmatch(r"\s*(\d{1,3})\s*", v or "")
        return int(r[1]) if r and 5 <= int(r[1]) <= 130 else 0
    flags = F_OSM
    if tags.get("maxspeed:variable") not in (None, "no"):
        flags |= F_VARIABLE
    both = num(tags.get("maxspeed"))
    fwd, back = num(tags.get("maxspeed:forward")) or both, num(tags.get("maxspeed:backward")) or both
    if not fwd and not back and hw in ("residential", "living_street"):
        fwd = back = 50 if hw == "residential" else 10
        flags |= F_ASSUMED                # built-up default, drawn with a grey ring
    ow = tags.get("oneway")
    if ow is None and (hw in ("motorway", "motorway_link") or tags.get("junction") in ("roundabout", "circular")):
        ow = "yes"
    cond = tags.get("maxspeed:conditional")
    if ow == "-1":
        yield pts[::-1], back, flags | F_ONEWAY, cond
    elif ow in ("yes", "1", "true"):
        yield pts, fwd, flags | F_ONEWAY, cond
    elif fwd != back:
        yield pts, fwd, flags | F_ONEWAY, cond
        yield pts[::-1], back, flags | F_ONEWAY, cond
    else:
        yield pts, fwd, flags, cond


def read_osm(path, bbox):
    import osmium
    s, w, n, e = bbox
    fp = osmium.FileProcessor(path, osmium.osm.NODE | osmium.osm.WAY).with_locations().with_filter(osmium.filter.EntityFilter(osmium.osm.WAY)).with_filter(osmium.filter.KeyFilter("highway"))
    for o in fp:
        if o.tags.get("highway") not in ROADS:
            continue
        try:
            pts = [(round(x.lat * 1e6), round(x.lon * 1e6)) for x in o.nodes if x.location.valid()]
        except osmium.InvalidLocationError:
            continue
        if len(pts) > 1 and any(s <= p[0] / 1e6 <= n and w <= p[1] / 1e6 <= e for p in pts):
            yield dict(o.tags), pts


def add_osm(m, ways, nsw_lines):
    from shapely import STRtree, points, linestrings
    import numpy as np
    K = math.cos(math.radians(-30))       # fixed scale: good enough for "is this near NSW data"
    ways = list(ways)
    near20, near300 = [False] * len(ways), [False] * len(ways)
    if nsw_lines and ways:
        tree = STRtree([linestrings([(x * K, y) for x, y in l]) for l in nsw_lines])
        mid = [w[1][len(w[1]) // 2 - 1: len(w[1]) // 2 + 1] for w in ways]
        mid = points(np.array([((a[1] + b[1]) / 2e6 * K, (a[0] + b[0]) / 2e6) for a, b in mid]))
        for dist, out in ((20 / 111000, near20), (300 / 111000, near300)):
            for i in tree.query_nearest(mid, max_distance=dist, all_matches=False)[0]:
                out[int(i)] = True
    for k, (tags, pts) in enumerate(ways):
        if near20[k]:                     # the official NSW line already covers this road
            m.stats["osm_replaced_by_nsw"] += 1
            continue
        st = "NSW" if near300[k] else state_of(pts[0][0] / 1e6, pts[0][1] / 1e6)
        for p, sp, fl, cond in osm_lines(tags, pts):
            m.line(p, sp, fl)             # speed 0 = road known, limit not: the sign shows dashes
            m.stats["osm_lines"] += 1
            m.stats["osm_assumed" if fl & F_ASSUMED else "osm_tagged" if sp else "osm_no_limit"] += 1
            c = parse_conditional(cond)
            if c:
                sid = m.sched(STATE_CAL.get(st, CAL_UNKNOWN), TZ[STATE_TZ[st]], c[1], c[2])
                m.line(p, c[0], (fl & ~(F_ASSUMED | F_VARIABLE)) | F_SCHOOL, sid)
                m.stats["osm_school_lines"] += 1


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--nsw"); ap.add_argument("--schools"); ap.add_argument("--osm")
    ap.add_argument("--osm-bbox", default=DEFAULT_OSM_BBOX, help="S,W,N,E or 'all'")
    ap.add_argument("--out", default="dist")
    ap.add_argument("--version", type=int, default=int(dt.date.today().strftime("%Y%m%d")))
    ap.add_argument("--small", action="store_true", help="skip the size checks (tests, partial builds)")
    a = ap.parse_args()
    here = os.path.dirname(os.path.abspath(__file__))
    cals = json.load(open(os.path.join(here, "calendars.json")))
    left = (dt.date.fromisoformat(cals["NSW_E"]["covers"][1]) - dt.date.today()).days
    if left < 45:
        print(f"::warning::School calendar runs out in {left} days: update builder/calendars.json")
    m, nsw = Map(), []
    if a.nsw:
        with open(a.nsw, encoding="utf-8") as f:
            feats = json.load(f)["features"]
        nsw = add_nsw(m, feats, load_schools(a.schools))
        del feats
        if not a.small:
            if m.stats["nsw_lines"] < 400_000: raise SystemExit(f"GATE: only {m.stats['nsw_lines']} NSW lines")
            if m.stats["nsw_school_lines"] < 2_000: raise SystemExit("GATE: NSW school lines missing")
            if m.stats["nsw_unrecognised"] > 2_000: raise SystemExit(f"GATE: {m.stats['nsw_unrecognised']} unreadable NSW zones, has the format changed?")
    if a.osm:
        bbox = (-90, -180, 90, 180) if a.osm_bbox == "all" else tuple(float(x) for x in a.osm_bbox.split(","))
        add_osm(m, read_osm(a.osm, bbox), nsw)
        if not a.small and m.stats["osm_lines"] < 50_000: raise SystemExit("GATE: OpenStreetMap roads missing")
    os.makedirs(a.out, exist_ok=True)
    path = os.path.join(a.out, "map.bin")
    m.write(path, a.version, cals)
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for b in iter(lambda: f.read(1 << 20), b""):
            h.update(b)
    with open(os.path.join(a.out, "manifest.txt"), "w", newline="\n") as f:
        f.write(f"format=1\nversion={a.version}\nsize={os.path.getsize(path)}\nsha256={h.hexdigest()}\n")
    for k, v in sorted(m.stats.items()):
        print(f"{k:28}{v:>12,}")


if __name__ == "__main__":
    main()
