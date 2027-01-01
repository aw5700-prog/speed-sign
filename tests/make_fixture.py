"""Draw a few synthetic roads in the real source formats, for tests/test_core.cpp."""
import json, os, sys, zipfile
import osmium
out = sys.argv[1]; os.makedirs(out, exist_ok=True)
F = lambda typ, sp, pts, d="Both Directions": {"type": "Feature", "properties": {"Type": typ, "Speed": f"{sp} km/h", "Direction": d, "Status": "Existing"},
    "geometry": {"type": "LineString", "coordinates": pts}}
fe = [F("Ordinary Permanent", 60, [[153.39, -28.9], [153.42, -28.9]]), F("School", 40, [[153.399, -28.9], [153.405, -28.9]]),
      F("Default", 50, [[153.404, -28.898], [153.404, -28.905]]),
      F("Ordinary Permanent", 100, [[153.39, -28.91], [153.42, -28.91]], "One Way"), F("Ordinary Permanent", 80, [[153.42, -28.91013], [153.39, -28.91013]], "One Way"),
      F("Ordinary Permanent", 70, [[153.39, -28.91995], [153.42, -28.91995]]), F("Ordinary Permanent", 50, [[153.39, -28.92015], [153.42, -28.92015]]),
      F("Ordinary Permanent", 110, [[153.39, -28.93], [153.60, -28.93]]), F("Wet Weather", 90, [[153.39, -28.93], [153.60, -28.93]])]
# a long diagonal road: a few thousand cells, so the index search is exercised
fe.append(F("Ordinary Permanent", 100, [[142.0, -36.0], [150.0, -30.0]]))
json.dump({"type": "FeatureCollection", "features": fe}, open(f"{out}/nsw.geojson", "w"))
with zipfile.ZipFile(f"{out}/schools.zip", "w") as z:
    z.writestr("SchoolZones.json", json.dumps([{"generated": "x"}, {"SZ_SPEED": "40 km/h", "START_TIME_AM": "8:00 AM", "END_TIME_AM": "9:30 AM", "START_TIME_PM": "2:30 PM",
        "END_TIME_PM": "4:00 PM", "LATE_OPENING_SCHOOL": "N", "json_geometry": {"type": "Polygon", "coordinates": [[[153.399, -28.901], [153.405, -28.901], [153.405, -28.899], [153.399, -28.899], [153.399, -28.901]]]}}]))
ways = [(-27.50, 153.0, 153.02, {"highway": "secondary", "maxspeed": "60", "maxspeed:conditional": "40 @ (Mo-Fr 07:00-09:00,14:00-16:00; PH off; SH off)"}),
        (-27.51, 153.0, 153.02, {"highway": "residential"}), (-27.52, 153.0, 153.02, {"highway": "tertiary"}),
        (-27.53, 153.0, 153.02, {"highway": "primary", "maxspeed:forward": "80", "maxspeed:backward": "60"}),
        (-28.93003, 153.39, 153.42, {"highway": "motorway", "maxspeed": "100", "oneway": "no"})]
p = f"{out}/osm.osm.pbf"
if os.path.exists(p): os.remove(p)
w = osmium.SimpleWriter(p)
for i, (la, a, b, t) in enumerate(ways):
    w.add_node(osmium.osm.mutable.Node(id=2 * i + 1, location=(a, la))); w.add_node(osmium.osm.mutable.Node(id=2 * i + 2, location=(b, la)))
for i, (la, a, b, t) in enumerate(ways): w.add_way(osmium.osm.mutable.Way(id=i + 1, nodes=[2 * i + 1, 2 * i + 2], tags=t))
w.close()
