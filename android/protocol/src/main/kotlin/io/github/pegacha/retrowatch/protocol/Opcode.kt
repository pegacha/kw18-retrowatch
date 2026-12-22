package io.github.pegacha.retrowatch.protocol

/** First byte of every packet. Values come from the vendor app (see the BLE Protocol note). */
enum class Opcode(val code: Int) {
    TIME_SYNC(0x01),
    USER_PROFILE(0x02),
    CURRENT_ACTIVITY(0x03),
    FIND_WATCH(0x04),
    DISCONNECT_ALERT(0x05),
    BUTTON_EVENT(0x06),
    CAMERA_MODE(0x07),
    SEDENTARY_REMINDER(0x08),
    SLEEP_WINDOW(0x09),
    BATTERY(0x0B),
    DEVICE_INFO(0x0C),
    ALARM(0x0D),
    RESTART(0x0E),
    DATA_DAYS(0x0F),
    NOTIFICATION(0x12),
    HOUR_FORMAT(0x15),
    AUTO_MEASURE(0x19),
    LANGUAGE(0x1A),
    RAISE_TO_WAKE(0x1B),
    ALARM_LABEL(0x1C),
    WEATHER(0x1D),
    REJECT_CALL(0x1F),
    DO_NOT_DISTURB(0x21),
    DAY_HISTORY(0x24),
    WATER_REMINDERS(0x27),
    SCREEN_ON_TIME(0x2A),
    DEVICE_NAME(0x2C),
    BREATHING_REMINDERS(0x31),
    HEART_RATE_ALARM(0x32),
    MUSIC_CONTROL(0x33),
    LIVE_READINGS(0x38),

    /** RetroWatch's own: the screens its button steps through. */
    SCREENS(0x7E);

    companion object {
        /** A reply with this bit set means the command failed or had no data. */
        const val FAILURE_FLAG = 0x80

        fun fromCode(code: Int): Opcode? = entries.firstOrNull { it.code == code }
    }
}

/**
 * Notification categories, from the vendor app's CommandManager.MASSAGE_*_ID constants.
 * The watch may show a different icon for each; which icons this firmware actually has is untested.
 */
enum class NotificationType(val code: Int) {
    CALL(1),
    SMS(2),
    WECHAT(3),
    QQ(4),
    MESSENGER(5),
    SKYPE(6),
    TWITTER(7),
    WHATSAPP(8),
    Q365(9),
    ANDDO(10),
    SYSTEM_REMINDER(11),
    INSTAGRAM(12),
    AMAZON(13),
    SNAPCHAT(14),
    GMAIL(15),
    YOUTUBE(16),
    FACEBOOK(17),
    LINKEDIN(18),
    LINE(19),
    VIMEO(20),
    PINTEREST(21),
    KAKAOTALK(23),
    ZALO(24),
    TELEGRAM(25),

    /** What the vendor app sends for any other app. */
    OTHER(100),
}

/** What RetroWatch shows when a message comes, in the order of their codes in 7E 02. */
enum class MessageStyle {
    /** Which app sent it; the text after holding the button. */
    APP_ONLY,

    /** As much of the text as fits, then "...". */
    CUT,

    /** The whole text, a line at a time. */
    SCROLL,
}

/** RetroWatch's screens, in the order its button steps through them (the bit each has in 7E). */
enum class WatchScreen(val label: String) {
    FACE("Face"),
    ACTIVITY("Activity: steps, distance, kcal, goal"),
    SLEEP("Sleep"),
    HEART_RATE("Heart rate"),
    MESSAGES("Messages"),
    MUSIC("Music"),
    FIND_PHONE("Find phone"),
    STOPWATCH("Stopwatch"),
    POWER("Power: switch off, restart"),
    INFO("Info: firmware, battery, sensors"),
}
