package io.github.pegacha.retrowatch.protocol

import java.io.ByteArrayOutputStream
import java.util.zip.CRC32

/**
 * A 1-bit picture: [lit] row by row. Text, icons and dial marks are masks; the watch draws a
 * mask's lit pixels in the element's colour and leaves the rest transparent.
 */
class Mask(val width: Int, val height: Int, val lit: BooleanArray = BooleanArray(width * height)) {
    init {
        require(width in 1..255 && height in 1..255 && lit.size == width * height) { "a mask is 1-255 × 1-255 pixels" }
    }

    operator fun get(x: Int, y: Int): Boolean = x in 0 until width && y in 0 until height && lit[y * width + x]

    operator fun set(x: Int, y: Int, on: Boolean) {
        if (x in 0 until width && y in 0 until height) lit[y * width + x] = on
    }

    /** The bytes the face format wants: column by column, 8 rows a byte, the top row in bit 0. */
    fun toFaceBytes(): ByteArray {
        val bands = (height + 7) / 8
        val out = ByteArray(width * bands)
        for (y in 0 until height) for (x in 0 until width) {
            if (lit[y * width + x]) {
                val at = (y shr 3) * width + x
                out[at] = (out[at].toInt() or (1 shl (y and 7))).toByte()
            }
        }
        return out
    }

    /** This mask inside a bigger one, [left] and [top] in from its edges. */
    fun placedIn(width: Int, height: Int, left: Int, top: Int): Mask {
        val out = Mask(width, height)
        for (y in 0 until this.height) for (x in 0 until this.width) if (this[x, y]) out[x + left, y + top] = true
        return out
    }

    companion object {
        /** A mask from rows of text: 'X' is lit. */
        fun fromRows(vararg rows: String): Mask {
            val mask = Mask(rows[0].length, rows.size)
            rows.forEachIndexed { y, row -> row.forEachIndexed { x, c -> mask[x, y] = c == 'X' } }
            return mask
        }
    }
}

/**
 * A picture in levels, row by row: 0 is transparent, 1 and up a level of an effect, nearest the
 * text first. The face keeps it as palette indices (a 16-colour picture), each level drawn in its
 * own colour.
 */
class Shade(val width: Int, val height: Int, val level: IntArray = IntArray(width * height)) {
    init {
        require(width in 1..255 && height in 1..255 && level.size == width * height) { "a shade is 1-255 × 1-255 pixels" }
    }

    operator fun get(x: Int, y: Int): Int = if (x in 0 until width && y in 0 until height) level[y * width + x] else 0

    /** As the face format wants it: palette index [slotOf] each level, two pixels a byte, rows padded. */
    fun toFaceBytes(slotOf: (Int) -> Int): ByteArray {
        val rowBytes = (width + 1) / 2
        val out = ByteArray(rowBytes * height)
        for (y in 0 until height) for (x in 0 until width) {
            val l = level[y * width + x]
            if (l == 0) continue
            val slot = slotOf(l) and 0x0F
            val at = y * rowBytes + x / 2
            out[at] = (out[at].toInt() or if (x % 2 == 0) slot shl 4 else slot).toByte()
        }
        return out
    }
}

/**
 * Text effects, chosen as presets: each is worked out once on the phone, as a picture under the
 * text, so the watch only draws layers. One effect at a time. An effect's levels are its colour
 * mixed into the face's background by [strengths] (percent, nearest the text first): on a plain
 * background that is what see-through would look like.
 */
enum class TextEffect(val label: String, internal val padding: Int, val strengths: List<Int>) {
    NONE("None", 0, emptyList()),
    SHADOW("Drop shadow", 2, listOf(60)),
    GLOW("Soft glow", 3, listOf(70, 45, 20)),
    OUTLINE("Outline", 1, listOf(100));

    /**
     * The effect for [text]: [padding] pixels bigger on every side, so it's drawn [padding]
     * pixels up and left of the text.
     */
    fun under(text: Mask): Shade {
        val p = padding
        val out = Shade(text.width + 2 * p, text.height + 2 * p)
        if (this == NONE) return out
        for (y in 0 until out.height) for (x in 0 until out.width) {
            out.level[y * out.width + x] = when (this) {
                SHADOW -> if (text[x - p - SHADOW_OFFSET, y - p - SHADOW_OFFSET]) 1 else 0
                // Rings by distance from the nearest lit pixel: round, fading outwards.
                else -> ringOf(nearest(text, x - p, y - p, p))
            }
        }
        return out
    }

    /** The squared distance to the nearest lit pixel of [text] within [reach], or -1. */
    private fun nearest(text: Mask, x: Int, y: Int, reach: Int): Int {
        var best = -1
        for (dy in -reach..reach) for (dx in -reach..reach) {
            if (text[x + dx, y + dy]) {
                val d = dx * dx + dy * dy
                if (best < 0 || d < best) best = d
            }
        }
        return best
    }

    // Ring k holds distances up to k (k² + k, for round edges); none beyond the last.
    private fun ringOf(distance: Int): Int {
        if (distance < 0) return 0
        for (k in 1..strengths.size) if (distance <= k * k + k) return k
        return 0
    }

    private companion object {
        const val SHADOW_OFFSET = 2
    }
}

/**
 * Writes a RetroWatch face file (format version 2): the Kotlin counterpart of
 * firmware/faces/rwf.py, and the format in firmware/faces/README.md.
 */
class FaceBuilder(colours: List<Int>) {

    private class Asset(val kind: Int, val width: Int, val height: Int, val glyphs: List<ByteArray>)

    private val colours = colours.toList()
    private val assets = mutableListOf<Asset>()
    private val elements = mutableListOf<ByteArray>()

    init {
        require(this.colours.size in 2..16) { "2 to 16 colours" }
    }

    val elementCount: Int get() = elements.size

    /** A strip of same-sized masks: a font's digits, a set of names, an icon. Returns its index. */
    fun addMasks(glyphs: List<Mask>): Int {
        require(glyphs.isNotEmpty() && glyphs.size <= 255)
        val width = glyphs[0].width
        val height = glyphs[0].height
        require(glyphs.all { it.width == width && it.height == height }) { "every glyph the same size" }
        assets += Asset(ASSET_MASK, width, height, glyphs.map { it.toFaceBytes() })
        return assets.size - 1
    }

    /** A strip of same-sized shades (text effects), each level drawn in palette colour [slotOf] it. */
    fun addShades(glyphs: List<Shade>, slotOf: (Int) -> Int): Int {
        require(glyphs.isNotEmpty() && glyphs.size <= 255)
        val width = glyphs[0].width
        val height = glyphs[0].height
        require(glyphs.all { it.width == width && it.height == height }) { "every glyph the same size" }
        assets += Asset(ASSET_INDEX4, width, height, glyphs.map { it.toFaceBytes(slotOf) })
        return assets.size - 1
    }

    fun maskWidth(asset: Int): Int = assets[asset].width

    fun maskHeight(asset: Int): Int = assets[asset].height

    private fun add(type: Int, source: Int, flags: Int, colour: Int, x: Int, y: Int, asset: Int = 0, asset2: Int = 0, params: ByteArray = ByteArray(0)) {
        require(colour in colours.indices) { "colour $colour" }
        require(x in 0..255 && y in 0..255) { "position $x, $y" }
        val element = ByteArray(16)
        element[0] = type.toByte()
        element[1] = source.toByte()
        element[2] = flags.toByte()
        element[3] = colour.toByte()
        element[4] = x.toByte()
        element[5] = y.toByte()
        element[6] = asset.toByte()
        element[7] = asset2.toByte()
        params.copyInto(element, 8)
        elements += element
    }

    fun image(x: Int, y: Int, asset: Int, glyph: Int = 0, colour: Int = 1, flags: Int = 0) =
        add(IMAGE, 0, flags, colour, x, y, asset, params = byteArrayOf(glyph.toByte()))

    fun number(x: Int, y: Int, digits: Int, source: Int, places: Int, advance: Int = 0, colour: Int = 1, flags: Int = 0) =
        add(NUMBER, source, flags, colour, x, y, digits, params = byteArrayOf(places.toByte(), advance.toByte()))

    /** Glyph (value − low) × glyphs / (high − low + 1): a weekday's name, a month's, a level. */
    fun glyph(x: Int, y: Int, asset: Int, source: Int, low: Int, high: Int, colour: Int = 1, flags: Int = 0) =
        add(GLYPH, source, flags, colour, x, y, asset, params = signed16(low) + signed16(high))

    fun indicator(x: Int, y: Int, asset: Int, source: Int, colour: Int = 1, flags: Int = 0) =
        add(INDICATOR, source, flags, colour, x, y, asset)

    /** A hand turning once as the value goes from 0 to [fullTurn]. */
    fun hand(centreX: Int, centreY: Int, source: Int, fullTurn: Int, length: Int, width: Int, tail: Int = 0, colour: Int = 1, flags: Int = 0) =
        add(HAND, source, flags, colour, centreX, centreY, params = byteArrayOf(length.toByte(), tail.toByte(), width.toByte()) + unsigned16(fullTurn))

    /**
     * A ring segment from [start] degrees (0 = 12 o'clock, clockwise) over [sweep] degrees, filled
     * as the value goes to [maximum], the rest in [track] (or nothing).
     */
    fun arc(centreX: Int, centreY: Int, radius: Int, thickness: Int, source: Int, maximum: Int, start: Int = 0, sweep: Int = 360, colour: Int = 1, track: Int = NO_COLOUR) =
        add(ARC, source, 0, colour, centreX, centreY, asset2 = track,
            params = byteArrayOf(radius.toByte(), thickness.toByte()) + signed16(start) + signed16(sweep) + unsigned16(maximum))

    fun bar(x: Int, y: Int, width: Int, height: Int, source: Int, maximum: Int, colour: Int = 1, track: Int = NO_COLOUR, flags: Int = 0) =
        add(BAR, source, flags, colour, x, y, asset2 = track, params = byteArrayOf(width.toByte(), height.toByte()) + unsigned16(maximum))

    fun rect(x: Int, y: Int, width: Int, height: Int, colour: Int = 1) =
        add(RECT, 0, 0, colour, x, y, params = byteArrayOf(width.toByte(), height.toByte()))

    fun toBytes(): ByteArray {
        require(assets.isNotEmpty() && elements.size in 1..MAX_ELEMENTS) { "1 to $MAX_ELEMENTS elements and an asset" }
        val tables = HEADER_SIZE + 3 * colours.size + ASSET_SIZE * assets.size + ELEMENT_SIZE * elements.size
        val body = ByteArrayOutputStream()
        colours.forEach { rgb -> body.write(byteArrayOf((rgb shr 16).toByte(), (rgb shr 8).toByte(), rgb.toByte())) }
        var offset = tables
        for (asset in assets) {
            body.write(byteArrayOf(asset.kind.toByte(), asset.glyphs.size.toByte(), asset.width.toByte(), asset.height.toByte()))
            body.write(unsigned32(offset))
            offset += asset.glyphs.sumOf { it.size }
        }
        elements.forEach { body.write(it) }
        assets.forEach { asset -> asset.glyphs.forEach { body.write(it) } }

        val size = HEADER_SIZE + body.size()
        require(size <= FaceFile.MAX_FILE) { "the face is $size bytes; a face slot takes ${FaceFile.MAX_FILE}" }
        val header = byteArrayOf('R'.code.toByte(), 'W'.code.toByte(), 'F'.code.toByte(), 'C'.code.toByte(),
            VERSION.toByte(), assets.size.toByte(), elements.size.toByte(), colours.size.toByte()) + unsigned32(size)
        val crc = CRC32().apply {
            update(header)
            update(ByteArray(4))
            update(body.toByteArray())
        }
        return header + unsigned32(crc.value.toInt()) + body.toByteArray()
    }

    companion object {
        const val VERSION = 2
        const val MAX_ELEMENTS = 32
        const val NO_COLOUR = 0xFF

        // Element types.
        private const val IMAGE = 1
        private const val NUMBER = 2
        private const val GLYPH = 3
        private const val INDICATOR = 4
        private const val HAND = 6
        private const val ARC = 7
        private const val BAR = 8
        private const val RECT = 9
        private const val ASSET_MASK = 1
        private const val ASSET_INDEX4 = 3

        private const val HEADER_SIZE = 16
        private const val ASSET_SIZE = 8
        private const val ELEMENT_SIZE = 16

        // Data sources (firmware/faces/README.md).
        const val HOUR = 1
        const val MINUTE = 2
        const val SECOND = 3
        const val MONTH = 4
        const val DAY = 5
        const val STEPS = 6
        const val BATTERY = 7
        const val BLUETOOTH = 8
        const val CHARGING = 9
        const val WEEKDAY = 10
        const val HALF_DAY_MINUTES = 15
        const val HOUR_SECONDS = 16
        const val HEART = 17
        const val GOAL_PERCENT = 20

        // Flags.
        const val BLINK = 0x01
        const val LEADING_ZEROS = 0x02
        const val HIDE_ZERO = 0x04
        const val VERTICAL = 0x10
        const val TAPER = 0x40

        private fun signed16(value: Int) = byteArrayOf(value.toByte(), (value shr 8).toByte())
        private fun unsigned16(value: Int) = byteArrayOf(value.toByte(), (value shr 8).toByte())
        private fun unsigned32(value: Int) = byteArrayOf(value.toByte(), (value shr 8).toByte(), (value shr 16).toByte(), (value shr 24).toByte())
    }
}
