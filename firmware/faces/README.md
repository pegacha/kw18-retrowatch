# RetroWatch watch faces

A RetroWatch face is one file, `.rwf`, that describes everything on the
clock screen: the pictures and fonts it uses, and where each piece of data
goes and how it's drawn. The watch keeps one face at a time. RetroWatch
carries a built-in face, the stock firmware's face 2 (the "digital" face);
the app can send another, which the watch keeps in flash (from RetroWatch
31, `face_store.c`).

| File | What |
|---|---|
| `rwf.py` | writes `.rwf` files: the format in code |
| `make_digital.py` | builds the digital face from the stock image, with its test frames |
| `make_samples.py` | builds the sample faces: analog, polar, bars, bold digits |
| `import_weather_icons.py`, `weather_icons.txt` | the digital face's weather icons |
| `digital.rwf` | the built face |
| `samples/` | the sample faces, the frames the watch's renderer draws of them, and previews |
| `test/` | frames the digital face must draw, made with `tools/stock_faces.py` |

`make_digital.py` also writes the face into the firmware
(`firmware/retrowatch/face_builtin.c`) and into the app
(`android/app/src/main/assets/faces/digital.rwf`). Run it again after
changing the face or the format; `--check` says whether every copy is up to
date. `make_samples.py` draws each sample with the firmware's own renderer
(`firmware/retrowatch/test/face_render.c`); the firmware's and the app's
tests check that both still draw those frames.

The samples' fonts are DejaVu Sans Bold, Sans Mono Bold and Serif Bold
(free licence, dejavu-fonts.github.io).

## The screen

160 × 80 pixels, RGB565, origin at the top left. That's the visible part of
the panel: the stock firmware never draws outside it. Anything drawn past
an edge is cut off.

## How the watch draws a face

Elements are drawn in the file's order, each over the ones before it, on
the background colour (colour 0). Pictures can have transparent pixels, so
anything may sit on a picture or overlap anything else. The watch redraws
only what changed: each element has a value, and when it changes the area
it covered and the area it covers now are built again a row at a time.

## Format, version 2

All numbers are little-endian.

| Offset | Size | Field |
|---|---|---|
| 0 | 4 | `RWFC` |
| 4 | 1 | format version, 2 |
| 5 | 1 | asset count, 1–64 |
| 6 | 1 | element count, 1–32 |
| 7 | 1 | colour count, 2–16 |
| 8 | 4 | file size in bytes, at most 114,672 (a face slot) |
| 12 | 4 | CRC-32 (as zlib) of the whole file with these 4 bytes as zero |
| 16 | 3 × colours | the palette, RGB888. Colour 0 is the background, colour 1 the face's main colour |
| … | 8 × assets | the asset table |
| … | 16 × elements | the element table, drawn in this order |
| … | | asset data |

**Asset**: a strip of same-sized glyphs (a font, a set of icons, a picture).

| Byte | Field |
|---|---|
| 0 | kind |
| 1 | glyph count, 1–255 |
| 2, 3 | width, height, 1–255 |
| 4–7 | offset of glyph 0 from the start of the file |

| Kind | Pixels |
|---|---|
| 1 mask | 1 bit a pixel, drawn in the element's colour; unset bits are transparent. Column by column, each byte 8 rows with the top one in bit 0: a glyph is width × ⌈height / 8⌉ bytes (the stock firmware's font format) |
| 2 RGB332 | 1 byte a pixel, rows top to bottom; 0 is transparent. Byte `b` is drawn as `(b & 0xE0) << 8 \| 0x1800 \| (b & 0x1C) << 6 \| (b & 3) << 3 \| 0xE7`, as the stock firmware sends it |
| 3 indexed | 4 bits a pixel, palette indices, rows top to bottom, two pixels a byte (the left one in the high half; a row is ⌈width / 2⌉ bytes); 0 is transparent |
| 4 RGB565 | 2 bytes a pixel, rows top to bottom, opaque |

**Element**

| Byte | Field |
|---|---|
| 0 | type |
| 1 | data source |
| 2 | flags |
| 3 | colour (masks, hands, arcs, bars, rectangles) |
| 4, 5 | x, y (a hand's or arc's centre) |
| 6 | asset |
| 7 | second asset, or a second colour (`FF`: none) |
| 8–15 | parameters, by type |

| Type | Parameters | Draws |
|---|---|---|
| 1 image | 8: glyph | one glyph of the asset |
| 2 number | 8: digits (1–6), 9: advance (0: the asset's width) | the value right-aligned in `digits` places, glyphs 0–9 |
| 3 glyph | 8–9 low, 10–11 high (signed) | glyph (value − low) × glyphs / (high − low + 1), kept inside the asset: a weekday's name, a month's, a battery level, a weather icon |
| 4 indicator | | glyph 0 while the value isn't 0 |
| 5 temperature | 8: the unit's asset (glyph 0 °C, 1 °F); the second asset is the minus sign | a minus sign if below zero, one or two digits, then the unit; `--` and the unit without weather data |
| 6 hand | 8: length, 9: tail, 10: width, 11–12: the value for a full turn | a hand from the centre, turned (value × 360 / full turn) degrees clockwise from 12 o'clock |
| 7 arc | 8: outer radius, 9: thickness, 10–11: start (degrees, 0 = 12 o'clock, clockwise), 12–13: sweep (−360 to 360; negative is anticlockwise), 14–15: the value that fills it | a ring segment filled as far as the value, the rest in the second colour |
| 8 bar | 8: width, 9: height, 10–11: the value that fills it | a bar filled as far as the value, the rest in the second colour |
| 9 rectangle | 8: width, 9: height | a filled rectangle |

| Flag | |
|---|---|
| `01` | hidden on odd seconds (a blinking colon) |
| `02` | numbers: leading zeros |
| `04` | hidden while the value is 0 |
| `08` | indicators: shown while the value *is* 0 |
| `10` | bars: fill upwards |
| `20` | bars: fill from the other end |
| `40` | hands: narrower at the tip |

| Source | Value |
|---|---|
| 1 | hour, as the app's 12/24-hour setting shows it |
| 2 | minute |
| 3 | second |
| 4 | month, 1–12 |
| 5 | day of the month |
| 6 | today's steps |
| 7 | battery, % |
| 8 | Bluetooth connected |
| 9 | charging |
| 10 | weekday, 0 = Sunday |
| 11 | year |
| 12 | hour, 0–23 |
| 13 | hour, 1–12 |
| 14 | 1 in the afternoon (PM) |
| 15 | minutes since 12 o'clock, 0–719: an hour hand |
| 16 | seconds since the hour, 0–3599: a minute hand |
| 17 | the last heart rate, 0 if none |
| 18 | today's distance, metres |
| 19 | today's kcal |
| 20 | today's steps as a percentage of the goal |
| 21 | the step goal |
| 22 | last night's sleep, minutes |
| 23 | the weather icon, 0–5: sun, fog, rain, snow, cloud, partly cloudy |
| 24 | 1 once the phone has sent the weather |
| 25 | minutes since midnight, 0–1439: a 24-hour hand |

Values are at most 999999. Weather codes are the phone's (opcode `1D`, see
the BLE Protocol note) and map to the six icons as the stock firmware maps
them: 1 sun; 12 fog; 3–6 rain; 7–9 snow; 2 cloud; anything else partly
cloudy.

The built-in face's weather icons are masks, drawn in the digits' colour:
Uicons by Flaticon, made into 20×20 masks by `import_weather_icons.py`
(`weather_icons.txt`, with the credit; see the main README).

The watch checks the whole file before it uses it: the header, the CRC,
every asset inside the file, and every element's type, source, assets,
colours, glyphs and parameters. A face that fails any check isn't shown.
Positions aren't checked: whatever reaches past the screen is cut off.

## Colours from the app

RetroWatch command `70` (see the RetroWatch README) replaces the built-in
face's colours 0 and 1. A face the app sent keeps its own colours.

## Faces from the app

The app makes faces from templates (`FaceTemplates` in the app's protocol
module; Settings → Watch face → Your own face) with Android's fonts. A text
effect (drop shadow, glow, outline) is worked out on the phone as a second
mask in its own colour, drawn under the text: the watch only draws layers.

## Sending a face

From RetroWatch 31, see the RetroWatch README's commands `79`–`7D`: the
face goes into the flash slot not in use, and is drawn once all of it has
arrived and checked out.
