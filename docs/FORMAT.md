# map.bin, format 1 (little-endian)

Positions are micro-degrees. The grid starts at 45 S, 110 E with 0.01 degree cells, so `key = row * 4600 + column`.

| Part | Layout |
|---|---|
| Header, 64 bytes | `SPDMAP1\0`, then u32 version (yyyymmdd), file size, cell count, index offset, schedule offset, calendar offset; u16 schedules, calendars; u32 first calendar day (days since 1970); u16 calendar days |
| Schedules, 12 bytes each | u8 calendar (255 = none), time zone, caution only, spare; u16 x 4 start/end, start/end in minutes after local midnight. Entry 0 is unused |
| Calendars | For each (NSW_E, NSW_W, QLD): one bit per day "school day", then one bit per day "date is covered" |
| Index, 12 bytes each | u32 key, offset, record count, sorted by key |
| Records, 12 bytes each | i16 lat, lon, lat, lon from the cell centre; u8 limit (0 = not known); u8 flags; u16 schedule |

Flags: 1 one way, 2 school line, 4 OpenStreetMap, 8 variable, 16 assumed default.
Time zones: 0 NSW/Vic/Tas/ACT, 1 Qld, 2 SA and Broken Hill, 3 NT, 4 WA.

Each cell also holds lines up to about 70 m outside it, so the sign only ever reads one cell.
School lines sit on top of an ordinary line and only apply when their schedule is active.
Limits: 3000 records in a cell, 2000 schedules. The builder stops if either is exceeded.
