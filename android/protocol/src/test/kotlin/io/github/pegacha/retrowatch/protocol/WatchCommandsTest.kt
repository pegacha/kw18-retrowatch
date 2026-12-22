package io.github.pegacha.retrowatch.protocol

import java.time.ZoneOffset
import java.time.ZonedDateTime
import org.junit.Assert.assertEquals
import org.junit.Test

/** Expected bytes are packets the real watch accepted (captured with the PC tool, 2026-12-12). */
class WatchCommandsTest {

    @Test
    fun deviceNameAsTheVendorAppSendsIt() {
        // The watch answers its name in the same shape: 2C 1D 00 4B 57 31 38 = "KW18".
        assertEquals("2C 1D 00 4B 57 31 38" + " 00".repeat(13), WatchCommands.deviceName("KW18").toHex())
    }

    @Test
    fun deviceNameKeepsPrintableAsciiUpTo13Characters() {
        assertEquals("Caf watch", WatchCommands.cleanDeviceName("  Café watch "))
        assertEquals("ABCDEFGHIJKLM", WatchCommands.cleanDeviceName("ABCDEFGHIJKLMNOP"))
        assertEquals("KW18", WatchCommands.cleanDeviceName("😀"))
    }

    @Test
    fun screensAreBitsWithTheFaceAlwaysOn() {
        // Heart rate (3) and the stopwatch (7), and the face (0) whatever.
        val packet = WatchCommands.screens(setOf(WatchScreen.HEART_RATE, WatchScreen.STOPWATCH))
        assertEquals("7E 01 89 00" + " 00".repeat(16), packet.toHex())
        assertEquals("7E 01 FF 03" + " 00".repeat(16), WatchCommands.screens(WatchScreen.entries.toSet()).toHex())
    }

    @Test
    fun messageStylesGoByTheirCodes() {
        assertEquals("7E 02 00" + " 00".repeat(17), WatchCommands.messageStyle(MessageStyle.APP_ONLY).toHex())
        assertEquals("7E 02 01" + " 00".repeat(17), WatchCommands.messageStyle(MessageStyle.CUT).toHex())
        assertEquals("7E 02 02" + " 00".repeat(17), WatchCommands.messageStyle(MessageStyle.SCROLL).toHex())
    }

    @Test
    fun restartClearDataAndCamera() {
        assertEquals("0E 01" + " 00".repeat(18), WatchCommands.restart().toHex())
        assertEquals("0E 02" + " 00".repeat(18), WatchCommands.clearData().toHex())
        assertEquals("07 01" + " 00".repeat(18), WatchCommands.cameraMode(true).toHex())
        assertEquals("07 00" + " 00".repeat(18), WatchCommands.cameraMode(false).toHex())
    }

    @Test
    fun timeSyncMatchesCapturedPacket() {
        val now = ZonedDateTime.of(2026, 12, 12, 18, 10, 31, 0, ZoneOffset.UTC)

        val packet = WatchCommands.timeSync(now)

        assertEquals("01 17 8E 1D 6B 2D" + " 00".repeat(14), packet.toHex())
    }

    @Test
    fun timeSyncSendsLocalTimeNotUtc() {
        val utcTime = ZonedDateTime.of(2026, 7, 1, 12, 0, 0, 0, ZoneOffset.UTC)
        val sameInstantInLisbonSummer = utcTime.withZoneSameInstant(ZoneOffset.ofHours(1))

        val utcPacket = WatchCommands.timeSync(utcTime)
        val localPacket = WatchCommands.timeSync(sameInstantInLisbonSummer)

        val reply = ReplyParser.parse(localPacket) as WatchReply.TimeEcho
        assertEquals(13, reply.watchTime.hour)
        assertEquals(12, (ReplyParser.parse(utcPacket) as WatchReply.TimeEcho).watchTime.hour)
    }

    @Test
    fun notificationMatchesCapturedPackets() {
        val packets = WatchCommands.notification(NotificationType.SMS, "Hello from the PC")

        assertEquals(
            listOf(
                "12 05 01 00 02" + " 00".repeat(15),
                "12 05 04 48 65 6C 6C 6F 20 66 72 6F 6D 20 74 68 65 20 50 00",
                "12 05 05 43" + " 00".repeat(16),
            ),
            packets.map { it.toHex() },
        )
    }

    @Test
    fun shortNotificationFitsInOneContentPacket() {
        val packets = WatchCommands.notification(NotificationType.SMS, "Hi")

        assertEquals(2, packets.size)
        assertEquals("12 04 04 48 69" + " 00".repeat(15), packets[1].toHex())
    }

    @Test
    fun longNotificationIsCutAtCharacterBoundary() {
        val text = "é".repeat(200) // 2 bytes each: 400 bytes, over the 255-byte limit

        val packets = WatchCommands.notification(NotificationType.SMS, text)
        val contentBytes = packets.drop(1).sumOf { packet -> packet.copyOfRange(3, 19).count { it != 0.toByte() } }

        assertEquals(254, contentBytes) // 127 whole characters, never half of one
    }

    @Test
    fun everyPacketIsTwentyBytes() {
        val packets = WatchCommands.notification(NotificationType.WHATSAPP, "x".repeat(100)) +
            WatchCommands.findWatch(true) +
            WatchCommands.requestDeviceInfo()

        packets.forEach { assertEquals(WatchCommands.PACKET_SIZE, it.size) }
    }
}
