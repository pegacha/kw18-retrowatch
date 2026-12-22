package io.github.pegacha.retrowatch.sleepasandroid

import android.app.AlarmManager
import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import android.content.IntentFilter
import android.content.pm.PackageManager
import android.os.Build
import android.util.Log
import androidx.core.content.ContextCompat
import io.github.pegacha.retrowatch.protocol.Alarm
import io.github.pegacha.retrowatch.protocol.MusicKey
import io.github.pegacha.retrowatch.protocol.NotificationType
import io.github.pegacha.retrowatch.protocol.WatchCommands
import io.github.pegacha.retrowatch.protocol.WatchReply
import io.github.pegacha.retrowatch.settings.WatchSettings
import io.github.pegacha.retrowatch.settings.WatchSettingsSync
import io.github.pegacha.retrowatch.watch.WatchManager
import java.time.Duration
import java.time.Instant
import java.time.LocalDateTime
import java.time.LocalTime
import java.time.ZoneId
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.distinctUntilChanged
import kotlinx.coroutines.flow.map
import kotlinx.coroutines.launch

/**
 * Ties the watch to Sleep as Android's alarm, through its public Intent API
 * (https://github.com/urbandroid-team/sleep-docs, devs/intent_api.md):
 *
 * - While a Sleep as Android alarm rings, the watch buzzes and shows "Wake up".
 * - Meanwhile the watch's keys answer the alarm (WatchEventHandler passes them here first): "find phone" or music "next" snoozes,
 *   music play/pause dismisses (Sleep as Android still asks for its captcha, if one is set).
 * - The next Sleep as Android alarm is copied to the watch's last alarm slot, so the watch
 *   rings on its own if the phone is out of reach. Smart wake-up can't be copied: the watch
 *   rings at the alarm's set time.
 *
 * Its wearable add-on API would do more, but needs the app to be whitelisted by Urbandroid.
 */
class SleepAsAndroidAlarm(
    context: Context,
    private val watchManager: WatchManager,
    private val settingsSync: WatchSettingsSync,
) {
    private val appContext = context.applicationContext
    private val scope = CoroutineScope(SupervisorJob() + Dispatchers.Default)
    private var buzzing: Job? = null
    private val preferences = appContext.getSharedPreferences("sleep_as_android", Context.MODE_PRIVATE)

    private val isRinging: Boolean get() = buzzing?.isActive == true

    private val receiver = object : BroadcastReceiver() {
        override fun onReceive(context: Context, intent: Intent) {
            Log.i(TAG, "Received ${intent.action}")
            if (intent.action != AlarmManager.ACTION_NEXT_ALARM_CLOCK_CHANGED && !mayBeSleepAsAndroid(this)) return
            when (intent.action) {
                ALARM_STARTED -> startBuzzing()
                ALARM_DISMISSED, ALARM_SNOOZED -> {
                    stopBuzzing()
                    // So the watch doesn't ring later for an alarm already answered on the phone.
                    scope.launch { copyNextAlarmToWatch() }
                }
                AlarmManager.ACTION_NEXT_ALARM_CLOCK_CHANGED -> scope.launch { copyNextAlarmToWatch() }
            }
        }
    }

    init {
        // Sleep as Android's events only reach receivers registered at runtime.
        val filter = IntentFilter().apply {
            addAction(ALARM_STARTED)
            addAction(ALARM_DISMISSED)
            addAction(ALARM_SNOOZED)
            addAction(AlarmManager.ACTION_NEXT_ALARM_CLOCK_CHANGED)
        }
        ContextCompat.registerReceiver(appContext, receiver, filter, ContextCompat.RECEIVER_EXPORTED)

        scope.launch {
            settingsSync.settings
                .map { it.followSleepAsAndroid }
                .distinctUntilChanged()
                .collect { copyNextAlarmToWatch() }
        }
        scope.launch {
            watchManager.sessions.collect { session ->
                if (session > 0) {
                    delay(AFTER_CONNECT_DELAY_MS) // after the settings, which also write the alarms
                    copyNextAlarmToWatch()
                }
            }
        }
        scope.launch {
            // A one-off watch alarm only holds a time of day, so an alarm more than a day away
            // is copied later; checking now and then catches it.
            while (true) {
                delay(RECHECK_INTERVAL_MS)
                copyNextAlarmToWatch()
            }
        }
    }

    /**
     * Any app can send these events, and the receiver has to be open to them. They only count with
     * Sleep as Android installed and the option on, and, where Android names the sender, from it.
     */
    private fun mayBeSleepAsAndroid(received: BroadcastReceiver): Boolean {
        if (!settingsSync.settings.value.followSleepAsAndroid) return false
        val sender = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.UPSIDE_DOWN_CAKE) received.sentFromPackage else null
        if (sender != null) return sender == PACKAGE
        return try {
            appContext.packageManager.getApplicationInfo(PACKAGE, 0).enabled
        } catch (_: PackageManager.NameNotFoundException) {
            false
        }
    }

    private fun startBuzzing() {
        if (isRinging) return
        buzzing?.cancel()
        buzzing = scope.launch {
            watchManager.sendNotification(NotificationType.SYSTEM_REMINDER, "Wake up! Find phone: snooze")
            // The watch stops buzzing by itself after a while, so keep asking until the alarm ends.
            repeat(MAX_BUZZES) {
                watchManager.findWatch(true)
                delay(BUZZ_INTERVAL_MS)
            }
        }
    }

    private fun stopBuzzing() {
        buzzing?.cancel()
        buzzing = null
        watchManager.findWatch(false)
    }

    /**
     * Offers a key press from the watch to the ringing alarm. Returns true if the alarm used
     * it, so the caller doesn't also act on it (ring the phone, skip a song).
     */
    fun handleWatchKey(reply: WatchReply): Boolean {
        if (!isRinging) return false
        when (reply) {
            is WatchReply.FindPhone -> if (reply.start) snooze()
            is WatchReply.MusicControl -> when (reply.key) {
                MusicKey.NEXT -> snooze()
                MusicKey.PLAY, MusicKey.PAUSE -> dismiss()
                else -> return false
            }
            else -> return false
        }
        return true
    }

    private fun snooze() = sendToSleepAsAndroid(SNOOZE)

    private fun dismiss() = sendToSleepAsAndroid(DISMISS)

    private fun sendToSleepAsAndroid(action: String) {
        Log.i(TAG, "Sending $action")
        appContext.sendBroadcast(Intent(action).setPackage(PACKAGE))
        stopBuzzing()
    }

    /** Puts the next Sleep as Android alarm in the watch's last slot, or clears the slot. */
    private suspend fun copyNextAlarmToWatch() {
        if (!settingsSync.settings.value.followSleepAsAndroid || !watchManager.isConnected) return

        val next = nextSleepAsAndroidAlarm()
        val alarm = if (next != null && Duration.between(LocalDateTime.now(), next) < Duration.ofHours(23)) {
            Alarm(SLOT, enabled = true, time = next.toLocalTime().withSecond(0).withNano(0), label = "Sleep")
        } else {
            Alarm(SLOT, enabled = false, time = LocalTime.MIDNIGHT)
        }
        Log.i(TAG, "Watch alarm ${SLOT + 1} now: $alarm")
        watchManager.sendAndWait(WatchCommands.alarm(alarm))
    }

    /**
     * When Sleep as Android will next ring, as far as it can be known. Android only reveals the
     * soonest alarm of all apps, so the time last seen is remembered: while another app's alarm
     * comes before it, it is assumed to still be set.
     */
    private fun nextSleepAsAndroidAlarm(): LocalDateTime? {
        val next = appContext.getSystemService(AlarmManager::class.java).nextAlarmClock
        val time = when {
            next == null -> null
            next.showIntent?.creatorPackage == PACKAGE -> next.triggerTime
            // Had the remembered alarm still been the soonest, Android would be showing it.
            else -> preferences.getLong(LAST_SEEN_ALARM, 0).takeIf { it > next.triggerTime }
        }
        preferences.edit().putLong(LAST_SEEN_ALARM, time ?: 0).apply()
        return time?.let { LocalDateTime.ofInstant(Instant.ofEpochMilli(it), ZoneId.systemDefault()) }
    }

    private companion object {
        const val SLOT = WatchSettings.SLEEP_AS_ANDROID_SLOT
        const val TAG = "SleepAsAndroid"
        const val LAST_SEEN_ALARM = "last_seen_alarm"
        const val PACKAGE = "com.urbandroid.sleep"
        const val ALARM_STARTED = "com.urbandroid.sleep.alarmclock.ALARM_ALERT_START_AUTO"
        const val ALARM_DISMISSED = "com.urbandroid.sleep.alarmclock.ALARM_ALERT_DISMISS_AUTO"
        const val ALARM_SNOOZED = "com.urbandroid.sleep.alarmclock.ALARM_SNOOZE_CLICKED_ACTION_AUTO"
        const val SNOOZE = "com.urbandroid.sleep.alarmclock.ALARM_SNOOZE"
        const val DISMISS = "com.urbandroid.sleep.alarmclock.ALARM_DISMISS_CAPTCHA"

        const val BUZZ_INTERVAL_MS = 15_000L
        const val MAX_BUZZES = 40 // 10 minutes
        const val AFTER_CONNECT_DELAY_MS = 8_000L
        const val RECHECK_INTERVAL_MS = 30 * 60 * 1000L
    }
}
