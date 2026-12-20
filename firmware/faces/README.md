# RetroWatch watch faces

A RetroWatch face is one file, `.rwf`, that describes everything on the
clock screen: the pictures it uses and where each piece of data goes. The
watch keeps one face at a time. RetroWatch carries a built-in face, the
stock firmware's face 2 (the "digital" face), in this format. The same
loader will take faces the app sends.

| File | What |
|---|---|
| `rwf.py` | writes `.rwf` files: the format in code |
| `make_digital.py` | builds the digital face from the stock image, with its test frames |
| `digital.rwf` | the built face |
| `test/` | frames the face must draw, made with `tools/stock_faces.py` |

`make_digital.py` also writes the face into the firmware
(`firmware/retrowatch/face_builtin.c`) and into the app
(`android/app/src/main/assets/faces/digital.rwf`). Run it again after
changing the face or the format; `--check` says whether every copy is up to
date.

## The screen

160 × 80 pixels, RGB565, origin at the top left. That's the visible part of
the panel: the stock firmware never draws outside it.

## Format, version 1

All numbers are little-endian.

| Offset | Size | Field |
|---|---|---|
| 0 | 4 | `RWFC` |
| 4 | 1 | format version, 1 |
| 5 | 1 | asset count, 1–32 |
| 6 | 1 | element count, 1–64 (RetroWatch on the KW18 takes up to 32) |
| 7 | 1 | colour count, 2–8 |
| 8 | 4 | file size in bytes, at most 32 KB |
| 12 | 4 | CRC-32 (as zlib) of the whole file with these 4 bytes as zero |
| 16 | 3 × colours | the palette, RGB888. Colour 0 is the background, colour 1 the face's main colour |
| … | 8 × assets | the asset table |
| … | 12 × elements | the element table, drawn in this order |
| … | | asset data |

**Asset**: a strip of same-sized glyphs.

| Byte | Field |
|---|---|
| 0 | kind: 1 = mask, 2 = colour picture |
| 1 | glyph count |
| 2 | width |
| 3 | height |
| 4–7 | offset of glyph 0 from the start of the file |

- A **mask** has 1 bit per pixel, drawn in an element's colour on the
  background. The bytes go column by column; each byte holds 8 rows, top row
  in bit 0. A glyph takes width × ⌈height / 8⌉ bytes, the stock firmware's
  font format.
- A **colour picture** has 1 byte per pixel, RGB332, rows top to bottom.
  Byte 0 is transparent: the face's background colour shows (black before
  RetroWatch 16). Any other byte `b` goes to the panel as the RGB565 value
  `(b & 0xE0) << 8 | 0x1800 | (b & 0x1C) << 6 | (b & 3) << 3 | 0xE7`, as the
  stock firmware sends it.

**Element**

| Byte | Field |
|---|---|
| 0 | type |
| 1 | data source |
| 2, 3 | x, y |
| 4 | asset |
| 5 | colour for masks |
| 6 | count: digits, glyph number or glyph count, by type |
| 7 | advance between digits in pixels; 0 = the asset's width |
| 8 | flags: bit 0 = shown on even seconds only (a blinking colon) |
| 9 | second asset (temperature: the minus sign) |
| 10 | third asset (temperature: the unit, glyph 0 = °C, 1 = °F) |
| 11 | 0 |

Every type but static and weather takes masks only.

| Type | Draws |
|---|---|
| 1 static | glyph `count` of the asset; any kind of asset |
| 2 number | sources 1–7 as `count` (1–5) digits with leading zeros, glyphs 0–9 |
| 3 level | one glyph of `count` for a 0–100 source: glyph = min(count − 1, value × count / 100) |
| 4 weather | the weather icon: glyphs sun, fog, rain, snow, cloud, partly cloudy; any kind of asset |
| 5 indicator | glyph 0 while the source is on, background while it's off |
| 6 temperature | a minus sign if below zero, one or two digits, then the unit; `--` and the unit without weather data. The rest of the widest text's space is cleared |

| Source | Value |
|---|---|
| 1 | hour, as the app's 12/24-hour setting shows it |
| 2 | minute |
| 3 | second |
| 4 | month |
| 5 | day of the month |
| 6 | today's steps, at most 99999 |
| 7 | battery, % |
| 8 | Bluetooth connected |
| 9 | charging |

The built-in face's weather icons are masks, drawn in the digits' colour:
Uicons by Flaticon, made into 20×20 masks by `import_weather_icons.py`
(`weather_icons.txt`, with the credit; see the main README).

Weather codes are the phone's (opcode `1D`, see the BLE Protocol note) and
map to the six icons as the stock firmware maps them: 1 sun; 12 fog; 3–6
rain; 7–9 snow; 2 cloud; anything else partly cloudy.

The watch checks the whole file before it uses it: the header, the CRC,
every asset inside the file, every element's asset, colour and glyph, and
every element inside the screen. A face that fails any check isn't shown.

## Colours from the app

RetroWatch command `70` (see the RetroWatch README) replaces palette colours
and sets the temperature unit. Those settings live in RAM: after a restart
the watch shows the face's own colours until the app sends them again,
which it does on every connection.
