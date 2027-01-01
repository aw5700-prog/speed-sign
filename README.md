# Speed sign

GPS speed above a full-size speed limit sign, on a 2.8" ESP32 "CYD" display. It works offline from an SD card, and it
updates its own map over Wi-Fi.

**Advisory only.** It does not know about roadworks, live variable limits or recent changes. The posted sign always wins.

![Screens](docs/screens.png)

| You see | It means |
|---|---|
| Red ring | Limit from the map |
| 40, "SCHOOL", flashing amber corners | School zone in force now |
| "SCHOOL?", steady amber corners | Zone that applies when children are present, or the clock is not set yet |
| Grey ring, "DEFAULT" | OpenStreetMap has no limit for this street, so 50 is assumed |
| "VARIABLE" | Electronic signs: the number may be wrong |
| Dashes | No limit known, or unsure which road you are on |
| Red speed | More than 2 km/h over |

**Status bar**, left to right: satellites in use; likely position error in metres; map; Wi-Fi.
`MAP` is green when checked against GitHub since starting, grey when loaded but not checked, blue with a percentage while
downloading, amber if the last check failed or the school calendar has run out. The Wi-Fi fan is blue when connected, amber
while joining. Wi-Fi turns off once you have been driving for a few seconds.

## Coverage

- **NSW:** Transport for NSW speed zones and school zone times.
- **South-east Queensland:** OpenStreetMap. Expect gaps on local streets.
- **Elsewhere:** nothing yet. Run the Map workflow with `osm_bbox` set to `all` for OpenStreetMap Australia-wide.

## Set up

1. Put these files in a new **public** GitHub repository, and allow Actions under the repository's Actions tab.
2. Run the **Firmware** workflow, then download `speed-sign-firmware` from its page.
3. Run the **Map** workflow. It publishes `map.bin` as a release, and repeats every Sunday.
4. Format a microSD card as FAT32. Copy `docs/config-example.txt` to it as `config.txt` and fill it in. Also copy
   `map.bin` from the release (or leave it out, and the sign will download it).
5. Flash `speed-sign.bin` at address `0x0`, or run `pio run -d firmware -t upload`.

| GPS | CYD connector CN1 |
|---|---|
| TX | GPIO22 |
| RX | GPIO27 |
| VCC | **3.3 V**, not 5 V |
| GND | GND |

**BOOT button:** short press turns the picture, and it remembers. Hold for 2 seconds to check for a new map.
It also checks about 10 seconds after every start.

## If it restarts

After an unexpected restart it shows the reason for 6 seconds and adds a line to `/restarts.txt` on the card. If the Wi-Fi
check was running at the time, it is skipped on that start. `LOW VOLTAGE` means the power supply or cable is too weak.

## Once a year

Add the new school terms to `builder/calendars.json`. The Map workflow warns when they are about to run out, and the
sign then treats every weekday as a school day.

## Drive logs

With `log=1` each drive is saved to `/log` on the card, including where you went. Keep them off GitHub.

## How it is laid out

`builder/` makes the map. `firmware/src/mapfile.h`, `matcher.h` and `nmea.h` do the thinking and have no hardware code, so
they can move to another display. `ui.h` draws. `board.h` is the CYD. `tests/run.sh` checks the lot on a PC.

## Credits

- Contains data from Transport for NSW (Speed Zones, School Zones), CC BY 4.0, modified. Not endorsed by Transport for NSW.
- Map data (c) OpenStreetMap contributors, ODbL 1.0.
- Digits from Overpass, SIL Open Font License 1.1. Display library: LovyanGFX.
- SoRadGaming's NSW speed zone work for sunnypilot showed how the TfNSW files are laid out.
