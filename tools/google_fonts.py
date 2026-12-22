"""Writes the list of Google Fonts families the app's font picker offers.

usage: python tools/google_fonts.py

One line per family, the most used first: name, category and the weight nearest to bold,
separated by tabs. Only families with Latin letters and upright digits, without icon,
colour and handwriting-lesson fonts. The app downloads a font itself only when it is shown or chosen.
"""
import json
import urllib.request
from pathlib import Path

SOURCE = "https://fonts.google.com/metadata/fonts"
TARGET = Path(__file__).resolve().parent.parent / "android/app/src/main/assets/google_fonts.txt"
BOLD = 700
NOT_TEXT = ("Icons", "Symbols", "Emoji", "Barcode", "Redacted", "Flow ", "Playwrite", "Noto Sans Math", "Noto Music")


def is_offered(family):
    name = family["family"]
    return ("latin" in family["subsets"] and not family["colorCapabilities"]
            and not any(word in name for word in NOT_TEXT) and upright_weights(family))


def upright_weights(family):
    return [int(style) for style in family["fonts"] if style.isdigit()]


def main():
    with urllib.request.urlopen(SOURCE) as reply:
        families = json.load(reply)["familyMetadataList"]
    offered = sorted(filter(is_offered, families), key=lambda family: family["popularity"])
    lines = []
    for family in offered:
        weight = min(upright_weights(family), key=lambda w: (abs(w - BOLD), w))
        lines.append(f"{family['family']}\t{family['category']}\t{weight}")
    TARGET.write_text("\n".join(lines) + "\n", encoding="utf-8", newline="\n")
    print(f"{len(lines)} families in {TARGET.name}")


if __name__ == "__main__":
    main()
