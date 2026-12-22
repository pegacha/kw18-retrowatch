package io.github.pegacha.retrowatch.protocol

import java.awt.Font
import java.awt.RenderingHints
import java.awt.image.BufferedImage
import java.io.File
import java.util.Locale
import javax.imageio.ImageIO
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test

/**
 * Faces built from templates, with every option, check out as the watch checks them; text
 * effects are the masks they should be; and the transfer's packets are as the firmware reads them.
 */
class FaceTemplatesTest {

    /** Text drawn with the JVM's own fonts, as Android's would be: a stand-in for the app's renderer. */
    private val awt = GlyphRenderer { text, font, sizePx ->
        val awtFont = Font(
            when (font) {
                FaceFont.SERIF, FaceFont.TYPEWRITER -> Font.SERIF
                FaceFont.MONO -> Font.MONOSPACED
                else -> Font.SANS_SERIF
            },
            Font.BOLD,
            sizePx,
        )
        val probe = BufferedImage(1, 1, BufferedImage.TYPE_BYTE_GRAY).createGraphics().apply { this.font = awtFont }
        val metrics = probe.fontMetrics
        val width = metrics.stringWidth(text).coerceIn(1, 255)
        val height = metrics.height.coerceIn(1, 255)
        val image = BufferedImage(width, height, BufferedImage.TYPE_BYTE_GRAY)
        image.createGraphics().apply {
            setRenderingHint(RenderingHints.KEY_TEXT_ANTIALIASING, RenderingHints.VALUE_TEXT_ANTIALIAS_ON)
            this.font = awtFont
            drawString(text, 0, metrics.ascent)
        }
        val mask = Mask(width, height)
        for (y in 0 until height) for (x in 0 until width) mask[x, y] = image.raster.getSample(x, y, 0) >= 128
        mask
    }

    private val values = FaceValues(
        hour = 10, minute = 9, second = 36, month = 12, day = 20, steps = 6420, batteryPercent = 64,
        bluetooth = true, charging = false, weatherCode = 2, celsius = 11, fahrenheit = false,
        hour24 = 10, weekday = 0, heartRate = 72,
    )

    @Test
    fun everyTemplateWithEveryOptionChecksOut() {
        val templates = FaceTemplates(awt, Locale.ENGLISH)
        val subsets = (0 until (1 shl FaceInfo.entries.size)).map { bits ->
            FaceInfo.entries.filterIndexed { i, _ -> bits shr i and 1 == 1 }.toSet()
        }
        for (template in FaceTemplate.entries) for (effect in TextEffect.entries) for (seconds in listOf(true, false)) {
            for (info in subsets) {
                val design = FaceDesign(template = template, effect = effect, seconds = seconds, info = info)
                val built = templates.build(design)
                val face = FaceFile.parse(built.bytes)
                face.render(values)
                assertTrue("$design leaves out more than it was given", built.leftOut.all { it in info })
            }
        }
    }

    @Test
    fun everyFontBuilds() {
        val templates = FaceTemplates(awt, Locale.ENGLISH)
        for (font in FaceFont.entries) for (template in FaceTemplate.entries) {
            FaceFile.parse(templates.build(FaceDesign(template = template, font = font, effect = TextEffect.GLOW)).bytes)
        }
    }

    @Test
    fun weekdayNamesFollowTheLanguage() {
        val names = mutableListOf<String>()
        val recording = GlyphRenderer { text, font, size -> names += text; awt.render(text, font, size) }
        FaceTemplates(recording, Locale.forLanguageTag("pt-PT")).build(FaceDesign(info = setOf(FaceInfo.WEEKDAY)))
        assertTrue(names.toString(), "DOM" in names && "SEG" in names)
    }

    @Test
    fun namesThatStartAlikeStayApart() {
        val names = mutableListOf<String>()
        val recording = GlyphRenderer { text, font, size -> names += text; awt.render(text, font, size) }
        FaceTemplates(recording, Locale.FRENCH).build(FaceDesign(info = setOf(FaceInfo.DATE)))
        assertTrue(names.toString(), "JUIN" in names && "JUIL" in names && "MAR" in names)
    }

    /** Accents (SÁB, FÉV, AOÛ) reach over the digits: still on the screen, with every effect. */
    @Test
    fun accentedNamesFit() {
        for (locale in listOf(Locale.forLanguageTag("pt-PT"), Locale.FRENCH, Locale.GERMAN)) {
            for (template in FaceTemplate.entries) for (effect in TextEffect.entries) {
                val built = FaceTemplates(awt, locale).build(FaceDesign(template = template, effect = effect))
                FaceFile.parse(built.bytes).render(values)
            }
        }
    }

    @Test
    fun theDefaultFacesFitEverything() {
        val templates = FaceTemplates(awt, Locale.ENGLISH)
        for (template in FaceTemplate.entries) {
            val built = templates.build(FaceDesign(template = template))
            assertEquals("$template", emptySet<FaceInfo>(), built.leftOut)
        }
    }

    /** Previews to look at: build/face-previews/TEMPLATE-EFFECT.png, three times the size. */
    @Test
    fun writesPreviews() {
        val out = File("build/face-previews").apply { mkdirs() }
        val templates = FaceTemplates(awt, Locale.forLanguageTag("pt-PT"))
        for (template in FaceTemplate.entries) for (effect in TextEffect.entries) {
            val design = FaceDesign(template = template, effect = effect, info = FaceInfo.entries.toSet())
            val pixels = FaceFile.parse(templates.build(design).bytes).render(values)
            val image = BufferedImage(FaceFile.WIDTH * 3, FaceFile.HEIGHT * 3, BufferedImage.TYPE_INT_RGB)
            for (y in 0 until image.height) for (x in 0 until image.width) image.setRGB(x, y, pixels[(y / 3) * FaceFile.WIDTH + x / 3])
            ImageIO.write(image, "png", File(out, "${template.name.lowercase()}-${effect.name.lowercase()}.png"))
        }
    }

    private fun levels(vararg rows: String) = rows.joinToString("").map { if (it == '.') 0 else it.digitToInt() }.toIntArray()

    @Test
    fun effectsAreLevelsUnderTheText() {
        val dot = Mask.fromRows("X")
        assertArrayEquals(levels(".....", ".....", ".....", ".....", "....1"), TextEffect.SHADOW.under(dot).level)
        assertArrayEquals(levels("111", "111", "111"), TextEffect.OUTLINE.under(dot).level)
        // Rings fading outwards, round.
        assertArrayEquals(
            levels(
                "..333..",
                ".32223.",
                "3211123",
                "3211123",
                "3211123",
                ".32223.",
                "..333..",
            ),
            TextEffect.GLOW.under(dot).level,
        )
        assertEquals(0, TextEffect.NONE.under(dot).level.count { it != 0 })
        assertEquals(listOf(70, 45, 20), TextEffect.GLOW.strengths)
    }

    @Test
    fun shadesArePaletteIndicesTwoPixelsAByte() {
        val shade = Shade(3, 1, intArrayOf(1, 0, 2))
        assertArrayEquals(byteArrayOf(0x40, 0x50), shade.toFaceBytes { it + 3 })
    }

    @Test
    fun effectColoursAreMixedIntoTheBackground() {
        val design = FaceDesign(effect = TextEffect.SHADOW, background = 0x000000, effectColour = 0xFF8000)
        val face = FaceFile.parse(FaceTemplates(awt, Locale.ENGLISH).build(design).bytes)
        // 60 % of the colour over black.
        assertEquals(0x994D00, face.colours[4])
    }

    @Test
    fun masksGoColumnByColumnEightRowsAByte() {
        val mask = Mask(2, 9)
        mask[0, 0] = true
        mask[1, 7] = true
        mask[0, 8] = true
        assertArrayEquals(byteArrayOf(0x01, 0x80.toByte(), 0x01, 0x00), mask.toFaceBytes())
    }

    @Test
    fun transferPackets() {
        assertEquals("79 34 12 00 00" + " 00".repeat(15), FaceTransfer.begin(0x1234).toHex())
        val face = ByteArray(20) { it.toByte() }
        assertEquals("7A 10 00 00 10 11 12 13" + " 00".repeat(12), FaceTransfer.data(face, 16).toHex())
        assertEquals(2, FaceTransfer.dataFrom(face, 0).size)
        assertEquals(WatchReply.FaceProgress(0, 3, 5), ReplyParser.parse(byteArrayOf(0x79, 0, 3, 5)))
        assertEquals(WatchReply.FaceDataRefused(4, 0x20), ReplyParser.parse(byteArrayOf(0xFA.toByte(), 4, 0x20, 0, 0)))
        assertEquals(WatchReply.FaceResult(0), ReplyParser.parse(byteArrayOf(0x7B, 0)))
        assertEquals(WatchReply.BuiltInFaceResult(2), ReplyParser.parse(byteArrayOf(0x7D, 2)))
        assertEquals(WatchReply.FaceInUse(true), ReplyParser.parse(byteArrayOf(0x7C, 1)))
    }
}
