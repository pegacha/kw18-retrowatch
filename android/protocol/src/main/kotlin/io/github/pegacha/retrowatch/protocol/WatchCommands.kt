package io.github.pegacha.retrowatch.protocol

import java.time.DayOfWeek
import java.time.LocalTime
import java.time.ZonedDateTime

/** Builds the packets the phone sends to the watch. Every packet is [PACKET_SIZE] bytes. */
object WatchCommands {
    const val PACKET_SIZE = 20
    const val DEFAULT_DEVICE_NAME = "KW18"
    const val DEVICE_NAME_MAX_LENGTH = 13
    private const val DEVICE_NAME_MARK = 0x1D
    private const val CHUNK_PAYLOAD_SIZE = 16
    private const val MAX_NOTIFICATION_BYTES = 255
    private const val MAX_CITY_BYTES = 17
    private const val MAX_FORECAST_DAYS = 3
    private const val WEATHER_CITY = 0
    private const val WEATHER_NOW = 1
    private const val WEATHER_FORECAST = 2
    private const val ALARM_OFF = 0
    private const val ALARM_PLAIN = 1
    private const val ALARM_WITH_LABEL = 2
    private const val MAX_LABEL_BYTES = 18
    const val MAX_WATER_REMINDERS = 8
    const val MAX_BREATHING_REMINDERS = 5
    const val MIN_SCREEN_ON_SECONDS = 5
    const val MAX_SCREEN_ON_SECONDS = 30

    fun requestDeviceInfo(): ByteArray = packet(Opcode.DEVICE_INFO)

    fun requestCurrentActivity(): ByteArray = packet(Opcode.CURRENT_ACTIVITY)

    /** The watch answers with a mask of the days (0 = today) that hold history. */
    fun requestDataDays(): ByteArray = packet(Opcode.DATA_DAYS)

    /**
     * One day's history, [daysAgo] = 0 for today. The watch answers with one record per
     * 15-minute slot that has data, ending with the 23:45 slot, or `A4` if the day is empty.
     */
    fun requestDayHistory(daysAgo: Int): ByteArray = packet(Opcode.DAY_HISTORY, daysAgo)

    fun findWatch(enabled: Boolean): ByteArray = packet(Opcode.FIND_WATCH, if (enabled) 1 else 0)

    /**
     * RetroWatch 32 and later: the screens the watch's button steps through, `7E 01 mask(2)`,
     * bit n for [WatchScreen] n. The face is always among them.
     */
    fun screens(shown: Set<WatchScreen>): ByteArray {
        val mask = (shown + WatchScreen.FACE).sumOf { 1 shl it.ordinal }
        return packet(Opcode.SCREENS, 1, mask, mask shr 8)
    }

    /** RetroWatch 34 and later: what a message shows when it comes. Earlier ones ignore it. */
    fun messageStyle(style: MessageStyle): ByteArray = packet(Opcode.SCREENS, 2, style.ordinal)

    /** Opens or closes the watch's camera screen; a press there asks the app for a photo. */
    fun cameraMode(open: Boolean): ByteArray = packet(Opcode.CAMERA_MODE, open.toBit())

    /** Restarts the watch. */
    fun restart(): ByteArray = packet(Opcode.RESTART, 1)

    /** Wipes the watch's settings, messages and history, then restarts it. */
    fun clearData(): ByteArray = packet(Opcode.RESTART, 2)

    /**
     * The name the watch advertises: `2C 1D 00 name`, printable ASCII, up to
     * [DEVICE_NAME_MAX_LENGTH] characters, as the vendor app sends it. Anything else in
     * [name] is dropped; an empty name becomes [DEFAULT_DEVICE_NAME].
     */
    fun deviceName(name: String): ByteArray {
        val packet = ByteArray(PACKET_SIZE)
        packet[0] = Opcode.DEVICE_NAME.code.toByte()
        packet[1] = DEVICE_NAME_MARK.toByte()
        cleanDeviceName(name).encodeToByteArray().copyInto(packet, destinationOffset = 3)
        return packet
    }

    /** [name] as the watch will take it. */
    fun cleanDeviceName(name: String): String =
        name.filter { it in ' '..'~' }.trim().take(DEVICE_NAME_MAX_LENGTH).ifEmpty { DEFAULT_DEVICE_NAME }

    /** Age, sex, height, weight and step goal. Units are always metric and °C. */
    fun userProfile(profile: UserProfile): ByteArray {
        val packet = ByteArray(PACKET_SIZE)
        packet[0] = Opcode.USER_PROFILE.code.toByte()
        packet[1] = (profile.age + if (profile.isMale) 0 else 128).toByte() // the top bit marks female
        packet[2] = profile.heightCm.coerceIn(60, 250).toByte()
        packet[3] = profile.weightKg.coerceIn(20, 250).toByte()
        packet[4] = 0 // metric distances
        packet[13] = (profile.stepGoal shr 16).toByte()
        packet[14] = (profile.stepGoal shr 8).toByte()
        packet[15] = profile.stepGoal.toByte()
        packet[16] = 0 // degrees Celsius
        packet[17] = 1 // always 1 in the vendor app
        return packet
    }

    /** Whether the watch buzzes when it loses the phone. */
    fun disconnectAlert(enabled: Boolean): ByteArray = packet(Opcode.DISCONNECT_ALERT, enabled.toBit())

    fun sedentaryReminder(reminder: SedentaryReminder): ByteArray {
        // Days as bits, Sunday first (bit 0) to Saturday (bit 6).
        val dayBits = reminder.days.sumOf { 1 shl (it.value % 7) }
        return packet(
            Opcode.SEDENTARY_REMINDER, 8, 7, 0, 0, // fixed bytes copied from the vendor app
            *reminder.window.toBytes(), reminder.enabled.toBit(), dayBits,
        )
    }

    /** When the watch looks for sleep. */
    fun sleepWindow(enabled: Boolean, window: TimeWindow): ByteArray =
        packet(Opcode.SLEEP_WINDOW, 0, 0, 0, 0, *window.toBytes(), enabled.toBit())

    /** No notifications buzz during [window]. */
    fun doNotDisturb(enabled: Boolean, window: TimeWindow): ByteArray =
        packet(Opcode.DO_NOT_DISTURB, enabled.toBit(), *window.toBytes())

    /** Lifting the wrist lights the screen, but only during [window]. */
    fun raiseToWake(enabled: Boolean, window: TimeWindow): ByteArray =
        packet(Opcode.RAISE_TO_WAKE, enabled.toBit(), *window.toBytes())

    /** Up to [MAX_WATER_REMINDERS] "drink water" buzzes a day. */
    fun waterReminders(reminders: DailyReminders): ByteArray {
        val times = if (reminders.enabled) reminders.times.take(MAX_WATER_REMINDERS) else emptyList()
        // Byte 1 is 0 for "set reminders" (1 asks for drinking records instead).
        return packet(Opcode.WATER_REMINDERS, 0, reminders.enabled.toBit(), *reminderTimes(times))
    }

    /** Up to [MAX_BREATHING_REMINDERS] "take a breath" buzzes a day. */
    fun breathingReminders(reminders: DailyReminders): ByteArray {
        val times = if (reminders.enabled) reminders.times.take(MAX_BREATHING_REMINDERS) else emptyList()
        // Byte 1 is 1 for "set reminders" (0 asks for breathing records instead).
        return packet(Opcode.BREATHING_REMINDERS, 1, reminders.enabled.toBit(), *reminderTimes(times))
    }

    /**
     * Has the watch report its latest heart rate, blood pressure and SpO2 every
     * [intervalSeconds] until told to stop. The vendor app used it during runs.
     */
    fun liveReadings(enabled: Boolean, intervalSeconds: Int = 0): ByteArray =
        packet(Opcode.LIVE_READINGS, enabled.toBit(), intervalSeconds)

    /** Buzz when the measured heart rate goes above [limitBpm]. */
    fun heartRateAlarm(enabled: Boolean, limitBpm: Int): ByteArray =
        packet(Opcode.HEART_RATE_ALARM, enabled.toBit(), if (enabled) limitBpm else 0)

    /** Measure heart rate, blood pressure and SpO2 on its own every [intervalMinutes]. */
    fun autoMeasure(enabled: Boolean, intervalMinutes: Int): ByteArray =
        packet(Opcode.AUTO_MEASURE, 0, 0, 0, 0, enabled.toBit(), intervalMinutes)

    fun hourFormat(twelveHour: Boolean): ByteArray = packet(Opcode.HOUR_FORMAT, twelveHour.toBit())

    /**
     * How long the screen stays lit after an input: `2A 01 seconds`, as the stock firmware
     * reads it (1 to 30; it shows anything under 5 as 5).
     */
    fun screenOnTime(seconds: Int): ByteArray =
        packet(Opcode.SCREEN_ON_TIME, 1, seconds.coerceIn(MIN_SCREEN_ON_SECONDS, MAX_SCREEN_ON_SECONDS))

    fun language(language: WatchLanguage): ByteArray = packet(Opcode.LANGUAGE, language.code)

    /**
     * An alarm, plus a second packet with its label if it has one.
     * Layout: slot, type, hour, minute, then one flag per day (Sunday, Monday … Saturday)
     * and a last flag for "ring once".
     */
    fun alarm(alarm: Alarm): List<ByteArray> {
        val type = when {
            !alarm.enabled -> ALARM_OFF
            alarm.label.isNotBlank() -> ALARM_WITH_LABEL
            else -> ALARM_PLAIN
        }
        val dayFlags = listOf(DayOfWeek.SUNDAY) + DayOfWeek.entries.dropLast(1)
        val alarmPacket = packet(
            Opcode.ALARM, alarm.slot, type, alarm.time.hour, alarm.time.minute,
            *dayFlags.map { (it in alarm.days).toBit() }.toIntArray(),
            alarm.days.isEmpty().toBit(),
        )
        if (type != ALARM_WITH_LABEL) return listOf(alarmPacket)

        // UTF-16 big-endian with a byte-order mark, as Java's "unicode" charset writes it.
        val label = byteArrayOf(0xFE.toByte(), 0xFF.toByte()) + alarm.label.toByteArray(Charsets.UTF_16BE)
        val labelPacket = byteArrayOf(Opcode.ALARM_LABEL.code.toByte(), alarm.slot.toByte()) +
            label.copyOf(minOf(label.size, MAX_LABEL_BYTES))
        return listOf(alarmPacket, labelPacket.copyOf(PACKET_SIZE))
    }

    /**
     * Sets the watch clock. The watch keeps LOCAL time as seconds since 1970,
     * sent little-endian and followed by a one-byte checksum.
     */
    fun timeSync(now: ZonedDateTime = ZonedDateTime.now()): ByteArray {
        val localSeconds = now.toEpochSecond() + now.offset.totalSeconds
        val timeBytes = IntArray(4) { index -> ((localSeconds shr (8 * index)) and 0xFF).toInt() }
        val checksum = timeBytes.sum() and 0xFF
        return packet(Opcode.TIME_SYNC, *timeBytes, checksum)
    }

    /** A phone notification: one header packet followed by the text, split into chunks. */
    fun notification(type: NotificationType, text: String): List<ByteArray> {
        val content = truncateUtf8(text, MAX_NOTIFICATION_BYTES)
        val chunkCount = maxOf(1, (content.size + CHUNK_PAYLOAD_SIZE - 1) / CHUNK_PAYLOAD_SIZE)
        val messageId = chunkCount + 3 // the vendor app derives the id from the chunk count

        val header = packet(Opcode.NOTIFICATION, messageId, 1, 0, type.code)

        var contentCommand = byteArrayOf(Opcode.NOTIFICATION.code.toByte(), messageId.toByte(), 4) + content
        if (contentCommand.size < PACKET_SIZE) {
            contentCommand = contentCommand.copyOf(PACKET_SIZE)
        } else if (contentCommand.size == PACKET_SIZE) {
            // The vendor app pads to 21 bytes here so the text always goes through the splitter.
            contentCommand = contentCommand.copyOf(PACKET_SIZE + 1)
        }

        return listOf(header) + splitLongCommand(contentCommand)
    }

    /**
     * The three weather packets, in the order the vendor app sends them: city, now, forecast.
     * Byte 1 is always 0 and byte 2 says which part follows.
     */
    fun weather(report: WeatherReport): List<ByteArray> = listOf(
        weatherCity(report.city),
        packet(
            Opcode.WEATHER, 0, WEATHER_NOW,
            encodeTemperature(report.temperatureCelsius),
            report.condition.code,
            humidityComfortLevel(report.humidityPercent),
            encodeTemperature(report.today.lowCelsius),
            encodeTemperature(report.today.highCelsius),
            report.humidityPercent,
        ),
        packet(Opcode.WEATHER, 0, WEATHER_FORECAST, *forecastPayload(report.nextDays)),
    )

    /** City name as UTF-16 big-endian with a byte-order mark, cut to 17 bytes like the vendor app. */
    private fun weatherCity(city: String): ByteArray {
        val name = byteArrayOf(0xFE.toByte(), 0xFF.toByte()) + city.toByteArray(Charsets.UTF_16BE)
        val payload = name.copyOf(minOf(name.size, MAX_CITY_BYTES)).map { it.toInt() and 0xFF }
        return packet(Opcode.WEATHER, 0, WEATHER_CITY, *payload.toIntArray())
    }

    /** 5 bytes per day: month, day, icon, low, high. */
    private fun forecastPayload(days: List<DayForecast>): IntArray =
        days.take(MAX_FORECAST_DAYS).flatMap { day ->
            listOf(
                day.date.monthValue,
                day.date.dayOfMonth,
                day.condition.code,
                encodeTemperature(day.lowCelsius),
                encodeTemperature(day.highCelsius),
            )
        }.toIntArray()

    /** Sign and magnitude: below zero sets bit 7, so -5 °C is 0x85. */
    fun encodeTemperature(celsius: Int): Int =
        if (celsius < 0) 0x80 or minOf(-celsius, 0x7F) else minOf(celsius, 0x7F)

    /** 0 = comfortable (45-65 %) up to 4 = extreme. The vendor app calls this "air quality". */
    fun humidityComfortLevel(humidityPercent: Int): Int = when {
        humidityPercent in 46..64 -> 0
        humidityPercent < 10 || humidityPercent > 95 -> 4
        humidityPercent < 20 || humidityPercent > 90 -> 3
        humidityPercent < 25 || humidityPercent > 85 -> 2
        else -> 1
    }

    /** Each time as two bytes: hour with the top bit set, then minute. */
    private fun reminderTimes(times: List<LocalTime>): IntArray =
        times.sorted().flatMap { listOf(it.hour + 128, it.minute) }.toIntArray()

    private fun Boolean.toBit(): Int = if (this) 1 else 0

    private fun TimeWindow.toBytes(): IntArray = intArrayOf(start.hour, start.minute, end.hour, end.minute)

    /** A zero-padded packet: the opcode, then each payload value as one byte. */
    fun packet(opcode: Opcode, vararg payload: Int): ByteArray {
        require(payload.size < PACKET_SIZE) { "payload too long: ${payload.size} bytes" }
        val packet = ByteArray(PACKET_SIZE)
        packet[0] = opcode.code.toByte()
        payload.forEachIndexed { index, value -> packet[index + 1] = value.toByte() }
        return packet
    }

    /**
     * Splits a command longer than one packet, as the vendor app's CommPacketParser does.
     * Each packet repeats bytes 0 and 1, byte 2 is a sequence number, then up to 16 payload
     * bytes follow, and the last byte is always 0.
     */
    fun splitLongCommand(command: ByteArray): List<ByteArray> {
        if (command.size <= PACKET_SIZE) return listOf(command)

        val opcode = command[0]
        val messageId = command[1]
        val firstSequence = command[2].toInt() and 0xFF
        val payload = command.copyOfRange(3, command.size)
        val chunkCount = (payload.size + CHUNK_PAYLOAD_SIZE - 1) / CHUNK_PAYLOAD_SIZE

        return List(chunkCount) { index ->
            val start = index * CHUNK_PAYLOAD_SIZE
            val chunk = payload.copyOfRange(start, minOf(start + CHUNK_PAYLOAD_SIZE, payload.size))

            val packet = ByteArray(PACKET_SIZE)
            packet[0] = opcode
            packet[1] = messageId
            packet[2] = if (opcode.toInt() == Opcode.DEVICE_NAME.code) {
                index.toByte()
            } else {
                (firstSequence + index).toByte()
            }
            chunk.copyInto(packet, destinationOffset = 3)
            packet
        }
    }

    /** UTF-8 bytes of [text], cut at a character boundary so no character is split. */
    private fun truncateUtf8(text: String, maxBytes: Int): ByteArray {
        val bytes = text.encodeToByteArray()
        if (bytes.size <= maxBytes) return bytes

        var end = maxBytes
        // Step back over UTF-8 continuation bytes (10xxxxxx).
        while (end > 0 && (bytes[end].toInt() and 0xC0) == 0x80) {
            end--
        }
        return bytes.copyOf(end)
    }
}
