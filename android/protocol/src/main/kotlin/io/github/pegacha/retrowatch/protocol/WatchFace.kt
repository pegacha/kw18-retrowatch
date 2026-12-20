package io.github.pegacha.retrowatch.protocol

import java.util.zip.CRC32

/**
 * RetroWatch's watch faces: the face file format (`.rwf`, firmware/faces/README.md), drawn the
 * way the watch draws it (firmware/retrowatch/face.c), and the command that sets a face's
 * colours. Only RetroWatch knows the command; the stock firmware must never get it.
 */
object FaceCommands {
    const val SET_COLOURS = 0x70

    /** Colour slots: 0 is the background, 1 the face's main colour. */
    const val BACKGROUND = 0
    const val MAIN_COLOUR = 1

    /** The stock face 2's cyan, which the built-in face starts with. */
    const val DEFAULT_MAIN_COLOUR = 0x00FFF7

    /** The built-in face's black background. */
    const val DEFAULT_BACKGROUND = 0x000000

    /** Most colours one packet sets. */
    const val MAX_COLOURS = 4

    /** `70 n (slot r g b) × n`. The watch answers `70 n`, or `F0 error` without changing any. */
    fun setColours(colours: Map<Int, Int>): ByteArray {
        require(colours.size in 1..MAX_COLOURS) { "1 to $MAX_COLOURS colours per packet" }
        val packet = ByteArray(WatchCommands.PACKET_SIZE)
        packet[0] = SET_COLOURS.toByte()
        packet[1] = colours.size.toByte()
        colours.entries.forEachIndexed { i, (slot, rgb) ->
            packet[2 + 4 * i] = slot.toByte()
            packet[3 + 4 * i] = (rgb shr 16).toByte()
            packet[4 + 4 * i] = (rgb shr 8).toByte()
            packet[5 + 4 * i] = rgb.toByte()
        }
        return packet
    }
}

/**
 * What a face shows. [hour] is in the 12/24-hour format the watch uses; [hour24] is the hour of
 * the day.
 */
data class FaceValues(
    val hour: Int,
    val minute: Int,
    val second: Int,
    val month: Int,
    val day: Int,
    val steps: Int,
    val batteryPercent: Int,
    val bluetooth: Boolean,
    val charging: Boolean,
    /** The phone's weather code; null until weather was sent (the face shows `--`). */
    val weatherCode: Int?,
    val celsius: Int,
    val fahrenheit: Boolean,
    val hour24: Int = hour,
    /** 0 = Sunday. */
    val weekday: Int = 0,
    val year: Int = 2026,
    val stepGoal: Int = 8000,
    val distanceMetres: Int = 0,
    val kcal: Int = 0,
    val sleepMinutes: Int = 0,
    /** The last heart rate, 0 if none. */
    val heartRate: Int = 0,
)

class FaceFormatException(message: String) : Exception(message)

/**
 * A face file (format version 2), checked as the watch checks it. [render] draws it as the watch
 * would: the same integer arithmetic as firmware/retrowatch/face.c, so a preview matches the
 * watch pixel for pixel.
 */
class FaceFile private constructor(private val data: ByteArray) {

    private class Asset(val kind: Int, val glyphs: Int, val width: Int, val height: Int, val offset: Int) {
        val rowBytes: Int
            get() = when (kind) {
                ASSET_INDEX4 -> (width + 1) / 2
                ASSET_RGB565 -> width * 2
                else -> width
            }
        val glyphSize: Int get() = if (kind == ASSET_MASK) width * ((height + 7) / 8) else rowBytes * height
    }

    private class Element(bytes: ByteArray, at: Int) {
        val type = bytes.u8(at)
        val source = bytes.u8(at + 1)
        val flags = bytes.u8(at + 2)
        val colour = bytes.u8(at + 3)
        val x = bytes.u8(at + 4)
        val y = bytes.u8(at + 5)
        val asset = bytes.u8(at + 6)
        val asset2 = bytes.u8(at + 7)
        val p = IntArray(8) { bytes.u8(at + 8 + it) }
        fun u16(i: Int) = p[i] or (p[i + 1] shl 8)
        fun s16(i: Int) = u16(i).toShort().toInt()
    }

    private val colourCount = data.u8(7)
    private val assets: List<Asset>
    private val elements: List<Element>

    /** The face's own colours, RGB888. */
    val colours: List<Int>

    init {
        colours = (0 until colourCount).map { i ->
            val at = HEADER_SIZE + 3 * i
            data.u8(at) shl 16 or (data.u8(at + 1) shl 8) or data.u8(at + 2)
        }
        val assetTable = HEADER_SIZE + 3 * colourCount
        assets = (0 until data.u8(5)).map { i ->
            val at = assetTable + ASSET_SIZE * i
            Asset(data.u8(at), data.u8(at + 1), data.u8(at + 2), data.u8(at + 3), data.u32(at + 4))
        }
        val elementTable = assetTable + ASSET_SIZE * assets.size
        elements = (0 until data.u8(6)).map { Element(data, elementTable + ELEMENT_SIZE * it) }
    }

    /** The file's bytes, as the watch takes them. */
    val bytes: ByteArray get() = data.copyOf()

    /**
     * The face as ARGB pixels, [WIDTH] × [HEIGHT], row by row, with [colourOverrides] (slot to
     * RGB888) in place of the face's own colours. Colours go through RGB565, as on the watch.
     */
    fun render(values: FaceValues, colourOverrides: Map<Int, Int> = emptyMap()): IntArray {
        val palette = IntArray(colourCount) { i -> rgb565(colourOverrides[i] ?: colours[i]) }
        val screen = IntArray(WIDTH * HEIGHT) { palette[0] }
        // Each element over the whole screen in turn is what the watch's rows add up to.
        for (element in elements) {
            val key = key(element, values)
            if (key == HIDDEN) continue
            for (y in 0 until HEIGHT) paint(element, key, values, palette, y, screen)
        }
        return IntArray(screen.size) { argb(screen[it]) }
    }

    private fun key(e: Element, v: FaceValues): Int {
        if (e.flags and FLAG_BLINK != 0 && v.second % 2 != 0) return HIDDEN
        val value = sourceValue(e.source, v)
        if (e.flags and FLAG_HIDE_ZERO != 0 && value == 0) return HIDDEN
        return when (e.type) {
            TYPE_INDICATOR -> if ((value != 0) != (e.flags and FLAG_INVERT != 0)) 1 else HIDDEN
            TYPE_GLYPH -> glyphIndex(e, assets[e.asset], value)
            TYPE_HAND -> (value.toLong() * 360 / e.u16(3) % 360).toInt()
            TYPE_ARC -> filled(value, abs(e.s16(4) * 4), e.u16(6))
            TYPE_BAR -> filled(value, if (e.flags and FLAG_VERTICAL != 0) e.p[1] else e.p[0], e.u16(2))
            TYPE_NUMBER -> value
            else -> 0
        }
    }

    private fun paint(e: Element, key: Int, v: FaceValues, palette: IntArray, y: Int, row: IntArray) {
        val colour = palette[e.colour]
        val rowStart = y * WIDTH
        fun span(from: Int, to: Int, c: Int) {
            for (x in maxOf(from, 0) until minOf(to, WIDTH)) row[rowStart + x] = c
        }
        fun glyph(asset: Asset, index: Int, gx: Int, gy: Int) = paintGlyph(asset, index, gx, gy, colour, y, palette, row)
        when (e.type) {
            TYPE_IMAGE -> glyph(assets[e.asset], e.p[0], e.x, e.y)
            TYPE_GLYPH -> glyph(assets[e.asset], key, e.x, e.y)
            TYPE_INDICATOR -> glyph(assets[e.asset], 0, e.x, e.y)
            TYPE_NUMBER -> {
                val digits = assets[e.asset]
                val places = e.p[0]
                val advance = if (e.p[1] != 0) e.p[1] else digits.width
                var power = 1
                repeat(places - 1) { power *= 10 }
                val value = key % (power * 10)
                for (place in 0 until places) {
                    if (e.flags and FLAG_LEADING_ZEROS != 0 || value >= power || place == places - 1) {
                        glyph(digits, value / power % 10, e.x + place * advance, e.y)
                    }
                    power /= 10
                }
            }
            TYPE_TEMPERATURE -> paintTemperature(e, v) { asset, index, x -> glyph(asset, index, x, e.y) }
            TYPE_HAND -> paintHand(e, key, y)?.let { (from, to) -> span(from, to, colour) }
            TYPE_ARC -> paintArc(e, key, y, colour, palette, row)
            TYPE_BAR -> if (y >= e.y && y < e.y + e.p[1]) {
                val left = e.x
                val right = e.x + e.p[0]
                if (e.asset2 != NO_COLOUR) span(left, right, palette[e.asset2])
                if (e.flags and FLAG_VERTICAL != 0) {
                    val top = if (e.flags and FLAG_REVERSE != 0) e.y else e.y + e.p[1] - key
                    if (y >= top && y < top + key) span(left, right, colour)
                } else if (e.flags and FLAG_REVERSE != 0) {
                    span(right - key, right, colour)
                } else {
                    span(left, left + key, colour)
                }
            }
            TYPE_RECT -> if (y >= e.y && y < e.y + e.p[1]) span(e.x, e.x + e.p[0], colour)
        }
    }

    private fun paintGlyph(asset: Asset, index: Int, gx: Int, gy: Int, colour: Int, y: Int, palette: IntArray, row: IntArray) {
        if (y < gy || y >= gy + asset.height || index < 0 || index >= asset.glyphs) return
        val ry = y - gy
        val base = asset.offset + index * asset.glyphSize
        for (x in maxOf(gx, 0) until minOf(gx + asset.width, WIDTH)) {
            val col = x - gx
            val pixel = when (asset.kind) {
                ASSET_MASK -> if (data.u8(base + (ry shr 3) * asset.width + col) shr (ry and 7) and 1 == 1) colour else null
                ASSET_RGB332 -> data.u8(base + ry * asset.width + col).let { if (it == 0) null else rgb332(it) }
                ASSET_INDEX4 -> {
                    val byte = data.u8(base + ry * asset.rowBytes + col / 2)
                    val i = if (col and 1 == 1) byte and 0x0F else byte shr 4
                    if (i == 0) null else palette[if (i < colourCount) i else 0]
                }
                else -> data.u8(base + (ry * asset.width + col) * 2) or (data.u8(base + (ry * asset.width + col) * 2 + 1) shl 8)
            }
            if (pixel != null) row[y * WIDTH + x] = pixel
        }
    }

    private fun paintTemperature(e: Element, v: FaceValues, glyph: (Asset, Int, Int) -> Unit) {
        val digits = assets[e.asset]
        val minus = assets[e.asset2]
        val unit = assets[e.p[0]]
        var x = e.x
        if (v.weatherCode == null) {
            repeat(2) {
                glyph(minus, 0, x)
                x += minus.width
            }
        } else {
            var value = shownTemperature(v)
            if (value < 0) {
                glyph(minus, 0, x)
                x += minus.width
                value = -value
            }
            value %= 100
            if (value >= 10) {
                glyph(digits, value / 10, x)
                x += digits.width
            }
            glyph(digits, value % 10, x)
            x += digits.width
        }
        glyph(unit, if (v.fahrenheit) 1 else 0, x)
    }

    /** The columns the hand covers on row y, as face.c's paint_hand finds them. */
    private fun paintHand(e: Element, degrees: Int, y: Int): Pair<Int, Int>? {
        val (xs, ys) = handCorners(e, degrees)
        val middle = y * 16 + 8
        val crossings = mutableListOf<Int>()
        for (i in 0 until 4) {
            val j = (i + 1) % 4
            if ((ys[i] <= middle) != (ys[j] <= middle)) {
                crossings += xs[i] + (middle - ys[i]) * (xs[j] - xs[i]) / (ys[j] - ys[i])
            }
        }
        if (crossings.size < 2) return null
        return floor16(crossings.min() + 7) to floor16(crossings.max() + 7)
    }

    private fun handCorners(e: Element, degrees: Int): Pair<IntArray, IntArray> {
        val (sine, cosine) = direction(degrees)
        val cx = e.x * 16 + 8
        val cy = e.y * 16 + 8
        val length = e.p[0]
        val tail = e.p[1]
        val half = e.p[2] * 8
        val tipHalf = if (e.flags and FLAG_TAPER != 0) half / 4 else half
        val tipX = cx + sine * length * 16 / 16384
        val tipY = cy - cosine * length * 16 / 16384
        val endX = cx - sine * tail * 16 / 16384
        val endY = cy + cosine * tail * 16 / 16384
        val xs = intArrayOf(endX + cosine * half / 16384, tipX + cosine * tipHalf / 16384, tipX - cosine * tipHalf / 16384, endX - cosine * half / 16384)
        val ys = intArrayOf(endY + sine * half / 16384, tipY + sine * tipHalf / 16384, tipY - sine * tipHalf / 16384, endY - sine * half / 16384)
        return xs to ys
    }

    private fun paintArc(e: Element, key: Int, y: Int, colour: Int, palette: IntArray, row: IntArray) {
        val outer = e.p[0]
        val inner = outer - e.p[1]
        val dy = y - e.y
        if (dy < -outer || dy > outer) return
        val start = (e.s16(2) % 360 + 360) % 360 * 4
        val sweep = e.s16(4) * 4
        val whole = abs(sweep)
        for (x in maxOf(e.x - outer, 0) until minOf(e.x + outer + 1, WIDTH)) {
            val dx = x - e.x
            val distance = dx * dx + dy * dy
            if (distance > outer * outer + outer || (inner > 0 && distance <= inner * inner + inner)) continue
            val angle = compassAngle(dx, dy)
            var along = if (sweep >= 0) angle - start else start - angle
            along = (along % FULL_TURN + FULL_TURN) % FULL_TURN
            if (whole < FULL_TURN && along >= whole) continue
            if (along < key) {
                row[y * WIDTH + x] = colour
            } else if (e.asset2 != NO_COLOUR) {
                row[y * WIDTH + x] = palette[e.asset2]
            }
        }
    }

    private fun glyphIndex(e: Element, asset: Asset, value: Int): Int {
        val low = e.s16(0)
        val high = e.s16(2)
        val span = maxOf(high - low + 1, 1)
        return ((value - low) * asset.glyphs / span).coerceIn(0, asset.glyphs - 1)
    }

    companion object {
        const val WIDTH = 160
        const val HEIGHT = 80
        const val VERSION = 2

        /** The most a face file may be: a face slot on the watch, less its header. */
        const val MAX_FILE = 0x1BFF0

        private const val HEADER_SIZE = 16
        private const val ASSET_SIZE = 8
        private const val ELEMENT_SIZE = 16
        private const val MAX_ASSETS = 64
        private const val MAX_ELEMENTS = 32
        private const val MAX_COLOURS = 16

        private const val ASSET_MASK = 1
        private const val ASSET_RGB332 = 2
        private const val ASSET_INDEX4 = 3
        private const val ASSET_RGB565 = 4

        private const val TYPE_IMAGE = 1
        private const val TYPE_NUMBER = 2
        private const val TYPE_GLYPH = 3
        private const val TYPE_INDICATOR = 4
        private const val TYPE_TEMPERATURE = 5
        private const val TYPE_HAND = 6
        private const val TYPE_ARC = 7
        private const val TYPE_BAR = 8
        private const val TYPE_RECT = 9

        private const val SOURCE_COUNT = 26
        private const val FLAG_BLINK = 0x01
        private const val FLAG_LEADING_ZEROS = 0x02
        private const val FLAG_HIDE_ZERO = 0x04
        private const val FLAG_INVERT = 0x08
        private const val FLAG_VERTICAL = 0x10
        private const val FLAG_REVERSE = 0x20
        private const val FLAG_TAPER = 0x40
        private const val NO_COLOUR = 0xFF
        private const val HIDDEN = Int.MIN_VALUE
        private const val MAX_VALUE = 999_999
        private const val FULL_TURN = 1440

        private val SINE = intArrayOf(
            0, 286, 572, 857, 1143, 1428, 1713, 1997, 2280, 2563,
            2845, 3126, 3406, 3686, 3964, 4240, 4516, 4790, 5063, 5334,
            5604, 5872, 6138, 6402, 6664, 6924, 7182, 7438, 7692, 7943,
            8192, 8438, 8682, 8923, 9162, 9397, 9630, 9860, 10087, 10311,
            10531, 10749, 10963, 11174, 11381, 11585, 11786, 11982, 12176, 12365,
            12551, 12733, 12911, 13085, 13255, 13421, 13583, 13741, 13894, 14044,
            14189, 14330, 14466, 14598, 14726, 14849, 14968, 15082, 15191, 15296,
            15396, 15491, 15582, 15668, 15749, 15826, 15897, 15964, 16026, 16083,
            16135, 16182, 16225, 16262, 16294, 16322, 16344, 16362, 16374, 16382,
            16384,
        )

        private val ARC_TANGENT = intArrayOf(
            0, 4, 7, 11, 14, 18, 21, 25, 29, 32, 36, 39, 42,
            46, 49, 53, 56, 60, 63, 66, 69, 73, 76, 79, 82, 85,
            88, 91, 95, 98, 100, 103, 106, 109, 112, 115, 117, 120, 123,
            125, 128, 131, 133, 136, 138, 140, 143, 145, 147, 150, 152, 154,
            156, 159, 161, 163, 165, 167, 169, 171, 173, 175, 176, 178, 180,
        )

        /** Checks [bytes] as the watch's face_load does. Throws [FaceFormatException] if it would refuse them. */
        fun parse(bytes: ByteArray): FaceFile {
            fun fail(why: String): Nothing = throw FaceFormatException(why)
            if (bytes.size < HEADER_SIZE || bytes.size > MAX_FILE ||
                !bytes.copyOf(4).contentEquals("RWFC".toByteArray()) || bytes.u8(4) != VERSION
            ) {
                fail("not a face file of version $VERSION")
            }
            val assetCount = bytes.u8(5)
            val elementCount = bytes.u8(6)
            val colourCount = bytes.u8(7)
            val tablesEnd = HEADER_SIZE + 3 * colourCount + ASSET_SIZE * assetCount + ELEMENT_SIZE * elementCount
            if (assetCount !in 1..MAX_ASSETS || elementCount !in 1..MAX_ELEMENTS || colourCount !in 2..MAX_COLOURS ||
                bytes.u32(8) != bytes.size || tablesEnd > bytes.size
            ) {
                fail("bad header")
            }
            val crc = CRC32().apply {
                update(bytes, 0, 12)
                update(ByteArray(4))
                update(bytes, 16, bytes.size - 16)
            }
            if (crc.value.toInt() != bytes.u32(12)) fail("CRC doesn't match")

            val face = FaceFile(bytes)
            for (asset in face.assets) {
                if (asset.kind !in ASSET_MASK..ASSET_RGB565) fail("unknown asset kind")
                if (asset.glyphs == 0 || asset.width == 0 || asset.height == 0) fail("empty asset")
                if (asset.offset < tablesEnd || asset.offset > bytes.size ||
                    asset.glyphSize.toLong() * asset.glyphs > bytes.size - asset.offset
                ) {
                    fail("asset outside the file")
                }
            }
            face.elements.forEach { face.check(it) }
            return face
        }

        private fun sourceValue(source: Int, v: FaceValues): Int {
            val value = when (source) {
                1 -> v.hour
                2 -> v.minute
                3 -> v.second
                4 -> v.month
                5 -> v.day
                6 -> v.steps
                7 -> v.batteryPercent.coerceIn(0, 100)
                8 -> if (v.bluetooth) 1 else 0
                9 -> if (v.charging) 1 else 0
                10 -> v.weekday % 7
                11 -> v.year
                12 -> v.hour24 % 24
                13 -> if (v.hour24 % 12 == 0) 12 else v.hour24 % 12
                14 -> if (v.hour24 >= 12) 1 else 0
                15 -> v.hour24 % 12 * 60 + v.minute
                16 -> v.minute * 60 + v.second
                17 -> v.heartRate
                18 -> v.distanceMetres
                19 -> v.kcal
                20 -> if (v.stepGoal > 0) (v.steps.toLong() * 100 / v.stepGoal).toInt() else 0
                21 -> v.stepGoal
                22 -> v.sleepMinutes
                23 -> weatherIcon(v.weatherCode ?: 0)
                24 -> if (v.weatherCode != null) 1 else 0
                25 -> v.hour24 % 24 * 60 + v.minute
                else -> 0
            }
            return value.coerceIn(0, MAX_VALUE)
        }

        private fun filled(value: Int, length: Int, max: Int): Int = (length.toLong() * minOf(value, max) / max).toInt()

        /** The phone's weather code to the face's six icons, as the stock firmware maps them. */
        fun weatherIcon(code: Int): Int = when (code) {
            1 -> 0
            12 -> 1
            in 3..6 -> 2
            in 7..9 -> 3
            2 -> 4
            else -> 5
        }

        private fun shownTemperature(v: FaceValues): Int {
            if (!v.fahrenheit) return v.celsius
            val fifths = v.celsius * 9 + 160
            return if (fifths >= 0) (fifths + 2) / 5 else -((-fifths + 2) / 5)
        }

        private fun direction(degrees: Int): Pair<Int, Int> {
            val d = (degrees % 360 + 360) % 360
            val within = d % 90
            val s = SINE[within]
            val c = SINE[90 - within]
            return when (d / 90) {
                0 -> s to c
                1 -> c to -s
                2 -> -s to -c
                else -> -c to s
            }
        }

        private fun compassAngle(dx: Int, dy: Int): Int {
            val ax = abs(dx)
            val ay = abs(dy)
            if (ax == 0 && ay == 0) return 0
            val angle = if (ay >= ax) ARC_TANGENT[ax * 64 / ay] else FULL_TURN / 4 - ARC_TANGENT[ay * 64 / ax]
            return when {
                dx >= 0 && dy < 0 -> angle
                dx >= 0 -> FULL_TURN / 2 - angle
                dy >= 0 -> FULL_TURN / 2 + angle
                else -> (FULL_TURN - angle) % FULL_TURN
            }
        }

        private fun floor16(value: Int): Int = if (value >= 0) value / 16 else -((-value + 15) / 16)

        private fun abs(value: Int): Int = if (value < 0) -value else value

        private fun rgb565(rgb: Int): Int =
            (rgb shr 8 and 0xF800) or (rgb shr 5 and 0x07E0) or (rgb shr 3 and 0x001F)

        private fun rgb332(p: Int): Int = (p and 0xE0 shl 8) or (p and 0x1C shl 6) or (p and 0x03 shl 3) or 0x18E7

        /** RGB565 to opaque ARGB, filling the low bits as the watch's panel would show them. */
        fun argb(pixel: Int): Int {
            val r = pixel shr 11 and 0x1F
            val g = pixel shr 5 and 0x3F
            val b = pixel and 0x1F
            return (0xFF shl 24) or ((r shl 3 or (r shr 2)) shl 16) or ((g shl 2 or (g shr 4)) shl 8) or (b shl 3 or (b shr 2))
        }

        private fun ByteArray.u8(at: Int): Int = this[at].toInt() and 0xFF
        private fun ByteArray.u16(at: Int): Int = u8(at) or (u8(at + 1) shl 8)
        private fun ByteArray.u32(at: Int): Int = u8(at) or (u8(at + 1) shl 8) or (u8(at + 2) shl 16) or (u8(at + 3) shl 24)
    }

    private fun check(e: Element) {
        fun fail(why: String): Nothing = throw FaceFormatException(why)
        if (e.type !in TYPE_IMAGE..TYPE_RECT || e.source >= SOURCE_COUNT || e.colour >= colourCount) {
            fail("bad element type, source or colour")
        }
        fun asset(index: Int, glyphs: Int) = index < assets.size && assets[index].glyphs >= glyphs
        fun colourOrNone(index: Int) = index < colourCount || index == NO_COLOUR
        val ok = when (e.type) {
            TYPE_IMAGE -> asset(e.asset, e.p[0] + 1)
            TYPE_GLYPH, TYPE_INDICATOR -> asset(e.asset, 1)
            TYPE_NUMBER -> asset(e.asset, 10) && e.p[0] in 1..6
            TYPE_TEMPERATURE -> asset(e.asset, 10) && asset(e.asset2, 1) && asset(e.p[0], 2)
            TYPE_HAND -> e.p[2] >= 1 && e.u16(3) > 0
            TYPE_ARC -> e.p[0] >= 1 && e.p[1] in 1..e.p[0] && e.s16(4) != 0 && e.s16(4) in -360..360 &&
                e.u16(6) > 0 && colourOrNone(e.asset2)
            TYPE_BAR -> e.p[0] >= 1 && e.p[1] >= 1 && e.u16(2) > 0 && colourOrNone(e.asset2)
            else -> e.p[0] >= 1 && e.p[1] >= 1
        }
        if (!ok) fail("element type ${e.type} without what it needs")
    }
}
