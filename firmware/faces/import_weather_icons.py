"""Turns six weather icon pictures into weather_icons.txt, the masks the digital face uses.

Each picture is shrunk to 20x20 and every pixel at least half covered is lit, so the icon is
drawn in the face's colour like the digits. Give them in the face's order: sun, fog, rain,
snow, cloud, partly cloudy. The pictures themselves stay out of the repository; only the
masks and the credit go into weather_icons.txt.

Usage (from the repo folder):
    python firmware/faces/import_weather_icons.py SUN FOG RAIN SNOW CLOUD PARTLY --credit TEXT
"""
import argparse
from pathlib import Path

from PIL import Image

HERE = Path(__file__).resolve().parent
OUT_FILE = HERE / "weather_icons.txt"

NAMES = ["sun", "fog", "rain", "snow", "cloud", "partly cloudy"]
SIZE = 20
LIT_FROM = 128  # coverage out of 255


def icon_rows(path):
    picture = Image.open(path).convert("RGBA")
    coverage = picture.getchannel("A").resize((SIZE, SIZE), Image.Resampling.BOX)
    return ["".join("X" if coverage.getpixel((x, y)) >= LIT_FROM else "." for x in range(SIZE))
            for y in range(SIZE)]


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("pictures", nargs=len(NAMES), type=Path, help="PNG files, in the face's order")
    parser.add_argument("--credit", required=True, help="who drew them, as their licence asks")
    args = parser.parse_args()

    lines = [
        "# The digital face's weather icons, 20x20: X is lit, drawn in the face's colour.",
        "# Written by import_weather_icons.py; make_digital.py builds them into the face.",
        "# " + args.credit,
    ]
    for name, path in zip(NAMES, args.pictures):
        lines += ["", "# " + name] + icon_rows(path)
    OUT_FILE.write_text("\n".join(lines) + "\n")
    print("wrote %s" % OUT_FILE.name)


if __name__ == "__main__":
    main()
