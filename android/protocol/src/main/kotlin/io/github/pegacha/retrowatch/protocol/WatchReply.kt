package io.github.pegacha.retrowatch.protocol

import java.time.LocalDateTime
import java.time.ZoneOffset

/** A packet received from the watch, decoded. */
sealed interface WatchReply {

    /** The watch confirms the time it was set to (its local time). */
    data class TimeEcho(val watchTime: LocalDateTime) : WatchReply

    data class DeviceInfo(
        val firmwareVersion: Int,
        val macAddress: String,
        val bandType: Int,
        val bleType: Int,
        val screenSize: Int,
        val supportsCustomDial: Boolean,
    ) : WatchReply {
        val firmware: WatchFirmware get() = WatchFirmware.fromVersion(firmwareVersion)
    }

    /** Today's totals. Units are as the vendor app labels them. */
    data class ActivitySummary(
        val watchTime: LocalDateTime,
        val steps: Int,
        val distance: Int,
        val calories: Int,
        val totalSleepMinutes: Int,
        val lightSleepMinutes: Int,
        val deepSleepMinutes: Int,
    ) : WatchReply

    /** Sent by the watch on its own now and then. */
    data class BatteryLevel(val percent: Int, val charging: Boolean) : WatchReply

    /** Days that hold history, counted back from today (0). */
    data class DataDays(val daysAgo: List<Int>) : WatchReply

    /** One 15-minute slot of history. Values of 0 mean "nothing measured". */
    data class HistoryRecord(
        val slotStart: LocalDateTime,
        val steps: Int,
        val distance: Int,
        val calories: Int,
        /** One state per minute of the slot, or empty when the watch recorded no sleep. */
        val sleepByMinute: List<SleepState>,
        val heartRate: Int,
        val systolic: Int,
        val diastolic: Int,
        val bloodOxygen: Int,
    ) : WatchReply {
        /** The watch always ends a day's history with the 23:45 slot. */
        val isLastOfDay: Boolean get() = slotStart.hour == 23 && slotStart.minute == 45
    }

    /** The values the watch last measured, 0 for anything it never has. */
    data class Measurement(
        val heartRate: Int,
        val systolic: Int,
        val diastolic: Int,
        val bloodOxygen: Int,
    ) : WatchReply

    /** The watch's answer of "failed" or "no data" to [opcode]. */
    data class Failure(val opcode: Int) : WatchReply

    data class FindPhone(val start: Boolean) : WatchReply

    data object CameraShutter : WatchReply

    data class CameraMode(val open: Boolean) : WatchReply

    data class MusicControl(val key: MusicKey?) : WatchReply

    /** The reject key on the watch's incoming-call screen. */
    data object RejectCall : WatchReply

    /** A face transfer under way (RetroWatch 31): sectors of its slot erased and needed. */
    data class FaceProgress(val error: Int, val erased: Int, val needed: Int) : WatchReply

    /** Bytes of a face the watch didn't take; it wants them from [next] on. */
    data class FaceDataRefused(val error: Int, val next: Int) : WatchReply

    /** A face transfer's end: 0 once the face is drawn (see [FaceTransfer.describe]). */
    data class FaceResult(val code: Int) : WatchReply

    /** Whether the watch draws a face the app sent, or its built-in one. */
    data class FaceInUse(val custom: Boolean) : WatchReply

    /** The answer to going back to the built-in face: 0 once it's drawn (see [FaceTransfer.describe]). */
    data class BuiltInFaceResult(val error: Int) : WatchReply

    data class Unknown(val hex: String) : WatchReply
}

enum class SleepState { AWAKE, LIGHT, RESTLESS, DEEP }

/** Keys on the watch's music screen, in the order of their codes. */
enum class MusicKey {
    PLAY,
    PAUSE,
    PREVIOUS,
    NEXT,
    VOLUME_UP,
    VOLUME_DOWN,
    CAMERA,
    CALL_VOLUME_UP,
    CALL_VOLUME_DOWN,
}

object ReplyParser {

    fun parse(packet: ByteArray): WatchReply {
        if (packet.isEmpty()) return WatchReply.Unknown("")
        FaceTransfer.parse(packet)?.let { return it }
        val opcodeByte = packet.byteAt(0)

        return when (Opcode.fromCode(opcodeByte)) {
            Opcode.TIME_SYNC -> WatchReply.TimeEcho(readWatchTime(packet, 1))
            Opcode.DEVICE_INFO -> parseDeviceInfo(packet)
            Opcode.CURRENT_ACTIVITY -> parseActivitySummary(packet)
            Opcode.BUTTON_EVENT -> parseButtonEvent(packet)
            Opcode.MUSIC_CONTROL -> WatchReply.MusicControl(MusicKey.entries.getOrNull(packet.byteAt(1)))
            Opcode.BATTERY -> WatchReply.BatteryLevel(packet.byteAt(1), charging = packet.byteAt(2) == 1)
            Opcode.DATA_DAYS -> parseDataDays(packet)
            Opcode.LIVE_READINGS -> parseLiveReading(packet)
            Opcode.DAY_HISTORY -> parseHistoryRecord(packet)
            Opcode.REJECT_CALL -> WatchReply.RejectCall
            else -> DumperReply.parse(packet) ?: if (opcodeByte and Opcode.FAILURE_FLAG != 0) {
                WatchReply.Failure(opcodeByte and Opcode.FAILURE_FLAG.inv())
            } else {
                WatchReply.Unknown(packet.toHex())
            }
        }
    }

    /** `38 01 interval hr systolic diastolic spo2`; `38 00` only confirms the stop. */
    private fun parseLiveReading(packet: ByteArray): WatchReply {
        if (packet.byteAt(1) != 1) return WatchReply.Unknown(packet.toHex())
        return WatchReply.Measurement(
            heartRate = packet.byteAt(3),
            systolic = packet.byteAt(4),
            diastolic = packet.byteAt(5),
            bloodOxygen = packet.byteAt(6),
        )
    }

    /** Bytes 1-4 form a little-endian bit mask: bit n set means "n days ago has data". */
    private fun parseDataDays(packet: ByteArray): WatchReply.DataDays {
        val mask = readLittleEndian(packet, 1, 4).toLong() and 0xFFFFFFFFL
        return WatchReply.DataDays((0 until 32).filter { day -> mask and (1L shl day) != 0L })
    }

    private fun parseHistoryRecord(packet: ByteArray) = WatchReply.HistoryRecord(
        slotStart = readWatchTime(packet, 1),
        steps = readLittleEndian(packet, 5, 2),
        distance = readLittleEndian(packet, 7, 2),
        calories = readLittleEndian(packet, 9, 2),
        sleepByMinute = parseSleepMinutes(packet.copyOfRange(11, 15)),
        // Byte 15 is blood sugar on some models; the KW18 leaves it 0.
        heartRate = packet.byteAt(16),
        systolic = packet.byteAt(17),
        diastolic = packet.byteAt(18),
        bloodOxygen = packet.byteAt(19),
    )

    /**
     * 2 bits per minute, lowest bits first: 4 minutes in each of the first 3 bytes and 3 in
     * the last, 15 in all. All zero means no sleep was recorded in this slot.
     */
    private fun parseSleepMinutes(bytes: ByteArray): List<SleepState> {
        if (bytes.all { it.toInt() == 0 }) return emptyList()
        val states = mutableListOf<SleepState>()
        bytes.forEachIndexed { index, byte ->
            val minutesInByte = if (index == bytes.lastIndex) 3 else 4
            for (minute in 0 until minutesInByte) {
                states += SleepState.entries[(byte.toInt() shr (2 * minute)) and 0b11]
            }
        }
        return states
    }

    private fun parseDeviceInfo(packet: ByteArray) = WatchReply.DeviceInfo(
        firmwareVersion = readLittleEndian(packet, 1, 2),
        macAddress = packet.copyOfRange(3, 9).joinToString(":") { "%02X".format(it) },
        bandType = (packet.byteAt(9) shl 8) or packet.byteAt(10),
        bleType = packet.byteAt(11),
        screenSize = packet.byteAt(12),
        supportsCustomDial = packet.byteAt(16) == 1,
    )

    private fun parseActivitySummary(packet: ByteArray) = WatchReply.ActivitySummary(
        watchTime = readWatchTime(packet, 1),
        steps = readLittleEndian(packet, 5, 3),
        distance = readLittleEndian(packet, 8, 3),
        calories = readLittleEndian(packet, 11, 3),
        totalSleepMinutes = readLittleEndian(packet, 14, 2),
        lightSleepMinutes = readLittleEndian(packet, 16, 2),
        deepSleepMinutes = readLittleEndian(packet, 18, 2),
    )

    private fun parseButtonEvent(packet: ByteArray): WatchReply = when (packet.byteAt(1)) {
        1 -> WatchReply.FindPhone(start = packet.byteAt(2) == 1)
        2 -> WatchReply.CameraShutter
        3 -> WatchReply.CameraMode(open = false)
        4 -> WatchReply.CameraMode(open = true)
        else -> WatchReply.Unknown(packet.toHex())
    }

    /** The watch counts local time in seconds since 1970, so decode it without any zone shift. */
    private fun readWatchTime(packet: ByteArray, offset: Int): LocalDateTime {
        val seconds = readLittleEndian(packet, offset, 4).toLong() and 0xFFFFFFFFL
        return LocalDateTime.ofEpochSecond(seconds, 0, ZoneOffset.UTC)
    }

    private fun readLittleEndian(packet: ByteArray, offset: Int, length: Int): Int {
        var value = 0
        for (index in length - 1 downTo 0) {
            value = (value shl 8) or packet.byteAt(offset + index)
        }
        return value
    }

    private fun ByteArray.byteAt(index: Int): Int = if (index < size) this[index].toInt() and 0xFF else 0
}

fun ByteArray.toHex(): String = joinToString(" ") { "%02X".format(it) }
