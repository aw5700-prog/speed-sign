# Speed sign

GPS speed above a full-size speed limit sign, on a 2.8" ESP32 "CYD" display. It works offline from an SD card, and it
updates its own map over Wi-Fi.

**Advisory only.** It does not know about roadworks, live variable limits or recent changes. The posted sign always wins.

![Screens](docs/screens.png)

| You see | It means |
|---|---|
| Red ring | Limit from the map |
| 40, "SCHOOL", flashing amber corners | School zone in force now |
| "SCHOOL?", steady amber corners | Check the sign: a zone for when children are present, the clock is not set yet, or the school calendar has run out |
| Grey ring, "DEFAULT" | OpenStreetMap has no limit for this street, so 50 is assumed |
| "VARIABLE" | Electronic signs: the number may be wrong |
| Dashes | No limit known, or unsure which road you are on |
| Red speed | More than 2 km/h over (adjustable) |

**Status bar**, left to right: satellites in use; likely position error in metres; map; Wi-Fi.
`MAP` is green when checked against GitHub since starting, grey when loaded but not checked, blue with a percentage while
downloading, amber if the last check failed, and amber with its age once it is 6 months old. The Wi-Fi fan is blue when connected, amber
while joining. Wi-Fi turns off once you have been driving for a few seconds.

## Coverage

- **NSW:** Transport for NSW speed zones and school zone times.
- **South-east Queensland:** OpenStreetMap. Expect gaps on local streets.
- **Elsewhere:** nothing yet. Run the Map workflow with `osm_bbox` set to `all` for OpenStreetMap Australia-wide.

## Set up

1. Put these files in a new **public** GitHub repository, and allow Actions under the repository's Actions tab.
2. Run the **Firmware** workflow. It publishes `speed-sign-VERSION.bin` on the Releases page.
3. Run the **Map** workflow. It publishes `map.bin` as a release, and repeats every Sunday.
4. Format a microSD card as FAT32. Copy `docs/config-example.txt` to it as `config.txt` and fill it in. Also copy
   `map.bin` from the release (or leave it out, and the sign will download it).
5. Flash `speed-sign-VERSION.bin` at address `0x0`, or run `pio run -d firmware -t upload`.

| GPS | CYD connector CN1 |
|---|---|
| TX | GPIO22 |
| RX | GPIO27 |
| VCC | **3.3 V**, not 5 V |
| GND | GND |

## Menus

![Menus](docs/menus.png)

The first touch runs a short calibration. After that, when parked, tap the sign for the menu or the status bar for the
status page. Menus are locked above 8 km/h.

- **Wi-Fi, Set up with phone:** scan the code with a phone, pick your network and type its password. No app needed.
- **Brightness:** the screen dims itself at dusk, using the time and position from GPS. This sets the overall level.
- **Advanced:** hold the word "Menu" for 3 seconds to show or hide it. It has the drive log, the speed at which the number
  turns red, and touch calibration.

The BOOT button still works without touch: short press turns the picture, holding it for 2 seconds checks for a new map.
The sign also checks about 10 seconds after every start.

## Updating the firmware

Maps update by themselves. Firmware never does: someone has to ask for it.

- **Over Wi-Fi:** Advanced, Firmware, Check for update. "Releases" chooses stable or test versions.
- **By SD card:** copy `update.bin` from the Releases page to the top folder of the card and switch on.

The new version goes into a spare slot beside the old one and is on trial for its first 20 seconds. If it crashes or loses
power in that time, the sign goes back to the old version by itself. Settings and the map are kept.

To publish: raise both lines in `firmware/src/version.h` and push. That makes a test release. Run the Firmware workflow
with "stable" ticked to release it to everyone.

## If it restarts

After an unexpected restart it shows the reason for 6 seconds and adds a line to `/restarts.txt` on the card. If the Wi-Fi
check was running at the time, it is skipped on that start. `LOW VOLTAGE` means the power supply or cable is too weak.

## Once a year

Add the new school terms to `builder/calendars.json`. The Map workflow warns when they are about to run out, and the
sign then shows school zones as a caution ("SCHOOL?") instead of switching them on.

## Drive logs

Drive logs are off unless you turn them on under Advanced, or put `log=1` in `config.txt`. Each drive is saved to `/log` on the card, including where you went. Keep them off GitHub.

## How it is laid out

`builder/` makes the map. `firmware/src/mapfile.h`, `matcher.h` and `nmea.h` do the thinking and have no hardware code, so
they can move to another display. `ui.h` draws. `board.h` is the CYD. `tests/run.sh` checks the lot on a PC.

## Credits

- Contains data from Transport for NSW (Speed Zones, School Zones), CC BY 4.0, modified. Not endorsed by Transport for NSW.
- Map data (c) OpenStreetMap contributors, ODbL 1.0.
- Digits from Overpass, SIL Open Font License 1.1. Display library: LovyanGFX.
- SoRadGaming's NSW speed zone work for sunnypilot showed how the TfNSW files are laid out.
