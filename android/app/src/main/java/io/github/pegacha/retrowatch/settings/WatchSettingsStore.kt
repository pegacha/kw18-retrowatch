package io.github.pegacha.retrowatch.settings

import android.content.Context
import androidx.core.content.edit
import io.github.pegacha.retrowatch.protocol.Alarm
import io.github.pegacha.retrowatch.protocol.DailyReminders
import io.github.pegacha.retrowatch.protocol.FaceDesign
import io.github.pegacha.retrowatch.protocol.FaceFont
import io.github.pegacha.retrowatch.protocol.FaceInfo
import io.github.pegacha.retrowatch.protocol.FaceTemplate
import io.github.pegacha.retrowatch.protocol.MessageStyle
import io.github.pegacha.retrowatch.protocol.SedentaryReminder
import io.github.pegacha.retrowatch.protocol.TextEffect
import io.github.pegacha.retrowatch.protocol.TimeWindow
import io.github.pegacha.retrowatch.protocol.UserProfile
import io.github.pegacha.retrowatch.protocol.WatchLanguage
import io.github.pegacha.retrowatch.protocol.WatchScreen
import java.time.DayOfWeek
import java.time.LocalDateTime
import java.time.LocalTime
import org.json.JSONArray
import org.json.JSONObject

/** Saves the watch settings as one JSON document in shared preferences. */
class WatchSettingsStore(context: Context) {

    private val preferences = context.getSharedPreferences("watch_settings", Context.MODE_PRIVATE)

    /** The saved settings, or null if the user never saved any. */
    fun load(): WatchSettings? {
        val json = preferences.getString(KEY_SETTINGS, null) ?: return null
        return runCatching { fromJson(JSONObject(json)) }.getOrNull()
    }

    fun save(settings: WatchSettings) = preferences.edit { putString(KEY_SETTINGS, toJson(settings).toString()) }

    private fun toJson(settings: WatchSettings) = JSONObject().apply {
        put("watchName", settings.watchName)
        put("twelveHourClock", settings.twelveHourClock)
        put("screenOnSeconds", settings.screenOnSeconds)
        put("language", settings.language.name)
        put("raiseToWake", settings.raiseToWake.toJson())
        put("doNotDisturb", settings.doNotDisturb.toJson())
        put("sleepTracking", settings.sleepTracking.toJson())
        put("sedentaryReminder", JSONObject().apply {
            put("enabled", settings.sedentaryReminder.enabled)
            put("window", settings.sedentaryReminder.window.toJson())
            put("days", settings.sedentaryReminder.days.toJson())
        })
        put("disconnectAlert", settings.disconnectAlert)
        put("profile", JSONObject().apply {
            put("age", settings.profile.age)
            put("isMale", settings.profile.isMale)
            put("heightCm", settings.profile.heightCm)
            put("weightKg", settings.profile.weightKg)
            put("stepGoal", settings.profile.stepGoal)
        })
        put("followSleepAsAndroid", settings.followSleepAsAndroid)
        put("waterReminders", settings.waterReminders.toJson())
        put("breathingReminders", settings.breathingReminders.toJson())
        put("heartRateAlarm", JSONObject().apply {
            put("enabled", settings.heartRateAlarm.enabled)
            put("limitBpm", settings.heartRateAlarm.limitBpm)
        })
        put("autoMeasure", settings.autoMeasure)
        put("faceColour", settings.faceColour)
        put("faceBackground", settings.faceBackground)
        put("screens", JSONArray(settings.screens.map { it.name }))
        put("messageStyle", settings.messageStyle.name)
        put("originalFace", settings.originalFace)
        put("faceDesign", settings.faceDesign.toJson())
        put("alarmsSetAt", settings.alarmsSetAt.toString())
        put("alarms", JSONArray(settings.alarms.map { alarm ->
            JSONObject().apply {
                put("enabled", alarm.enabled)
                put("time", alarm.time.toString())
                put("days", alarm.days.toJson())
                put("label", alarm.label)
            }
        }))
    }

    /** Settings added after the first version are optional, so older saves still load. */
    private fun fromJson(json: JSONObject): WatchSettings {
        val defaults = WatchSettings()
        val sedentary = json.getJSONObject("sedentaryReminder")
        val profile = json.getJSONObject("profile")
        val alarms = json.getJSONArray("alarms")
        return WatchSettings(
            twelveHourClock = json.getBoolean("twelveHourClock"),
            language = WatchLanguage.valueOf(json.getString("language")),
            raiseToWake = json.getJSONObject("raiseToWake").toScheduledSwitch(),
            doNotDisturb = json.getJSONObject("doNotDisturb").toScheduledSwitch(),
            sleepTracking = json.getJSONObject("sleepTracking").toScheduledSwitch(),
            sedentaryReminder = SedentaryReminder(
                enabled = sedentary.getBoolean("enabled"),
                window = sedentary.getJSONObject("window").toTimeWindow(),
                days = sedentary.getJSONArray("days").toDays(),
            ),
            disconnectAlert = json.getBoolean("disconnectAlert"),
            followSleepAsAndroid = json.optBoolean("followSleepAsAndroid", defaults.followSleepAsAndroid),
            waterReminders = json.optJSONObject("waterReminders")?.toDailyReminders() ?: defaults.waterReminders,
            breathingReminders = json.optJSONObject("breathingReminders")?.toDailyReminders() ?: defaults.breathingReminders,
            heartRateAlarm = json.optJSONObject("heartRateAlarm")
                ?.let { HeartRateAlarm(it.getBoolean("enabled"), it.getInt("limitBpm")) }
                ?: defaults.heartRateAlarm,
            autoMeasure = json.optBoolean("autoMeasure", defaults.autoMeasure),
            faceColour = json.optInt("faceColour", defaults.faceColour),
            faceBackground = json.optInt("faceBackground", defaults.faceBackground),
            screens = json.optJSONArray("screens")
                ?.let { array -> (0 until array.length()).mapNotNull { i -> WatchScreen.entries.firstOrNull { it.name == array.getString(i) } } }
                ?.toSet() ?: defaults.screens,
            messageStyle = MessageStyle.entries.firstOrNull { it.name == json.optString("messageStyle") } ?: defaults.messageStyle,
            originalFace = json.optBoolean("originalFace", defaults.originalFace),
            faceDesign = json.optJSONObject("faceDesign")?.toFaceDesign() ?: defaults.faceDesign,
            screenOnSeconds = json.optInt("screenOnSeconds", defaults.screenOnSeconds),
            watchName = json.optString("watchName", defaults.watchName),
            profile = UserProfile(
                age = profile.getInt("age"),
                isMale = profile.getBoolean("isMale"),
                heightCm = profile.getInt("heightCm"),
                weightKg = profile.getInt("weightKg"),
                stepGoal = profile.getInt("stepGoal"),
            ),
            alarmsSetAt = json.optString("alarmsSetAt").takeIf { it.isNotEmpty() }?.let(LocalDateTime::parse) ?: defaults.alarmsSetAt,
            alarms = (0 until alarms.length()).map { slot ->
                val alarm = alarms.getJSONObject(slot)
                Alarm(
                    slot = slot,
                    enabled = alarm.getBoolean("enabled"),
                    time = LocalTime.parse(alarm.getString("time")),
                    days = alarm.getJSONArray("days").toDays(),
                    label = alarm.getString("label"),
                )
            },
        )
    }

    private fun DailyReminders.toJson() = JSONObject().apply {
        put("enabled", enabled)
        put("times", JSONArray(times.map { it.toString() }))
    }

    private fun JSONObject.toDailyReminders(): DailyReminders {
        val times = getJSONArray("times")
        return DailyReminders(getBoolean("enabled"), (0 until times.length()).map { LocalTime.parse(times.getString(it)) })
    }

    private fun FaceDesign.toJson() = JSONObject().apply {
        put("template", template.name)
        put("font", font.name)
        put("googleFont", googleFont)
        put("effect", effect.name)
        put("background", background)
        put("main", main)
        put("accent", accent)
        put("effectColour", effectColour)
        put("seconds", seconds)
        put("info", JSONArray(info.map { it.name }))
    }

    // Names this app version doesn't know fall back to the defaults.
    private fun JSONObject.toFaceDesign(): FaceDesign {
        val defaults = FaceDesign()
        val infoNames = optJSONArray("info")?.let { array -> (0 until array.length()).map { array.getString(it) } }
        return FaceDesign(
            template = FaceTemplate.entries.firstOrNull { it.name == optString("template") } ?: defaults.template,
            font = FaceFont.entries.firstOrNull { it.name == optString("font") } ?: defaults.font,
            googleFont = optString("googleFont").ifEmpty { null },
            effect = TextEffect.entries.firstOrNull { it.name == optString("effect") } ?: defaults.effect,
            background = optInt("background", defaults.background),
            main = optInt("main", defaults.main),
            accent = optInt("accent", defaults.accent),
            effectColour = optInt("effectColour", defaults.effectColour),
            seconds = optBoolean("seconds", defaults.seconds),
            info = infoNames?.mapNotNull { name -> FaceInfo.entries.firstOrNull { it.name == name } }?.toSet() ?: defaults.info,
        )
    }

    private fun ScheduledSwitch.toJson() = JSONObject().apply {
        put("enabled", enabled)
        put("window", window.toJson())
    }

    private fun TimeWindow.toJson() = JSONObject().apply {
        put("start", start.toString())
        put("end", end.toString())
    }

    private fun Set<DayOfWeek>.toJson() = JSONArray(map { it.name })

    private fun JSONObject.toScheduledSwitch() =
        ScheduledSwitch(getBoolean("enabled"), getJSONObject("window").toTimeWindow())

    private fun JSONObject.toTimeWindow() =
        TimeWindow(LocalTime.parse(getString("start")), LocalTime.parse(getString("end")))

    private fun JSONArray.toDays(): Set<DayOfWeek> = (0 until length()).map { DayOfWeek.valueOf(getString(it)) }.toSet()

    private companion object {
        const val KEY_SETTINGS = "settings"
    }
}
