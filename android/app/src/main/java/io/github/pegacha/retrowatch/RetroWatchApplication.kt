package io.github.pegacha.retrowatch

import android.app.Application
import io.github.pegacha.retrowatch.appearance.AppearanceStore
import io.github.pegacha.retrowatch.battery.BatteryLog
import io.github.pegacha.retrowatch.battery.BatteryLogger
import io.github.pegacha.retrowatch.data.WatchPreferences
import io.github.pegacha.retrowatch.firmware.FirmwareSender
import io.github.pegacha.retrowatch.face.GoogleFonts
import io.github.pegacha.retrowatch.health.HealthConnectExport
import io.github.pegacha.retrowatch.history.HistoryStore
import io.github.pegacha.retrowatch.history.HistorySync
import io.github.pegacha.retrowatch.notifications.NotificationApps
import io.github.pegacha.retrowatch.phone.BatteryAlert
import io.github.pegacha.retrowatch.phone.PhoneOptionsStore
import io.github.pegacha.retrowatch.phone.WatchEventHandler
import io.github.pegacha.retrowatch.settings.WatchSettingsStore
import io.github.pegacha.retrowatch.settings.WatchSettingsSync
import io.github.pegacha.retrowatch.sleepasandroid.SleepAsAndroidAlarm
import io.github.pegacha.retrowatch.update.AppUpdater
import io.github.pegacha.retrowatch.watch.LiveMeasurement
import io.github.pegacha.retrowatch.watch.WatchManager
import io.github.pegacha.retrowatch.weather.WeatherUpdater

/**
 * Holds the app-wide objects. Activities and services reach them through
 * `(application as RetroWatchApplication)`; no dependency-injection framework is used.
 */
class RetroWatchApplication : Application() {

    lateinit var preferences: WatchPreferences
        private set

    lateinit var watchManager: WatchManager
        private set

    lateinit var firmwareSender: FirmwareSender
        private set

    lateinit var weatherUpdater: WeatherUpdater
        private set

    lateinit var appUpdater: AppUpdater
        private set

    lateinit var historySync: HistorySync
        private set

    lateinit var settingsSync: WatchSettingsSync
        private set

    lateinit var liveMeasurement: LiveMeasurement
        private set

    lateinit var googleFonts: GoogleFonts
        private set

    lateinit var appearanceStore: AppearanceStore
        private set

    lateinit var phoneOptionsStore: PhoneOptionsStore
        private set

    lateinit var historyStore: HistoryStore
        private set

    lateinit var batteryLogger: BatteryLogger
        private set

    lateinit var notificationApps: NotificationApps
        private set

    lateinit var healthConnectExport: HealthConnectExport
        private set

    private lateinit var sleepAsAndroidAlarm: SleepAsAndroidAlarm

    private lateinit var watchEventHandler: WatchEventHandler

    private lateinit var batteryAlert: BatteryAlert

    override fun onCreate() {
        super.onCreate()
        preferences = WatchPreferences(this)
        watchManager = WatchManager(this, preferences)
        firmwareSender = FirmwareSender(watchManager)
        weatherUpdater = WeatherUpdater(this, preferences, watchManager)
        appUpdater = AppUpdater(this, watchManager)
        historyStore = HistoryStore(this)
        historySync = HistorySync(watchManager, historyStore)
        healthConnectExport = HealthConnectExport(this, historyStore, historySync.state)
        settingsSync = WatchSettingsSync(watchManager, WatchSettingsStore(this))
        liveMeasurement = LiveMeasurement(watchManager, settingsSync)
        googleFonts = GoogleFonts(this)
        appearanceStore = AppearanceStore(this)
        phoneOptionsStore = PhoneOptionsStore(this)
        batteryAlert = BatteryAlert(this, watchManager, phoneOptionsStore)
        batteryLogger = BatteryLogger(BatteryLog(this), watchManager)
        notificationApps = NotificationApps(this)
        sleepAsAndroidAlarm = SleepAsAndroidAlarm(this, watchManager, settingsSync)
        watchEventHandler = WatchEventHandler(this, watchManager, sleepAsAndroidAlarm)
    }
}
