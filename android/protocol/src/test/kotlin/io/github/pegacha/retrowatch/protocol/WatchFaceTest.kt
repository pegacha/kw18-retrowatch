package io.github.pegacha.retrowatch.protocol

import java.io.File
import java.util.zip.CRC32
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertThrows
import org.junit.Test

/**
 * The face file reader against the files firmware/faces writes: the built-in face, drawn as the
 * stock face 2 from the stock firmware's own pictures, and the sample faces, drawn as the
 * watch's own renderer (face.c) draws them.
 */
class WatchFaceTest {

    private val faces = File("../../firmware/faces")
    private val digital = File(faces, "digital.rwf").readBytes()

    private fun testCase(name: String): Pair<FaceValues, Int> {
        val fields = File(faces, "test/$name.txt").readLines()
            .filter { "=" in it }
            .associate { it.substringBefore("=") to it.substringAfter("=") }
        fun number(key: String) = fields.getValue(key).toInt()
        val values = FaceValues(
            hour = number("hour"),
            minute = number("minute"),
            second = number("second"),
            month = number("month"),
            day = number("day"),
            steps = number("steps"),
            batteryPercent = number("battery"),
            bluetooth = number("connected") == 1,
            charging = number("charging") == 1,
            weatherCode = if (number("has_weather") == 1) number("weather") else null,
            celsius = number("celsius"),
            fahrenheit = number("fahrenheit") == 1,
        )
        return values to fields.getValue("colour").toInt(16)
    }

    private fun frame(name: String): IntArray {
        val bytes = File(faces, "test/$name.rgb565").readBytes()
        return IntArray(bytes.size / 2) {
            FaceFile.argb((bytes[2 * it].toInt() and 0xFF) or ((bytes[2 * it + 1].toInt() and 0xFF) shl 8))
        }
    }

    @Test
    fun theBuiltInFaceDrawsEveryFrameAsTheStockFace() {
        val face = FaceFile.parse(digital)
        for (name in listOf("default", "orange", "no-weather")) {
            val (values, colour) = testCase(name)
            val drawn = face.render(values, mapOf(FaceCommands.MAIN_COLOUR to colour))
            assertArrayEquals(name, frame(name), drawn)
        }
    }

    @Test
    fun onAColouredBackgroundNothingIsBlack() {
        val face = FaceFile.parse(digital)
        val (values, colour) = testCase("default")
        val colours = mapOf(FaceCommands.MAIN_COLOUR to colour, FaceCommands.BACKGROUND to 0x203060)
        assertEquals(0, face.render(values, colours).count { it == FaceFile.argb(0) })
    }

    private fun sampleFrame(name: String): IntArray {
        val bytes = File(faces, "samples/$name.rgb565").readBytes()
        return IntArray(bytes.size / 2) {
            FaceFile.argb((bytes[2 * it].toInt() and 0xFF) or ((bytes[2 * it + 1].toInt() and 0xFF) shl 8))
        }
    }

    @Test
    fun theSampleFacesDrawAsTheWatchDrawsThem() {
        for (name in listOf("analog", "polar", "bars", "bold")) {
            val fields = File(faces, "samples/$name.txt").readLines()
                .filter { "=" in it }
                .associate { it.substringBefore("=") to it.substringAfter("=").toInt() }
            val values = FaceValues(
                hour = fields.getValue("hour"),
                minute = fields.getValue("minute"),
                second = fields.getValue("second"),
                month = fields.getValue("month"),
                day = fields.getValue("day"),
                steps = fields.getValue("steps"),
                batteryPercent = fields.getValue("battery"),
                bluetooth = fields.getValue("bluetooth") == 1,
                charging = fields.getValue("charging") == 1,
                weatherCode = if (fields.getValue("has_weather") == 1) fields.getValue("weather") else null,
                celsius = fields.getValue("celsius"),
                fahrenheit = fields.getValue("fahrenheit") == 1,
                hour24 = fields.getValue("hour24"),
                weekday = fields.getValue("weekday"),
                year = fields.getValue("year"),
                stepGoal = fields.getValue("step_goal"),
                distanceMetres = fields.getValue("distance"),
                kcal = fields.getValue("kcal"),
                sleepMinutes = fields.getValue("sleep"),
                heartRate = fields.getValue("heart"),
            )
            val face = FaceFile.parse(File(faces, "samples/$name.rwf").readBytes())
            assertArrayEquals(name, sampleFrame(name), face.render(values))
        }
    }

    @Test
    fun theBuiltInFaceStartsInTheStockCyan() {
        val face = FaceFile.parse(digital)
        assertEquals(listOf(0x000000, FaceCommands.DEFAULT_MAIN_COLOUR), face.colours)
    }

    @Test
    fun theAppCarriesTheSameFaceAsTheFirmware() {
        val inApp = File("../app/src/main/assets/faces/digital.rwf").readBytes()
        assertArrayEquals(digital, inApp)
    }

    private fun sealed(bytes: ByteArray): ByteArray {
        val copy = bytes.copyOf()
        for (i in 12 until 16) copy[i] = 0
        val crc = CRC32().apply { update(copy) }.value
        for (i in 0 until 4) copy[12 + i] = (crc shr (8 * i)).toByte()
        return copy
    }

    @Test
    fun brokenFilesAreRefused() {
        val colours = digital[7].toInt()
        val firstElement = 16 + 3 * colours + 8 * digital[5].toInt()
        val changes = mapOf(
            0 to 'X'.code,              // magic
            4 to 1,                     // version
            firstElement to 10,         // element type
            firstElement + 1 to 26,     // source
            firstElement + 3 to colours, // a colour the face hasn't got
            firstElement + 8 to 1,      // a glyph the picture hasn't got
        )
        for ((offset, value) in changes) {
            val broken = digital.copyOf().also { it[offset] = value.toByte() }
            assertThrows("byte $offset", FaceFormatException::class.java) { FaceFile.parse(sealed(broken)) }
        }
        val unsealed = digital.copyOf().also { it[it.size - 1] = (it[it.size - 1] + 1).toByte() }
        assertThrows(FaceFormatException::class.java) { FaceFile.parse(unsealed) }
        assertThrows(FaceFormatException::class.java) { FaceFile.parse(digital.copyOf(digital.size - 1)) }
    }

    @Test
    fun theColourCommandListsSlotsAndRgb() {
        val packet = FaceCommands.setColours(mapOf(1 to 0x12ABEF))
        assertEquals(20, packet.size)
        assertEquals(listOf(0x70, 1, 1, 0x12, 0xAB, 0xEF, 0), packet.take(7).map { it.toInt() and 0xFF })
        assertThrows(IllegalArgumentException::class.java) { FaceCommands.setColours(emptyMap()) }
    }

    @Test
    fun weatherCodesMapAsTheStockFirmware() {
        assertEquals(listOf(5, 0, 4, 2, 2, 2, 2, 3, 3, 3, 5, 5, 1), (0..12).map { FaceFile.weatherIcon(it) })
    }
}
