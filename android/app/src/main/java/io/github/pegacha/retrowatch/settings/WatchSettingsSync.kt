package io.github.pegacha.retrowatch.settings

import io.github.pegacha.retrowatch.watch.WatchManager
import java.time.LocalDateTime
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.launch

/**
 * Holds the watch settings and puts them on the watch: when they are saved, and again after
 * every connection (as the vendor app did). Nothing is sent until the user has saved settings
 * once, so a fresh install doesn't overwrite what was set on the watch itself.
 */
class WatchSettingsSync(
    private val watchManager: WatchManager,
    private val store: WatchSettingsStore,
) {
    private val scope = CoroutineScope(SupervisorJob() + Dispatchers.IO)

    private val _settings = MutableStateFlow(store.load() ?: WatchSettings())
    val settings: StateFlow<WatchSettings> = _settings.asStateFlow()

    init {
        scope.launch {
            watchManager.sessions.collect { session ->
                if (session > 0 && store.load() != null) {
                    delay(AFTER_CONNECT_DELAY_MS) // after the clock and device info
                    switchOffSpentAlarms()
                    sendToWatch(_settings.value)
                }
            }
        }
        scope.launch {
            while (true) {
                delay(ALARM_CHECK_MS)
                switchOffSpentAlarms()
            }
        }
    }

    @Synchronized
    fun save(settings: WatchSettings) {
        keep(_settings.value.replacedBy(settings, LocalDateTime.now()))
        scope.launch { sendToWatch(_settings.value) }
    }

    /** The watch switches an alarm that rings once off by itself; sent again, it would ring every day. */
    @Synchronized
    private fun switchOffSpentAlarms() {
        val current = _settings.value
        val updated = current.withoutSpentAlarms(LocalDateTime.now())
        if (updated != current) keep(updated)
    }

    @Synchronized
    private fun keep(settings: WatchSettings) {
        store.save(settings)
        _settings.value = settings
    }

    private suspend fun sendToWatch(settings: WatchSettings) {
        // One at a time with a pause: the watch drops commands that arrive back to back.
        val retroWatch = watchManager.status.value.runningRetroWatch
        for (packet in settings.toPackets(retroWatch)) {
            if (!watchManager.sendAndWait(listOf(packet))) return
            delay(COMMAND_SPACING_MS)
        }
    }

    private companion object {
        const val AFTER_CONNECT_DELAY_MS = 2_000L
        const val COMMAND_SPACING_MS = 150L
        const val ALARM_CHECK_MS = 60 * 1000L
    }
}
