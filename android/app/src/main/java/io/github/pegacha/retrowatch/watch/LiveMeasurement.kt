package io.github.pegacha.retrowatch.watch

import io.github.pegacha.retrowatch.protocol.WatchCommands
import io.github.pegacha.retrowatch.protocol.WatchReply
import io.github.pegacha.retrowatch.settings.WatchSettings
import io.github.pegacha.retrowatch.settings.WatchSettingsSync
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.collectLatest
import kotlinx.coroutines.flow.filterIsInstance
import kotlinx.coroutines.flow.update
import kotlinx.coroutines.launch

/** What the "Measure now" card shows. */
data class MeasurementState(
    val running: Boolean = false,
    val secondsLeft: Int = 0,
    val latest: WatchReply.Measurement? = null,
    /** The last run ended without the watch taking a reading. */
    val failed: Boolean = false,
)

/**
 * Has the watch take a reading now. The KW18's stock firmware ignores the vendor app's measure
 * command, so this shortens its automatic measuring to every minute and asks it to report its
 * latest values every few seconds. Those are the old ones until the watch has measured.
 * RetroWatch measures as soon as it's asked (its heart rate only) and reports 0 until it has one.
 */
class LiveMeasurement(
    private val watchManager: WatchManager,
    private val settingsSync: WatchSettingsSync,
) {
    private val scope = CoroutineScope(SupervisorJob() + Dispatchers.Default)
    private var timer: Job? = null

    /** The values the watch held before this run. */
    private var stored: WatchReply.Measurement? = null

    /** The watch still has to be given its own auto measure setting back. */
    private var restorePending = false

    private val _state = MutableStateFlow(MeasurementState())
    val state: StateFlow<MeasurementState> = _state.asStateFlow()

    init {
        scope.launch {
            watchManager.replies.filterIsInstance<WatchReply.Measurement>().collect(::onReading)
        }
        scope.launch {
            watchManager.sessions.collectLatest { session ->
                if (session == 0) return@collectLatest
                delay(AFTER_CONNECT_DELAY_MS) // after the settings, which also set the interval
                if (_state.value.running) startOnWatch() else if (restorePending) restoreWatch()
            }
        }
    }

    fun start() {
        timer?.cancel()
        stored = null
        _state.value = MeasurementState(running = true, secondsLeft = DURATION_SECONDS)
        timer = scope.launch {
            if (!startOnWatch()) {
                _state.value = MeasurementState()
                return@launch
            }
            while (_state.value.secondsLeft > 0) {
                delay(1_000)
                _state.update { it.copy(secondsLeft = it.secondsLeft - 1) }
            }
            _state.update { it.copy(failed = it.latest == null) }
            stop()
        }
    }

    fun stop() {
        timer?.cancel()
        timer = null
        _state.update { it.copy(running = false, secondsLeft = 0) }
        scope.launch { restoreWatch() }
    }

    private fun onReading(reading: WatchReply.Measurement) {
        if (!_state.value.running || reading.heartRate == 0) return
        if (watchManager.status.value.runningRetroWatch) {
            // RetroWatch measures when asked and reports 0 until it has a reading: the first is new.
            _state.update { it.copy(latest = reading, secondsLeft = minOf(it.secondsLeft, RETROWATCH_DONE_SECONDS)) }
            return
        }
        val old = stored
        if (old == null) {
            stored = reading
            return
        }
        _state.update {
            when {
                it.latest != null -> it.copy(latest = reading)
                reading == old -> it
                // The sensor has started; give the values a little time to settle.
                else -> it.copy(latest = reading, secondsLeft = minOf(it.secondsLeft, SETTLE_SECONDS))
            }
        }
    }

    private suspend fun startOnWatch(): Boolean {
        restorePending = true
        return watchManager.sendAndWait(
            listOf(
                WatchCommands.autoMeasure(true, MEASURE_INTERVAL_MINUTES),
                WatchCommands.liveReadings(true, REPORT_INTERVAL_SECONDS),
            ),
        )
    }

    private suspend fun restoreWatch() {
        val autoMeasure = settingsSync.settings.value.autoMeasure
        val restored = watchManager.sendAndWait(
            listOf(
                WatchCommands.liveReadings(false),
                WatchCommands.autoMeasure(autoMeasure, WatchSettings.AUTO_MEASURE_INTERVAL_MINUTES),
            ),
        )
        if (restored) restorePending = false
    }

    private companion object {
        /** The watch starts within a minute and a half; see [SETTLE_SECONDS] for after that. */
        const val DURATION_SECONDS = 120
        const val SETTLE_SECONDS = 30
        /** RetroWatch's reading is final: the card closes shortly after it. */
        const val RETROWATCH_DONE_SECONDS = 3
        const val MEASURE_INTERVAL_MINUTES = 1
        const val REPORT_INTERVAL_SECONDS = 5
        const val AFTER_CONNECT_DELAY_MS = 8_000L
    }
}
