#!/bin/sh
# Needs g++ and: pip install -r builder/requirements.txt
set -e
cd "$(dirname "$0")/.."
T=$(mktemp -d)
python3 tests/make_fixture.py "$T"
python3 builder/build_map.py --nsw "$T/nsw.geojson" --schools "$T/schools.zip" --osm "$T/osm.osm.pbf" --out "$T/dist" --small
g++ -std=c++17 -Wall -Wextra -O1 -fsanitize=address,undefined tests/test_core.cpp -o "$T/t"
"$T/t" "$T/dist/map.bin"
g++ -std=c++17 -Wall -Itests/fake -Itests tests/test_touch.cpp -o "$T/touch"
"$T/touch"
