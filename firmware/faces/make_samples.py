"""Builds the sample faces: what format version 2 can do beyond the digital face.

    analog   a dial with hour, minute and second hands; the weekday, date, steps and
             heart rate beside it
    polar    a polar clock: rings for the hours, minutes and seconds, and the step goal
    bars     a bar clock: hours, minutes and seconds as bars, with the date
    bold     large digits in DejaVu Sans Bold, the weekday, date, steps and battery

Writes samples/NAME.rwf, and the frame each draws (samples/NAME.rgb565, drawn by
firmware/retrowatch's own renderer through test/face_render, with the values in
samples/NAME.txt) and a preview (samples/NAME.png). The fonts are DejaVu (free licence,
see the README); run on a system that has them, e.g. WSL:

    python3 firmware/faces/make_samples.py
"""
import subprocess
import sys
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import rwf  # noqa: E402

SAMPLES = HERE / "samples"
RETROWATCH = HERE.parent / "retrowatch"
RENDERER = RETROWATCH / "_build" / "face_render"
FONTS = Path("/usr/share/fonts/truetype/dejavu")
BOLD = FONTS / "DejaVuSans-Bold.ttf"
SERIF = FONTS / "DejaVuSerif-Bold.ttf"
MONO = FONTS / "DejaVuSansMono-Bold.ttf"

WEEKDAYS = ["SUN", "MON", "TUE", "WED", "THU", "FRI", "SAT"]
MONTHS = ["JAN", "FEB", "MAR", "APR", "MAY", "JUN", "JUL", "AUG", "SEP", "OCT", "NOV", "DEC"]

# The values every frame is drawn with: Sunday 20 December, 10:09:36.
VALUES = {
    "hour24": 10, "hour": 10, "minute": 9, "second": 36, "month": 12, "day": 20, "weekday": 0,
    "year": 2026, "steps": 6420, "step_goal": 8000, "distance": 4710, "kcal": 231, "sleep": 452,
    "heart": 72, "battery": 64, "bluetooth": 1, "charging": 0, "has_weather": 1, "weather": 2,
    "celsius": 11, "fahrenheit": 0,
}


def text_strip(font_path, size, texts):
    """One mask glyph per text, all the same size, each text at its glyph's left."""
    font = ImageFont.truetype(str(font_path), size)
    boxes = [font.getbbox(text) for text in texts]
    top = min(box[1] for box in boxes)
    width = max(box[2] for box in boxes)
    height = max(box[3] for box in boxes) - top
    glyphs = []
    for text in texts:
        image = Image.new("L", (width, height), 0)
        ImageDraw.Draw(image).text((0, -top), text, font=font, fill=255)
        glyphs.append(rwf.mask_from_image(image))
    return rwf.Asset(rwf.ASSET_MASK, width, height, glyphs)


def digit_strip(font_path, size):
    """The digits 0-9, each centred in a cell as wide as the widest."""
    font = ImageFont.truetype(str(font_path), size)
    boxes = [font.getbbox(str(d)) for d in range(10)]
    top = min(box[1] for box in boxes)
    width = max(box[2] - box[0] for box in boxes)
    height = max(box[3] for box in boxes) - top
    glyphs = []
    for d in range(10):
        box = boxes[d]
        image = Image.new("L", (width, height), 0)
        left = (width - (box[2] - box[0])) // 2 - box[0]
        ImageDraw.Draw(image).text((left, -top), str(d), font=font, fill=255)
        glyphs.append(rwf.mask_from_image(image))
    return rwf.Asset(rwf.ASSET_MASK, width, height, glyphs)


def picture(draw_function, width, height, palette):
    """A 16-colour picture drawn with PIL: draw_function(draw) paints on a transparent
    RGBA image, in colours from the palette."""
    image = Image.new("RGBA", (width, height), (0, 0, 0, 0))
    draw_function(ImageDraw.Draw(image))
    return rwf.Asset(rwf.ASSET_INDEX4, width, height, [rwf.index4_from_image(image, palette)])


def heart_icon():
    rows = [
        "..XX.XX..",
        ".XXXXXXX.",
        ".XXXXXXX.",
        "..XXXXX..",
        "...XXX...",
        "....X....",
    ]
    return rwf.Asset(rwf.ASSET_MASK, 9, 6, [rwf.mask_from_rows([[c == "X" for c in row] for row in rows])])


def step_icon():
    rows = [
        ".XX...",
        "XXX...",
        "XXX.XX",
        ".X..XX",
        "....XX",
        "....X.",
    ]
    return rwf.Asset(rwf.ASSET_MASK, 6, 6, [rwf.mask_from_rows([[c == "X" for c in row] for row in rows])])


# ---------------------------------------------------------------------------

def analog():
    black, white, orange, grey = (0, 0, 0), (235, 235, 235), (255, 140, 30), (90, 90, 90)
    palette = [black, white, orange, grey]
    face = rwf.Face(palette)
    cx, cy, r = 40, 40, 38

    def dial(draw):
        import math
        for tick in range(60):
            angle = math.radians(tick * 6)
            outer = r
            inner = r - (7 if tick % 15 == 0 else 4 if tick % 5 == 0 else 2)
            colour = orange if tick % 15 == 0 else white if tick % 5 == 0 else grey
            x0, y0 = cx + inner * math.sin(angle), cy - inner * math.cos(angle)
            x1, y1 = cx + outer * math.sin(angle), cy - outer * math.cos(angle)
            draw.line((x0, y0, x1, y1), fill=colour, width=2 if tick % 5 == 0 else 1)

    face.image(0, 0, face.add_asset(picture(dial, 80, 80, palette)))
    weekday = face.add_asset(text_strip(SERIF, 15, WEEKDAYS))
    month = face.add_asset(text_strip(SERIF, 15, MONTHS))
    digits = face.add_asset(digit_strip(SERIF, 15))
    small = face.add_asset(digit_strip(MONO, 11))
    face.glyph(94, 8, weekday, rwf.WEEKDAY, 0, 6, colour=2)
    face.number(130, 8, digits, rwf.DAY, 2, colour=1)
    face.glyph(94, 26, month, rwf.MONTH, 1, 12, colour=1)
    face.image(94, 52, face.add_asset(step_icon()), colour=3)
    face.number(103, 49, small, rwf.STEPS, 5, colour=1)
    face.image(94, 66, face.add_asset(heart_icon()), colour=2)
    face.number(105, 63, small, rwf.HEART, 3, colour=1, flags=rwf.HIDE_ZERO)
    face.bar(155, 10, 4, 60, rwf.BATTERY, 100, colour=1, track=3, flags=rwf.VERTICAL)
    face.hand(cx, cy, rwf.HALF_DAY_MINUTES, 720, length=20, width=4, colour=1)
    face.hand(cx, cy, rwf.HOUR_SECONDS, 3600, length=31, width=3, colour=1)
    face.hand(cx, cy, rwf.SECOND, 60, length=34, tail=8, width=1, colour=2)
    face.arc(cx, cy, 3, 3, rwf.NONE, 1, colour=2, track=2)  # the cap
    return face


def polar():
    black, red, green, blue, grey, white = (0, 0, 0), (255, 70, 90), (90, 230, 120), (80, 170, 255), (45, 45, 55), (230, 230, 230)
    face = rwf.Face([black, white, red, green, blue, grey])
    cx, cy = 40, 40
    face.arc(cx, cy, 38, 7, rwf.HALF_DAY_MINUTES, 720, colour=2, track=5)
    face.arc(cx, cy, 29, 7, rwf.HOUR_SECONDS, 3600, colour=3, track=5)
    face.arc(cx, cy, 20, 5, rwf.SECOND, 60, colour=4, track=5)
    digits = face.add_asset(digit_strip(MONO, 10))
    colon = face.add_asset(text_strip(MONO, 10, [":"]))
    width = 7
    face.number(cx - 2 * width - 1, cy - 6, digits, rwf.HOUR, 2, colour=1, flags=rwf.LEADING_ZEROS)
    face.image(cx - 3, cy - 6, colon, colour=1, flags=rwf.BLINK)
    face.number(cx + 2, cy - 6, digits, rwf.MINUTE, 2, colour=1, flags=rwf.LEADING_ZEROS)
    # The step goal as a ring, the steps under it.
    face.arc(122, 30, 22, 5, rwf.GOAL_PERCENT, 100, start=-135, sweep=270, colour=3, track=5)
    face.image(117, 22, face.add_asset(step_icon()), colour=1)
    small = face.add_asset(digit_strip(MONO, 10))
    face.number(104, 58, small, rwf.STEPS, 5, colour=1)
    weekday = face.add_asset(text_strip(SERIF, 11, WEEKDAYS))
    face.glyph(110, 69, weekday, rwf.WEEKDAY, 0, 6, colour=4)
    return face


def bars():
    black, cyan, amber, magenta, grey, white = (0, 0, 0), (60, 220, 230), (255, 190, 40), (230, 80, 200), (40, 40, 40), (230, 230, 230)
    face = rwf.Face([black, white, cyan, amber, magenta, grey])
    labels = face.add_asset(text_strip(SERIF, 10, ["H", "M", "S"]))
    digits = face.add_asset(digit_strip(MONO, 10))
    for row, (source, maximum, colour, number_source) in enumerate(
            [(rwf.HOUR24, 24, 2, rwf.HOUR24), (rwf.MINUTE, 60, 3, rwf.MINUTE), (rwf.SECOND, 60, 4, rwf.SECOND)]):
        y = 6 + row * 17
        face.image(2, y, labels, glyph=row, colour=colour)
        face.bar(14, y, 118, 10, source, maximum, colour=colour, track=5)
        face.number(138, y, digits, number_source, 2, colour=1, flags=rwf.LEADING_ZEROS)
    weekday = face.add_asset(text_strip(SERIF, 13, WEEKDAYS))
    month = face.add_asset(text_strip(SERIF, 13, MONTHS))
    date = face.add_asset(digit_strip(SERIF, 13))
    face.glyph(4, 61, weekday, rwf.WEEKDAY, 0, 6, colour=2)
    face.number(40, 61, date, rwf.DAY, 2, colour=1)
    face.glyph(60, 61, month, rwf.MONTH, 1, 12, colour=1)
    face.image(104, 64, face.add_asset(step_icon()), colour=3)
    face.number(112, 62, digits, rwf.STEPS, 5, colour=1)
    return face


def bold():
    black, yellow, white, grey = (0, 0, 0), (255, 214, 0), (240, 240, 240), (100, 100, 100)
    face = rwf.Face([black, yellow, white, grey])
    big = face.add_asset(digit_strip(BOLD, 46))
    colon = face.add_asset(text_strip(BOLD, 40, [":"]))
    advance = face.assets[big].width + 1
    face.number(2, 4, big, rwf.HOUR, 2, advance=advance, colour=1, flags=rwf.LEADING_ZEROS)
    face.image(2 + 2 * advance, 6, colon, colour=1, flags=rwf.BLINK)
    minutes_x = 2 + 2 * advance + face.assets[colon].width + 1
    face.number(minutes_x, 4, big, rwf.MINUTE, 2, advance=advance, colour=1, flags=rwf.LEADING_ZEROS)
    weekday = face.add_asset(text_strip(SERIF, 13, WEEKDAYS))
    month = face.add_asset(text_strip(SERIF, 13, MONTHS))
    date = face.add_asset(digit_strip(SERIF, 13))
    small = face.add_asset(digit_strip(MONO, 10))
    face.glyph(4, 62, weekday, rwf.WEEKDAY, 0, 6, colour=2)
    face.number(42, 62, date, rwf.DAY, 2, colour=2)
    face.glyph(62, 62, month, rwf.MONTH, 1, 12, colour=2)
    face.image(98, 64, face.add_asset(step_icon()), colour=3)
    face.number(106, 62, small, rwf.STEPS, 5, colour=2)
    face.bar(146, 63, 12, 8, rwf.BATTERY, 100, colour=2, track=3)
    return face


SAMPLE_FACES = {"analog": analog, "polar": polar, "bars": bars, "bold": bold}


def build_renderer():
    if RENDERER.exists() and RENDERER.stat().st_mtime > (RETROWATCH / "face.c").stat().st_mtime:
        return
    RENDERER.parent.mkdir(parents=True, exist_ok=True)
    subprocess.run(["gcc", "-std=gnu99", "-O2", "-I", str(RETROWATCH / "test" / "shim"), "-I", str(RETROWATCH),
                    "-o", str(RENDERER), str(RETROWATCH / "test" / "face_render.c"), str(RETROWATCH / "face.c")],
                   check=True)


def frame_to_png(frame_path, png_path):
    data = frame_path.read_bytes()
    image = Image.new("RGB", (160, 80))
    pixels = []
    for i in range(0, len(data), 2):
        value = data[i] | data[i + 1] << 8
        pixels.append(((value >> 11) << 3, ((value >> 5) & 63) << 2, (value & 31) << 3))
    image.putdata(pixels)
    image.resize((480, 240), Image.NEAREST).save(png_path)


def main():
    SAMPLES.mkdir(exist_ok=True)
    build_renderer()
    values = ["%s=%d" % item for item in VALUES.items()]
    for name, make in SAMPLE_FACES.items():
        data = make().to_bytes()
        face_path = SAMPLES / (name + ".rwf")
        face_path.write_bytes(data)
        frame_path = SAMPLES / (name + ".rgb565")
        subprocess.run([str(RENDERER), str(face_path), str(frame_path)] + values, check=True)
        (SAMPLES / (name + ".txt")).write_text("\n".join(values) + "\n")
        frame_to_png(frame_path, SAMPLES / (name + ".png"))
        print("%s: %d bytes" % (name, len(data)))


if __name__ == "__main__":
    main()
