package io.github.pegacha.retrowatch.protocol

import java.time.DayOfWeek
import java.time.Month
import java.time.format.TextStyle
import java.util.Locale
import kotlin.math.cos
import kotlin.math.roundToInt
import kotlin.math.sin

/** Fonts the phone draws text in; the app maps each to one of Android's own. */
enum class FaceFont(val label: String) {
    SANS("Sans"),
    CONDENSED("Condensed"),
    BLACK("Black"),
    SERIF("Serif"),
    MONO("Mono"),
    TYPEWRITER("Typewriter"),
    CASUAL("Casual"),
    CURSIVE("Cursive"),
}

/**
 * Draws text into a 1-bit mask: the whole line's height (the same for any text in that font
 * and size, the baseline at the same row). Blank columns at the sides are cut off here. The app draws with
 * Android's fonts; tests use a stand-in.
 */
fun interface GlyphRenderer {
    fun render(text: String, font: FaceFont, sizePx: Int): Mask
}

enum class FaceTemplate(val label: String) {
    DIGITAL("Digital"),
    ANALOG("Analog"),
    POLAR("Polar"),
    BARS("Bars"),
}

/** What a template can show besides the time. */
enum class FaceInfo(val label: String) {
    WEEKDAY("Weekday"),
    DATE("Date"),
    STEPS("Steps"),
    HEART("Heart rate"),
    BATTERY("Battery"),
}

/** A face made from a template and its options. Colours are RGB888. */
data class FaceDesign(
    val template: FaceTemplate = FaceTemplate.DIGITAL,
    val font: FaceFont = FaceFont.SANS,
    /** A family from Google Fonts used in place of [font], or null. */
    val googleFont: String? = null,
    val effect: TextEffect = TextEffect.NONE,
    val background: Int = 0x000000,
    val main: Int = 0xFFD600,
    val accent: Int = 0xFF8C1E,
    val effectColour: Int = 0xFF8C1E,
    val seconds: Boolean = true,
    val info: Set<FaceInfo> = setOf(FaceInfo.WEEKDAY, FaceInfo.DATE, FaceInfo.STEPS, FaceInfo.BATTERY),
)

/** A built face, and what didn't fit on it. */
class BuiltFace(val bytes: ByteArray, val leftOut: Set<FaceInfo>)

/**
 * Builds faces from templates. Text, in the design's font, gets its effect worked out here as a
 * second mask in the effect colour, drawn under it. Names of weekdays and months are in [locale].
 */
class FaceTemplates(private val renderer: GlyphRenderer, private val locale: Locale = Locale.getDefault()) {

    fun build(design: FaceDesign): BuiltFace {
        // The effect's levels: its colour mixed into the background, strongest first.
        val effectLevels = design.effect.strengths.map { mix(design.effectColour, design.background, it) }
        val face = FaceBuilder(listOf(design.background, design.main, design.accent, dim(design)) + effectLevels)
        val text = Text(face, design)
        val leftOut = when (design.template) {
            FaceTemplate.DIGITAL -> digital(face, text, design)
            FaceTemplate.ANALOG -> analog(face, text, design)
            FaceTemplate.POLAR -> polar(face, text, design)
            FaceTemplate.BARS -> bars(face, text, design)
        }
        text.drawOverEffects()
        return BuiltFace(face.toBytes(), leftOut)
    }

    // ---------------------------------------------------------------------------------------
    // Text in the design's font, each piece with its effect under it.

    /** Glyphs of one size, cut to the rows that are used; [top] is the first of those in the line. */
    private class Glyphs(val masks: List<Mask>, val top: Int) {
        val width = masks[0].width
        val height = masks[0].height
    }

    private class Strip(val text: Int, val effect: Int?, val width: Int, val height: Int, val top: Int)

    private inner class Text(val face: FaceBuilder, val design: FaceDesign) {
        val pad = design.effect.padding
        private val made = mutableMapOf<String, Strip>()

        // Effects reach past their text: every text goes over all of them, so none covers a neighbour.
        private val overEffects = mutableListOf<() -> Unit>()

        fun strip(glyphs: Glyphs): Strip {
            val text = face.addMasks(glyphs.masks)
            val effect = if (design.effect == TextEffect.NONE) null
            else face.addShades(glyphs.masks.map { design.effect.under(it) }) { level -> EFFECT_FIRST + level - 1 }
            return Strip(text, effect, glyphs.width, glyphs.height, glyphs.top)
        }

        fun drawOverEffects() = overEffects.forEach { draw -> draw() }

        // Each strip once, however many elements use it.
        fun digits(sizePx: Int) = made.getOrPut("digits $sizePx") { strip(digitMasks(design.font, sizePx)) }

        fun names(names: List<String>, sizePx: Int) =
            made.getOrPut("$names $sizePx") { strip(nameMasks(names, design.font, sizePx)) }

        fun number(x: Int, y: Int, s: Strip, source: Int, places: Int, colour: Int = MAIN, flags: Int = 0, advance: Int = s.width) {
            s.effect?.let { face.number(x - pad, y - pad, it, source, places, advance, MAIN, flags) }
            overEffects += { face.number(x, y, s.text, source, places, advance, colour, flags) }
        }

        fun glyph(x: Int, y: Int, s: Strip, source: Int, low: Int, high: Int, colour: Int = MAIN) {
            s.effect?.let { face.glyph(x - pad, y - pad, it, source, low, high, MAIN) }
            overEffects += { face.glyph(x, y, s.text, source, low, high, colour) }
        }

        fun image(x: Int, y: Int, s: Strip, colour: Int = MAIN, flags: Int = 0) {
            s.effect?.let { face.image(x - pad, y - pad, it, colour = MAIN, flags = flags) }
            overEffects += { face.image(x, y, s.text, colour = colour, flags = flags) }
        }

        fun icon(x: Int, y: Int, icon: Mask) {
            val asset = face.addMasks(listOf(icon))
            overEffects += { face.image(x, y, asset, colour = ACCENT) }
        }
    }

    /** The digits 0-9, each centred in a cell as wide as the widest, rows cut to the ink. */
    private fun digitMasks(font: FaceFont, sizePx: Int): Glyphs =
        sameSize((0..9).map { renderer.render(it.toString(), font, sizePx) }, centred = true)

    private fun nameMasks(names: List<String>, font: FaceFont, sizePx: Int): Glyphs =
        sameSize(names.map { renderer.render(it, font, sizePx) }, centred = false)

    /** Masks cut to the rows any of them uses, then made as wide as the widest. */
    private fun sameSize(masks: List<Mask>, centred: Boolean): Glyphs {
        val inked = masks.flatMap { m -> (0 until m.height).filter { y -> (0 until m.width).any { m[it, y] } } }
        val top = inked.minOrNull() ?: 0
        val bottom = inked.maxOrNull() ?: 0
        val lefts = masks.map { m -> (0 until m.width).firstOrNull { x -> (0 until m.height).any { m[x, it] } } ?: 0 }
        val rights = masks.map { m -> (m.width - 1 downTo 0).firstOrNull { x -> (0 until m.height).any { m[x, it] } } ?: 0 }
        val inkWidths = masks.indices.map { rights[it] - lefts[it] + 1 }
        val width = inkWidths.max().coerceIn(1, 255)
        val height = (bottom - top + 1).coerceIn(1, 255)
        val cut = masks.mapIndexed { i, m ->
            val out = Mask(width, height)
            val shift = if (centred) (width - inkWidths[i]) / 2 else 0
            for (y in 0 until height) for (x in 0 until inkWidths[i]) {
                if (m[lefts[i] + x, top + y]) out[x + shift, y] = true
            }
            out
        }
        return Glyphs(cut, top)
    }

    private fun weekdayNames() = DayOfWeek.entries.let { days ->
        // Sunday first, as the watch counts.
        listOf(days.last()) + days.dropLast(1)
    }.let { days -> shortNames(days.map { it.getDisplayName(TextStyle.SHORT, locale) }) }

    private fun monthNames() = shortNames(Month.entries.map { it.getDisplayName(TextStyle.SHORT, locale) })

    /**
     * Some languages' "short" names are the whole word ("domingo"): three letters, or four where
     * three would be the same as another's (French "juin" and "juillet").
     */
    private fun shortNames(names: List<String>): List<String> {
        val whole = names.map { it.trimEnd('.').uppercase(locale) }
        val clashing = whole.groupingBy { it.take(3) }.eachCount().filterValues { it > 1 }.keys
        return whole.map { if (it.take(3) in clashing) it.take(4) else it.take(3) }
    }

    // ---------------------------------------------------------------------------------------
    // Information beside or under the time.

    /** A column from [x] down, a row per item; the battery as a bar on the right edge. */
    private fun infoColumn(face: FaceBuilder, text: Text, design: FaceDesign, x: Int): Set<FaceInfo> {
        val leftOut = mutableSetOf<FaceInfo>()
        val right = if (FaceInfo.BATTERY in design.info) WIDTH - 6 else WIDTH
        if (FaceInfo.BATTERY in design.info) {
            face.bar(WIDTH - 4, 6, 3, HEIGHT - 12, FaceBuilder.BATTERY, 100, colour = MAIN, track = DIM, flags = FaceBuilder.VERTICAL)
        }
        var y = 4
        for (info in design.info.sorted().filter { it != FaceInfo.BATTERY }) {
            val above = aboveDigits(text, info)
            val height = if (y + SMALL_TEXT <= HEIGHT) drawInfo(text, design, info, x, y + above, right - x)?.plus(above) else null
            if (height == null) {
                leftOut += info
            } else {
                y += height + 5
            }
        }
        return leftOut
    }

    /** A row along the bottom from the left, the battery at the right end. */
    private fun infoRow(face: FaceBuilder, text: Text, design: FaceDesign, y: Int): Set<FaceInfo> {
        val leftOut = mutableSetOf<FaceInfo>()
        var right = WIDTH - 2
        if (FaceInfo.BATTERY in design.info) {
            face.bar(WIDTH - 16, y + 3, 14, 7, FaceBuilder.BATTERY, 100, colour = MAIN, track = DIM)
            right = WIDTH - 20
        }
        var x = 2 + text.pad
        for (info in design.info.sorted().filter { it != FaceInfo.BATTERY }) {
            val width = measureInfo(text, design, info)
            if (x + width > right) {
                leftOut += info
                continue
            }
            drawInfo(text, design, info, x, y, width)
            x += width + 7
        }
        return leftOut
    }

    private fun measureInfo(text: Text, design: FaceDesign, info: FaceInfo, size: Int = SMALL_TEXT): Int = when (info) {
        FaceInfo.WEEKDAY -> nameMasks(weekdayNames(), design.font, size).width
        FaceInfo.DATE -> 2 * digitMasks(design.font, size).width + DATE_GAP + 2 * text.pad + nameMasks(monthNames(), design.font, size).width
        FaceInfo.STEPS -> STEP_ICON.width + 2 + 5 * digitMasks(design.font, size).width
        FaceInfo.HEART -> HEART_ICON.width + 2 + 3 * digitMasks(design.font, size).width
        FaceInfo.BATTERY -> 14
    }

    /** How far an item's names reach over the digits' top: the accent of "SÁB". */
    private fun aboveDigits(text: Text, info: FaceInfo): Int {
        val names = when (info) {
            FaceInfo.WEEKDAY -> weekdayNames()
            FaceInfo.DATE -> monthNames()
            else -> return 0
        }
        return maxOf(0, text.digits(SMALL_TEXT).top - text.names(names, SMALL_TEXT).top)
    }

    /**
     * Draws one item with the top of its digits at [y], names on the same baseline. Returns how
     * far it reaches below that, or null if it doesn't fit in [width].
     */
    private fun drawInfo(text: Text, design: FaceDesign, info: FaceInfo, x: Int, y: Int, width: Int): Int? {
        if (measureInfo(text, design, info) > width) return null
        val digits = text.digits(SMALL_TEXT)
        fun name(x: Int, names: List<String>, source: Int, first: Int, last: Int, colour: Int): Int {
            val strip = text.names(names, SMALL_TEXT)
            val shift = strip.top - digits.top
            text.glyph(x, y + shift, strip, source, first, last, colour)
            return shift + strip.height
        }
        return when (info) {
            FaceInfo.WEEKDAY -> name(x, weekdayNames(), FaceBuilder.WEEKDAY, 0, 6, ACCENT)
            FaceInfo.DATE -> {
                text.number(x, y, digits, FaceBuilder.DAY, 2)
                val months = name(x + 2 * digits.width + DATE_GAP + 2 * text.pad, monthNames(), FaceBuilder.MONTH, 1, 12, MAIN)
                maxOf(digits.height, months)
            }
            FaceInfo.STEPS -> {
                text.icon(x, y + (digits.height - STEP_ICON.height) / 2, STEP_ICON)
                text.number(x + STEP_ICON.width + 2, y, digits, FaceBuilder.STEPS, 5)
                digits.height
            }
            FaceInfo.HEART -> {
                text.icon(x, y + (digits.height - HEART_ICON.height) / 2, HEART_ICON)
                text.number(x + HEART_ICON.width + 2, y, digits, FaceBuilder.HEART, 3, flags = FaceBuilder.HIDE_ZERO)
                digits.height
            }
            FaceInfo.BATTERY -> 0
        }
    }

    // ---------------------------------------------------------------------------------------
    // The templates.

    /** Large HH:MM across the top, seconds smaller beside them, the rest along the bottom. */
    private fun digital(face: FaceBuilder, text: Text, design: FaceDesign): Set<FaceInfo> {
        val secondsWidth = if (design.seconds) 2 * digitMasks(design.font, SECONDS_TEXT).width + 4 else 0
        val room = WIDTH - 4 - secondsWidth - 2 * text.pad
        // The largest size whose HH:MM fits.
        var size = BIG_TEXT
        while (size > 16) {
            val digit = digitMasks(design.font, size)
            val colon = nameMasks(listOf(":"), design.font, size)
            if (4 * (digit.width + 1) + colon.width + 2 <= room && digit.height <= 50) break
            size -= 2
        }
        val digits = text.digits(size)
        val colon = text.names(listOf(":"), size)
        val advance = digits.width + 1
        val top = 4 + text.pad
        var x = 2 + text.pad
        text.number(x, top, digits, FaceBuilder.HOUR, 2, flags = FaceBuilder.LEADING_ZEROS, advance = advance)
        x += 2 * advance
        text.image(x, top + (digits.height - colon.height) / 2, colon, colour = ACCENT, flags = FaceBuilder.BLINK)
        x += colon.width + 2
        text.number(x, top, digits, FaceBuilder.MINUTE, 2, flags = FaceBuilder.LEADING_ZEROS, advance = advance)
        x += 2 * advance + 2
        if (design.seconds) {
            val small = text.digits(SECONDS_TEXT)
            text.number(x, top + digits.height - small.height, small, FaceBuilder.SECOND, 2, colour = ACCENT, flags = FaceBuilder.LEADING_ZEROS)
        }
        return infoRow(face, text, design, HEIGHT - 16)
    }

    /** A dial on the left with hands; the information in a column on the right. */
    private fun analog(face: FaceBuilder, text: Text, design: FaceDesign): Set<FaceInfo> {
        val (minor, major) = dialMarks()
        face.image(0, 0, face.addMasks(listOf(minor)), colour = DIM)
        face.image(0, 0, face.addMasks(listOf(major)), colour = ACCENT)
        val leftOut = infoColumn(face, text, design, DIAL + 6)
        face.hand(CENTRE, CENTRE, FaceBuilder.HALF_DAY_MINUTES, 720, length = 20, width = 4, colour = MAIN)
        face.hand(CENTRE, CENTRE, FaceBuilder.HOUR_SECONDS, 3600, length = 31, width = 3, colour = MAIN)
        if (design.seconds) {
            face.hand(CENTRE, CENTRE, FaceBuilder.SECOND, 60, length = 34, tail = 8, width = 1, colour = ACCENT)
        }
        face.arc(CENTRE, CENTRE, 3, 3, 0, 1, colour = ACCENT, track = ACCENT)
        return leftOut
    }

    /** Rings for the hours, minutes and seconds, the time small in the middle. */
    private fun polar(face: FaceBuilder, text: Text, design: FaceDesign): Set<FaceInfo> {
        face.arc(CENTRE, CENTRE, 38, 7, FaceBuilder.HALF_DAY_MINUTES, 720, colour = MAIN, track = DIM)
        face.arc(CENTRE, CENTRE, 29, 7, FaceBuilder.HOUR_SECONDS, 3600, colour = ACCENT, track = DIM)
        if (design.seconds) face.arc(CENTRE, CENTRE, 20, 4, FaceBuilder.SECOND, 60, colour = MAIN, track = DIM)
        val digits = text.digits(CENTRE_TEXT)
        val colon = text.names(listOf(":"), CENTRE_TEXT)
        val width = 4 * digits.width + colon.width + 2
        var x = CENTRE - width / 2
        val y = CENTRE - digits.height / 2
        text.number(x, y, digits, FaceBuilder.HOUR, 2, flags = FaceBuilder.LEADING_ZEROS)
        x += 2 * digits.width + 1
        text.image(x, y + (digits.height - colon.height) / 2, colon, flags = FaceBuilder.BLINK)
        x += colon.width + 1
        text.number(x, y, digits, FaceBuilder.MINUTE, 2, flags = FaceBuilder.LEADING_ZEROS)
        return infoColumn(face, text, design, DIAL + 6)
    }

    /** The hours, minutes and seconds as bars with their numbers; the rest along the bottom. */
    private fun bars(face: FaceBuilder, text: Text, design: FaceDesign): Set<FaceInfo> {
        val digits = text.digits(BAR_TEXT)
        val rows = if (design.seconds) listOf(FaceBuilder.HOUR to 24, FaceBuilder.MINUTE to 60, FaceBuilder.SECOND to 60)
        else listOf(FaceBuilder.HOUR to 24, FaceBuilder.MINUTE to 60)
        val numberWidth = 2 * digits.width + 2 * text.pad
        val barWidth = WIDTH - 6 - numberWidth - 4
        val pitch = if (design.seconds) 17 else 24
        rows.forEachIndexed { i, (source, maximum) ->
            val y = 4 + i * pitch
            val height = pitch - 6
            // Hours count to 24 whatever the hour format, so the bar is the same either way.
            val barSource = if (source == FaceBuilder.HOUR) HOUR24 else source
            face.bar(2, y, barWidth, height, barSource, maximum, colour = if (i % 2 == 0) MAIN else ACCENT, track = DIM)
            text.number(2 + barWidth + 4 + text.pad, y + (height - digits.height) / 2, digits, source, 2, flags = FaceBuilder.LEADING_ZEROS)
        }
        return infoRow(face, text, design, HEIGHT - 16)
    }

    /** The dial's marks: every minute small, every five minutes larger. */
    private fun dialMarks(): Pair<Mask, Mask> {
        val minor = Mask(DIAL, DIAL)
        val major = Mask(DIAL, DIAL)
        for (tick in 0 until 60) {
            val angle = Math.toRadians(tick * 6.0)
            val big = tick % 5 == 0
            val inner = if (tick % 15 == 0) 31.0 else if (big) 33.0 else 35.0
            val target = if (big) major else minor
            var r = inner
            while (r <= 38.0) {
                val x = (CENTRE + r * sin(angle)).roundToInt()
                val y = (CENTRE - r * cos(angle)).roundToInt()
                target[x, y] = true
                if (big) target[x + 1, y] = true
                r += 0.5
            }
        }
        return minor to major
    }

    private fun dim(design: FaceDesign): Int = mix(design.main, design.background, 25)

    /** [top] over [under] at [percent] %. */
    private fun mix(top: Int, under: Int, percent: Int): Int {
        fun channel(shift: Int) = ((top shr shift and 0xFF) * percent + (under shr shift and 0xFF) * (100 - percent) + 50) / 100
        return channel(16) shl 16 or (channel(8) shl 8) or channel(0)
    }

    private companion object {
        const val WIDTH = 160
        const val HEIGHT = 80
        const val DIAL = 80
        const val CENTRE = 40

        // Palette slots.
        const val MAIN = 1
        const val ACCENT = 2
        const val DIM = 3
        const val EFFECT_FIRST = 4  // the effect's levels, strongest first

        const val HOUR24 = 12
        const val DATE_GAP = 4

        // Text sizes, in pixels.
        const val BIG_TEXT = 50
        const val SECONDS_TEXT = 16
        const val SMALL_TEXT = 13
        const val CENTRE_TEXT = 11
        const val BAR_TEXT = 12

        val STEP_ICON = Mask.fromRows(
            ".XX...",
            "XXX...",
            "XXX.XX",
            ".X..XX",
            "....XX",
            "....X.",
        )
        val HEART_ICON = Mask.fromRows(
            "..XX.XX..",
            ".XXXXXXX.",
            ".XXXXXXX.",
            "..XXXXX..",
            "...XXX...",
            "....X....",
        )
    }
}
