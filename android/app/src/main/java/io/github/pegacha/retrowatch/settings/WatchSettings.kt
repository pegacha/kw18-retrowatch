package io.github.pegacha.retrowatch.settings

import io.github.pegacha.retrowatch.protocol.Alarm
import io.github.pegacha.retrowatch.protocol.DailyReminders
import io.github.pegacha.retrowatch.protocol.FaceCommands
import io.github.pegacha.retrowatch.protocol.FaceDesign
import io.github.pegacha.retrowatch.protocol.MessageStyle
import io.github.pegacha.retrowatch.protocol.SedentaryReminder
import io.github.pegacha.retrowatch.protocol.TimeWindow
import io.github.pegacha.retrowatch.protocol.UserProfile
import io.github.pegacha.retrowatch.protocol.WatchCommands
import io.github.pegacha.retrowatch.protocol.WatchLanguage
import io.github.pegacha.retrowatch.protocol.WatchScreen
import java.time.DayOfWeek
import java.time.LocalDateTime
import java.time.LocalTime
import java.util.Locale

/** A buzz when the measured heart rate goes above [limitBpm]. */
data class HeartRateAlarm(val enabled: Boolean, val limitBpm: Int)

/** A switch plus the hours it applies to. */
data class ScheduledSwitch(val enabled: Boolean, val window: TimeWindow)

/** Everything the app can set on the watch. Defaults follow the vendor app's. */
data class WatchSettings(
    /** The name the watch advertises; printable ASCII, up to 13 characters. */
    val watchName: String = WatchCommands.DEFAULT_DEVICE_NAME,
    val twelveHourClock: Boolean = false,
    /** How long the screen stays lit after a press or touch. */
    val screenOnSeconds: Int = DEFAULT_SCREEN_ON_SECONDS,
    val language: WatchLanguage = phoneLanguage(),
    val raiseToWake: ScheduledSwitch = ScheduledSwitch(false, TimeWindow(LocalTime.of(8, 0), LocalTime.of(22, 0))),
    val doNotDisturb: ScheduledSwitch = ScheduledSwitch(false, TimeWindow(LocalTime.of(22, 0), LocalTime.of(7, 0))),
    val sleepTracking: ScheduledSwitch = ScheduledSwitch(true, TimeWindow(LocalTime.of(21, 0), LocalTime.of(9, 0))),
    val sedentaryReminder: SedentaryReminder = SedentaryReminder(
        enabled = false,
        window = TimeWindow(LocalTime.of(9, 0), LocalTime.of(18, 0)),
        days = DayOfWeek.entries.toSet(),
    ),
    val disconnectAlert: Boolean = false,
    val waterReminders: DailyReminders = DailyReminders(
        enabled = false,
        times = listOf(8 to 30, 9 to 30, 11 to 0, 12 to 30, 14 to 30, 15 to 30, 18 to 30, 20 to 30)
            .map { (hour, minute) -> LocalTime.of(hour, minute) },
    ),
    val breathingReminders: DailyReminders = DailyReminders(
        enabled = false,
        times = listOf(10, 14, 16, 18, 22).map { LocalTime.of(it, 0) },
    ),
    val heartRateAlarm: HeartRateAlarm = HeartRateAlarm(enabled = false, limitBpm = 180),
    /** Heart rate, blood pressure and SpO2 measured every half hour; the vendor app always turned it on. */
    val autoMeasure: Boolean = true,
    val profile: UserProfile = UserProfile(age = 30, isMale = true, heightCm = 170, weightKg = 70, stepGoal = 8000),
    val alarms: List<Alarm> = List(Alarm.SLOTS) { slot -> Alarm(slot, enabled = false, time = LocalTime.of(7, 0)) },
    /** Use the last alarm for Sleep as Android's next alarm (see SleepAsAndroidAlarm). */
    val followSleepAsAndroid: Boolean = true,
    /** When the alarms were last saved: one that rings once is spent after its first time past this. */
    val alarmsSetAt: LocalDateTime = LocalDateTime.now(),
    /** RetroWatch only: the face's main colour, RGB888. */
    val faceColour: Int = FaceCommands.DEFAULT_MAIN_COLOUR,
    /** RetroWatch only: the face's background colour, RGB888. */
    val faceBackground: Int = FaceCommands.DEFAULT_BACKGROUND,
    /** RetroWatch 32 and later: the screens the button steps through; the face is always one. */
    val screens: Set<WatchScreen> = WatchScreen.entries.toSet() - WatchScreen.INFO,
    /** RetroWatch 34 and later: what a message shows when it comes. */
    val messageStyle: MessageStyle = MessageStyle.APP_ONLY,
    /** The watch's built-in face (the stock look, in [faceColour] and [faceBackground]), or [faceDesign]. */
    val originalFace: Boolean = true,
    /** RetroWatch 31 and later: the face made from a template; sent only when asked. */
    val faceDesign: FaceDesign = FaceDesign(),
) {
    /** The alarms the user sets here; the Sleep as Android slot is left out when it follows that app. */
    val ownAlarms: List<Alarm>
        get() = if (followSleepAsAndroid) alarms.filter { it.slot != SLEEP_AS_ANDROID_SLOT } else alarms

    /** These settings with the watch face of [other]: the face is put on the watch apart from the rest. */
    fun withFaceOf(other: WatchSettings): WatchSettings = copy(
        originalFace = other.originalFace,
        faceDesign = other.faceDesign,
        faceColour = other.faceColour,
        faceBackground = other.faceBackground,
    )

    /** When [alarm] rings for the only time, or null if it repeats or is off. */
    fun onlyRingOf(alarm: Alarm): LocalDateTime? {
        if (!alarm.enabled || alarm.days.isNotEmpty()) return null
        val today = alarmsSetAt.toLocalDate().atTime(alarm.time)
        return if (today > alarmsSetAt) today else today.plusDays(1)
    }

    /** These settings with the once-only alarms that have rung by [now] switched off, as on the watch. */
    fun withoutSpentAlarms(now: LocalDateTime): WatchSettings =
        copy(alarms = alarms.map { alarm ->
            if (onlyRingOf(alarm)?.isBefore(now) == true) alarm.copy(enabled = false) else alarm
        })

    /**
     * What to keep when the user saves [edited] over these settings at [now]. An alarm left as it
     * was may have rung while the page was open: that doesn't set it again.
     */
    fun replacedBy(edited: WatchSettings, now: LocalDateTime): WatchSettings {
        val current = withoutSpentAlarms(now)
        return edited.copy(
            alarmsSetAt = now,
            alarms = edited.alarms.mapIndexed { i, alarm ->
                if (alarm == alarms.getOrNull(i)) current.alarms[i] else alarm
            },
        )
    }

    /**
     * All the packets that put these settings on the watch. [retroWatch] adds the ones only
     * RetroWatch knows; the stock firmware must not get them.
     */
    fun toPackets(retroWatch: Boolean): List<ByteArray> = buildList {
        add(WatchCommands.deviceName(watchName))
        add(WatchCommands.hourFormat(twelveHourClock))
        add(WatchCommands.screenOnTime(screenOnSeconds))
        add(WatchCommands.language(language))
        add(WatchCommands.raiseToWake(raiseToWake.enabled, raiseToWake.window))
        add(WatchCommands.doNotDisturb(doNotDisturb.enabled, doNotDisturb.window))
        add(WatchCommands.sleepWindow(sleepTracking.enabled, sleepTracking.window))
        add(WatchCommands.sedentaryReminder(sedentaryReminder))
        add(WatchCommands.disconnectAlert(disconnectAlert))
        add(WatchCommands.waterReminders(waterReminders))
        add(WatchCommands.breathingReminders(breathingReminders))
        add(WatchCommands.heartRateAlarm(heartRateAlarm.enabled, heartRateAlarm.limitBpm))
        add(WatchCommands.autoMeasure(autoMeasure, AUTO_MEASURE_INTERVAL_MINUTES))
        add(WatchCommands.userProfile(profile))
        ownAlarms.forEach { addAll(WatchCommands.alarm(it)) }
        if (retroWatch) {
            add(WatchCommands.screens(screens))
            add(WatchCommands.messageStyle(messageStyle))
            add(FaceCommands.setColours(mapOf(FaceCommands.BACKGROUND to faceBackground, FaceCommands.MAIN_COLOUR to faceColour)))
        }
    }

    companion object {
        const val SLEEP_AS_ANDROID_SLOT = Alarm.SLOTS - 1
        const val AUTO_MEASURE_INTERVAL_MINUTES = 30
        const val DEFAULT_SCREEN_ON_SECONDS = 10

        /** The watch language matching the phone's, or English. */
        fun phoneLanguage(): WatchLanguage {
            val locale = Locale.getDefault()
            return WatchLanguage.entries.firstOrNull { it.languageTag == locale.toLanguageTag() }
                ?: WatchLanguage.entries.firstOrNull { it.languageTag == locale.language }
                ?: WatchLanguage.ENGLISH
        }
    }
}
