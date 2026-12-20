"""Builds the digital face, the stock firmware's face 2, as a RetroWatch face file.

The glyphs come from the stock image (firmware/stock), at the positions the stock face uses
(see tools/stock_faces.py and the "Stock Watch Faces" note). The box around the weather is the
stock picture redrawn as a mask, so it follows the face's main colour like the digits. The
weather icons are masks too, from weather_icons.txt (see import_weather_icons.py).

Writes:
    firmware/faces/digital.rwf                       the face
    firmware/retrowatch/face_builtin.c               the same bytes, built into RetroWatch
    android/app/src/main/assets/faces/digital.rwf    the same file, for the app's preview
    firmware/faces/test/*.txt, *.rgb565              frames the face must draw (from stock_faces.py)

Usage (from the repo folder):
    python firmware/faces/make_digital.py            # write everything
    python firmware/faces/make_digital.py --check    # only say whether every file is up to date
"""
import argparse
import sys
from pathlib import Path

from PIL import Image

HERE = Path(__file__).resolve().parent
PROJECT_ROOT = HERE.parent.parent
sys.path.insert(0, str(HERE))
sys.path.insert(0, str(PROJECT_ROOT / "tools"))

import rwf  # noqa: E402
import stock_faces as stock  # noqa: E402

FACE_FILE = HERE / "digital.rwf"
FIRMWARE_FILE = PROJECT_ROOT / "firmware" / "retrowatch" / "face_builtin.c"
APP_FILE = PROJECT_ROOT / "android" / "app" / "src" / "main" / "assets" / "faces" / "digital.rwf"
TEST_DIR = HERE / "test"
WEATHER_FILE = HERE / "weather_icons.txt"

BLACK = (0, 0, 0)

# Test frames: every element, both units, a custom colour, no weather data, the colon off.
TEST_CASES = {
    "default": {
        "colour": stock.FACE_2_COLOUR, "hour": 9, "minute": 41, "second": 28, "month": 12, "day": 16,
        "steps": 12345, "battery": 64, "connected": True, "charging": False,
        "weather": 4, "celsius": 7, "fahrenheit": False,
    },
    "orange": {
        "colour": (0xFF, 0x80, 0x00), "hour": 23, "minute": 5, "second": 9, "month": 3, "day": 2,
        "steps": 7, "battery": 100, "connected": False, "charging": True,
        "weather": 1, "celsius": -30, "fahrenheit": True,
    },
    "no-weather": {
        "colour": (0x40, 0xFF, 0x60), "hour": 0, "minute": 0, "second": 0, "month": 1, "day": 1,
        "steps": 99999, "battery": 3, "connected": True, "charging": False,
        "weather": 0, "celsius": 0, "fahrenheit": False, "no_weather": True,
    },
}


def stock_masks(graphics, address, width, height, count):
    size = rwf.glyph_size(rwf.ASSET_MASK, width, height)
    return rwf.Asset(rwf.ASSET_MASK, width, height,
                     [graphics.data[address + i * size:address + (i + 1) * size] for i in range(count)])


def picture_as_mask(graphics, address, width, height):
    """A colour picture as a mask: every pixel that isn't black is lit."""
    pixels = graphics.data[address:address + width * height]
    data = bytearray(rwf.glyph_size(rwf.ASSET_MASK, width, height))
    for y in range(height):
        for x in range(width):
            if pixels[y * width + x]:
                data[(y >> 3) * width + x] |= 1 << (y & 7)
    return rwf.Asset(rwf.ASSET_MASK, width, height, [bytes(data)])


def read_weather_icons():
    """The six weather icons from weather_icons.txt, each as 20 rows of X (lit) and dots."""
    rows = [line for line in WEATHER_FILE.read_text().splitlines()
            if line and not line.startswith("#")]
    if len(rows) != 6 * 20 or any(len(row) != 20 for row in rows):
        raise SystemExit("%s must hold six 20x20 icons" % WEATHER_FILE.name)
    return [rows[i * 20:(i + 1) * 20] for i in range(6)]


def rows_as_mask(rows):
    width, height = len(rows[0]), len(rows)
    data = bytearray(rwf.glyph_size(rwf.ASSET_MASK, width, height))
    for y, row in enumerate(rows):
        for x, pixel in enumerate(row):
            if pixel == "X":
                data[(y >> 3) * width + x] |= 1 << (y & 7)
    return bytes(data)


def build_face(graphics):
    face = rwf.Face([BLACK, stock.FACE_2_COLOUR])

    big = face.add_asset(stock_masks(graphics, stock.FONT_BIG_DIGITS, 20, 30, 10))
    colon = face.add_asset(stock_masks(graphics, stock.FONT_COLON, 11, 30, 1))
    small = face.add_asset(stock_masks(graphics, stock.FONT_SMALL_DIGITS, 8, 12, 10))
    dot = face.add_asset(stock_masks(graphics, stock.FONT_DOT, 4, 12, 1))
    mid = face.add_asset(stock_masks(graphics, stock.FONT_MID_DIGITS, 14, 22, 10))
    battery = face.add_asset(stock_masks(graphics, stock.FONT_BATTERY, 12, 8, 5))
    bluetooth = face.add_asset(stock_masks(graphics, stock.FONT_BLUETOOTH, 8, 12, 1))
    minus = face.add_asset(stock_masks(graphics, stock.FONT_MINUS, 4, 12, 1))
    units = face.add_asset(stock_masks(graphics, stock.FONT_CELSIUS, 13, 12, 2))  # C, then F
    icons = face.add_asset(rwf.Asset(rwf.ASSET_MASK, 20, 20,
                                     [rows_as_mask(icon) for icon in read_weather_icons()]))

    for address, x, y, width, height in stock.FACE_2_BOX:
        part = face.add_asset(picture_as_mask(graphics, address, width, height))
        face.add_element(rwf.STATIC, x, y, part)

    face.add_element(rwf.WEATHER, 71, 7, icons)
    face.add_element(rwf.TEMPERATURE, 94, 13, small, asset2=minus, asset3=units)
    face.add_element(rwf.INDICATOR, 130, 13, bluetooth, source=rwf.BLUETOOTH)
    face.add_element(rwf.LEVEL, 140, 15, battery, source=rwf.BATTERY, count=5)
    face.add_element(rwf.NUMBER, 14, 42, big, source=rwf.HOUR, count=2, advance=20)
    face.add_element(rwf.STATIC, 54, 42, colon, flags=rwf.BLINK)
    face.add_element(rwf.NUMBER, 65, 42, big, source=rwf.MINUTE, count=2, advance=21)
    face.add_element(rwf.NUMBER, 10, 6, small, source=rwf.MONTH, count=2)
    face.add_element(rwf.STATIC, 26, 6, dot)
    face.add_element(rwf.NUMBER, 30, 6, small, source=rwf.DAY, count=2)
    face.add_element(rwf.NUMBER, 10, 22, small, source=rwf.STEPS, count=5)
    face.add_element(rwf.NUMBER, 114, 50, mid, source=rwf.SECOND, count=2)
    return face.to_bytes()


def firmware_source(data):
    lines = [
        "// The built-in face: the stock firmware's face 2 as a RetroWatch face file.",
        "// Generated by firmware/faces/make_digital.py from the stock image; don't edit.",
        "",
        '#include "face_builtin.h"',
        "",
        "const u8 face_builtin[] = {",
    ]
    for start in range(0, len(data), 16):
        lines.append("\t" + " ".join("0x%02X," % b for b in data[start:start + 16]))
    lines += ["};", "", "const u32 face_builtin_size = sizeof face_builtin;", ""]
    return "\n".join(lines).encode()


def expected_frame(graphics, case):
    """The frame as tools/stock_faces.py draws the stock face, with our weather icon in the
    face's colour, as RGB565 (little-endian)."""
    values = dict(case)
    values["colon"] = case["second"] % 2 == 0
    picture = stock.DigitalFace(graphics, colour=case["colour"], box_in_colour=True).draw(values)
    icon = read_weather_icons()[stock.icon_slot(case["weather"])]
    for y, row in enumerate(icon):
        for x, pixel in enumerate(row):
            picture.putpixel((71 + x, 7 + y), case["colour"] if pixel == "X" else BLACK)
    rgb = picture.tobytes()
    out = bytearray()
    for i in range(0, len(rgb), 3):
        red, green, blue = rgb[i], rgb[i + 1], rgb[i + 2]
        pixel = (red >> 3) << 11 | (green >> 2) << 5 | blue >> 3
        out += bytes([pixel & 0xFF, pixel >> 8])
    return bytes(out)


def case_text(case):
    keys = ["hour", "minute", "second", "month", "day", "steps", "battery", "connected",
            "charging", "weather", "celsius", "fahrenheit"]
    lines = ["colour=%02X%02X%02X" % case["colour"]]
    for key in keys:
        value = case[key]
        lines.append("%s=%d" % (key, int(value)))
    lines.append("has_weather=%d" % (0 if case.get("no_weather") else 1))
    return ("\n".join(lines) + "\n").encode()


def outputs(graphics):
    face = build_face(graphics)
    files = {FACE_FILE: face, FIRMWARE_FILE: firmware_source(face), APP_FILE: face}
    for name, case in TEST_CASES.items():
        files[TEST_DIR / (name + ".txt")] = case_text(case)
        files[TEST_DIR / (name + ".rgb565")] = expected_frame(graphics, case)
    return files


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--image", default=stock.DEFAULT_IMAGE, help="stock firmware image")
    parser.add_argument("--check", action="store_true", help="only check that every file is up to date")
    args = parser.parse_args()

    files = outputs(stock.StockGraphics(args.image))
    stale = [path for path, data in files.items() if not path.exists() or path.read_bytes() != data]
    if args.check:
        for path in stale:
            print("out of date: %s" % path.relative_to(PROJECT_ROOT))
        sys.exit(1 if stale else 0)
    for path in stale:
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(files[path])
        print("wrote %s" % path.relative_to(PROJECT_ROOT))
    print("face: %d bytes" % len(files[FACE_FILE]))


if __name__ == "__main__":
    main()
