#!/usr/bin/env python3
"""Download the source data: fetch.py OUTDIR [--no-osm]"""
import json, os, sys, time, urllib.request, zipfile
UA = {"User-Agent": "speed-sign map builder (GitHub Actions)"}
API = "https://opendata.transport.nsw.gov.au/data/api/3/action/package_show?id=4253a054-b377-4b5b-83d1-71385bb6ff33"
DL = "https://opendata.transport.nsw.gov.au/data/dataset/4253a054-b377-4b5b-83d1-71385bb6ff33/resource/"
NSW = {"nsw.geojson": ("bc2da977-65d2-4caa-a73a-48d0c8bf1100", "speed_zones.geojson"), "schools.zip": ("b6d7d02c-5625-461c-8b44-bba1a6ef3e0f", "schoolzones.zip")}
OSM = "https://download.geofabrik.de/australia-oceania/australia-latest.osm.pbf"

def get(url, path):
    for n in range(4):
        try:
            with urllib.request.urlopen(urllib.request.Request(url, headers=UA), timeout=120) as r, open(path, "wb") as f:
                want = int(r.headers.get("Content-Length") or 0)
                while b := r.read(1 << 20): f.write(b)
            if want and os.path.getsize(path) != want: raise OSError("short download")
            print(f"{path}: {os.path.getsize(path):,} bytes"); return
        except OSError as e:
            print(f"{url}: {e}"); time.sleep(20 * (n + 1))
    raise SystemExit(f"could not download {url}")

out = sys.argv[1]; os.makedirs(out, exist_ok=True)
urls = {}
try:
    with urllib.request.urlopen(urllib.request.Request(API, headers=UA), timeout=60) as r:
        urls = {x["id"]: x["url"] for x in json.load(r)["result"]["resources"]}
except Exception as e:
    print(f"catalogue lookup failed ({e}), using the known addresses")
for name, (rid, fn) in NSW.items():
    get(urls.get(rid) or f"{DL}{rid}/download/{fn}", f"{out}/{name}")
if not zipfile.is_zipfile(f"{out}/schools.zip"): raise SystemExit("schools.zip is not a zip: login page?")
with open(f"{out}/nsw.geojson", "rb") as f:
    if not f.read(1) == b"{": raise SystemExit("nsw.geojson is not JSON: login page?")
if "--no-osm" not in sys.argv: get(OSM, f"{out}/osm.osm.pbf")
