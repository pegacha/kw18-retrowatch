"""Writes RetroWatch face files (.rwf, format version 2). The format is
described in README.md; firmware/retrowatch/face.c reads it."""
import struct
import zlib

MAGIC = b"RWFC"
VERSION = 2
HEADER_SIZE = 16
ASSET_SIZE = 8
ELEMENT_SIZE = 16
MAX_FILE = 0x1BFF0

# Asset kinds.
ASSET_MASK = 1    # 1 bit a pixel, column by column, 8 rows a byte (top row in bit 0)
ASSET_RGB332 = 2  # 1 byte a pixel, row by row; 0 is transparent
ASSET_INDEX4 = 3  # 4 bits a pixel, palette indices, row by row, left pixel high; 0 is transparent
ASSET_RGB565 = 4  # 2 bytes a pixel, little-endian, row by row

# Element types.
IMAGE = 1
NUMBER = 2
GLYPH = 3
INDICATOR = 4
TEMPERATURE = 5
HAND = 6
ARC = 7
BAR = 8
RECT = 9

# Data sources.
NONE = 0
HOUR = 1           # in the app's 12/24-hour format
MINUTE = 2
SECOND = 3
MONTH = 4
DAY = 5
STEPS = 6
BATTERY = 7
BLUETOOTH = 8
CHARGING = 9
WEEKDAY = 10       # 0 = Sunday
YEAR = 11
HOUR24 = 12
HOUR12 = 13
PM = 14
HALF_DAY_MINUTES = 15  # 0-719, for an hour hand
HOUR_SECONDS = 16      # 0-3599, for a minute hand
HEART = 17
DISTANCE = 18          # metres
KCAL = 19
GOAL_PERCENT = 20
STEP_GOAL = 21
SLEEP_MINUTES = 22
WEATHER_ICON = 23      # 0-5: sun, fog, rain, snow, cloud, partly cloudy
HAS_WEATHER = 24
DAY_MINUTES = 25       # 0-1439, for a 24-hour hand

# Flags.
BLINK = 0x01
LEADING_ZEROS = 0x02
HIDE_ZERO = 0x04
INVERT = 0x08
VERTICAL = 0x10
REVERSE = 0x20
TAPER = 0x40

NO_COLOUR = 0xFF


def glyph_size(kind, width, height):
    if kind == ASSET_MASK:
        return width * ((height + 7) // 8)
    if kind == ASSET_INDEX4:
        return (width + 1) // 2 * height
    if kind == ASSET_RGB565:
        return 2 * width * height
    return width * height


class Asset:
    """A strip of same-sized glyphs, already in the file's byte layout."""

    def __init__(self, kind, width, height, glyphs):
        if not 1 <= width <= 255 or not 1 <= height <= 255 or not 1 <= len(glyphs) <= 255:
            raise ValueError("an asset is 1-255 glyphs of 1-255 × 1-255 pixels")
        size = glyph_size(kind, width, height)
        if any(len(glyph) != size for glyph in glyphs):
            raise ValueError("every glyph must be %d bytes" % size)
        self.kind = kind
        self.width = width
        self.height = height
        self.glyphs = glyphs


# ---------------------------------------------------------------------------
# Assets from pictures (PIL images).

def mask_from_rows(rows):
    """A mask glyph from rows of booleans (or 0/1), all the same length."""
    width, height = len(rows[0]), len(rows)
    data = bytearray(glyph_size(ASSET_MASK, width, height))
    for y, row in enumerate(rows):
        for x, lit in enumerate(row):
            if lit:
                data[(y >> 3) * width + x] |= 1 << (y & 7)
    return bytes(data)


def mask_from_image(image, threshold=128):
    """A mask glyph from a picture: lit where it's at least half covered (alpha), or
    bright for a picture without alpha."""
    if image.mode in ("RGBA", "LA"):
        level = image.getchannel("A")
    else:
        level = image.convert("L")
    rows = [[level.getpixel((x, y)) >= threshold for x in range(image.width)] for y in range(image.height)]
    return mask_from_rows(rows)


def rgb565_from_image(image):
    image = image.convert("RGB")
    data = bytearray()
    for red, green, blue in image.getdata():
        value = (red >> 3) << 11 | (green >> 2) << 5 | blue >> 3
        data += struct.pack("<H", value)
    return bytes(data)


def index4_from_image(image, palette):
    """Palette indices from a picture: each opaque pixel gets the nearest colour of
    `palette` (indices 1-15; transparent pixels are 0)."""
    image = image.convert("RGBA")
    width, height = image.size
    data = bytearray()
    for y in range(height):
        row = []
        for x in range(width):
            red, green, blue, alpha = image.getpixel((x, y))
            if alpha < 128:
                row.append(0)
                continue
            best = min(range(1, len(palette)),
                       key=lambda i: (palette[i][0] - red) ** 2 + (palette[i][1] - green) ** 2
                       + (palette[i][2] - blue) ** 2)
            row.append(best)
        if width % 2:
            row.append(0)
        for i in range(0, len(row), 2):
            data.append(row[i] << 4 | row[i + 1])
    return bytes(data)


# ---------------------------------------------------------------------------
# The face.

def _signed16(value):
    return struct.pack("<h", value)


def _unsigned16(value):
    return struct.pack("<H", value)


class Face:
    def __init__(self, colours):
        if not 2 <= len(colours) <= 16:
            raise ValueError("2 to 16 colours")
        self.colours = list(colours)
        self.assets = []
        self.elements = []

    def add_asset(self, asset):
        self.assets.append(asset)
        return len(self.assets) - 1

    def _add(self, kind, source=NONE, flags=0, colour=1, x=0, y=0, asset=0, asset2=0, params=b""):
        params = bytes(params).ljust(8, b"\0")
        self.elements.append(bytes([kind, source, flags, colour, x, y, asset, asset2]) + params)

    def image(self, x, y, asset, glyph=0, colour=1, flags=0):
        self._add(IMAGE, flags=flags, colour=colour, x=x, y=y, asset=asset, params=[glyph])

    def number(self, x, y, digits, source, places, advance=0, colour=1, flags=0):
        self._add(NUMBER, source, flags, colour, x, y, digits, params=[places, advance])

    def glyph(self, x, y, asset, source, low, high, colour=1, flags=0):
        """Glyph (value - low) × glyphs / (high - low + 1) of the asset: a weekday's
        name, a battery level, a weather icon."""
        self._add(GLYPH, source, flags, colour, x, y, asset, params=_signed16(low) + _signed16(high))

    def indicator(self, x, y, asset, source, colour=1, flags=0):
        self._add(INDICATOR, source, flags, colour, x, y, asset)

    def temperature(self, x, y, digits, minus, units, colour=1, flags=0):
        self._add(TEMPERATURE, NONE, flags, colour, x, y, digits, minus, params=[units])

    def hand(self, centre_x, centre_y, source, full_turn, length, width, tail=0, colour=1, flags=0):
        """A hand turning once as the value goes from 0 to `full_turn`."""
        self._add(HAND, source, flags, colour, centre_x, centre_y,
                  params=bytes([length, tail, width]) + _unsigned16(full_turn))

    def arc(self, centre_x, centre_y, radius, thickness, source, maximum, start=0, sweep=360,
            colour=1, track=NO_COLOUR, flags=0):
        """A ring segment from `start` degrees (0 = 12 o'clock, clockwise) over `sweep`
        degrees (negative: anticlockwise), filled as the value goes to `maximum`, the
        rest in `track` if given."""
        self._add(ARC, source, flags, colour, centre_x, centre_y, asset2=track,
                  params=bytes([radius, thickness]) + _signed16(start) + _signed16(sweep)
                  + _unsigned16(maximum))

    def bar(self, x, y, width, height, source, maximum, colour=1, track=NO_COLOUR, flags=0):
        self._add(BAR, source, flags, colour, x, y, asset2=track,
                  params=bytes([width, height]) + _unsigned16(maximum))

    def rect(self, x, y, width, height, colour=1, flags=0):
        self._add(RECT, NONE, flags, colour, x, y, params=[width, height])

    def to_bytes(self):
        tables = (HEADER_SIZE + 3 * len(self.colours) + ASSET_SIZE * len(self.assets)
                  + ELEMENT_SIZE * len(self.elements))
        asset_table = bytearray()
        data = bytearray()
        for asset in self.assets:
            offset = tables + len(data)
            asset_table += struct.pack("<BBBBI", asset.kind, len(asset.glyphs), asset.width,
                                       asset.height, offset)
            for glyph in asset.glyphs:
                data += glyph

        body = bytearray()
        for red, green, blue in self.colours:
            body += bytes([red, green, blue])
        body += asset_table
        for element in self.elements:
            body += element
        body += data

        size = HEADER_SIZE + len(body)
        if size > MAX_FILE:
            raise ValueError("the face is %d bytes; a face slot takes %d" % (size, MAX_FILE))
        header = struct.pack("<4sBBBBII", MAGIC, VERSION, len(self.assets), len(self.elements),
                             len(self.colours), size, 0)
        crc = zlib.crc32(header + body) & 0xFFFFFFFF
        return header[:12] + struct.pack("<I", crc) + bytes(body)
