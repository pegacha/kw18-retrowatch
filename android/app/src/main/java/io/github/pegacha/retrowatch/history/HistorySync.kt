package io.github.pegacha.retrowatch.history

import android.util.Log
import io.github.pegacha.retrowatch.protocol.Opcode
import io.github.pegacha.retrowatch.protocol.WatchCommands
import io.github.pegacha.retrowatch.protocol.WatchReply
import io.github.pegacha.retrowatch.watch.WatchManager
import java.time.LocalDate
import java.time.LocalDateTime
import java.time.LocalTime
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.CoroutineStart
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.async
import kotlinx.coroutines.coroutineScope
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.launch
import kotlinx.coroutines.sync.Mutex
import kotlinx.coroutines.sync.withLock
import kotlinx.coroutines.withTimeoutOrNull

/** What the history cards show. */
data class HistoryState(
    val week: List<DayTotals> = emptyList(),
    val lastNight: SleepSummary? = null,
    val latestHealth: HealthReading? = null,
    val lastSynced: LocalDateTime? = null,
)

/**
 * Copies the watch's 15-minute history to the phone: after each connection and every hour.
 * Asks which days hold data, then reads today and any earlier day not read since it ended.
 */
class HistorySync(
    private val watchManager: WatchManager,
    private val store: HistoryStore,
) {
    private val scope = CoroutineScope(SupervisorJob() + Dispatchers.IO)
    private val syncLock = Mutex()

    private val _state = MutableStateFlow(HistoryState())
    val state: StateFlow<HistoryState> = _state.asStateFlow()

    init {
        // Every history record is saved, including the ones the watch sends without being asked.
        scope.launch {
            watchManager.replies.collect { reply ->
                if (reply is WatchReply.HistoryRecord) store.save(reply)
            }
        }
        scope.launch {
            watchManager.sessions.collect { session ->
                if (session > 0) {
                    delay(AFTER_CONNECT_DELAY_MS) // after the clock, info and weather commands
                    sync()
                }
            }
        }
        scope.launch {
            while (true) {
                delay(SYNC_INTERVAL_MS)
                sync()
            }
        }
        scope.launch { refreshState(lastSynced = null) }
    }

    fun syncNow() {
        scope.launch { sync() }
    }

    private suspend fun sync() = syncLock.withLock {
        if (!watchManager.isConnected) return@withLock

        // The watch only answers this once its clock was set on the current connection.
        val dataDays = request(WatchCommands.requestDataDays()) { it is WatchReply.DataDays } as? WatchReply.DataDays
        if (dataDays == null) Log.w(TAG, "No answer to the data-days request; reading today only")

        val today = LocalDate.now()
        val daysToRead = (dataDays?.daysAgo ?: listOf(0))
            .filter { daysAgo -> daysAgo == 0 || !store.hasCompleteDay(today.minusDays(daysAgo.toLong())) }
            .sortedDescending() // oldest first
        for (daysAgo in daysToRead) {
            val finished = request(WatchCommands.requestDayHistory(daysAgo), DAY_TIMEOUT_MS) { reply ->
                (reply is WatchReply.HistoryRecord && reply.isLastOfDay) ||
                    (reply is WatchReply.Failure && reply.opcode == Opcode.DAY_HISTORY.code)
            }
            if (finished == null) Log.w(TAG, "Day -$daysAgo didn't finish in time")
            // The watch counts back from its own date: past midnight, the rest waits an hour.
            if (LocalDate.now() != today) break
            if (finished != null && daysAgo > 0 && LocalTime.now() >= LAST_SLOT_SAVED) {
                store.markComplete(today.minusDays(daysAgo.toLong()))
            }
        }
        refreshState(lastSynced = LocalDateTime.now())
    }

    /** Sends [packet] and waits for the first reply that [matches], or null after [timeoutMs]. */
    private suspend fun request(
        packet: ByteArray,
        timeoutMs: Long = REPLY_TIMEOUT_MS,
        matches: (WatchReply) -> Boolean,
    ): WatchReply? = coroutineScope {
        // Start listening before sending, so a fast reply isn't missed.
        val reply = async(start = CoroutineStart.UNDISPATCHED) { watchManager.replies.first(matches) }
        if (!watchManager.sendAndWait(listOf(packet))) {
            reply.cancel()
            return@coroutineScope null
        }
        withTimeoutOrNull(timeoutMs) { reply.await() }.also { reply.cancel() }
    }

    private fun refreshState(lastSynced: LocalDateTime?) {
        val today = LocalDate.now()
        _state.value = HistoryState(
            week = store.dailyTotals(days = 7, today = today),
            lastNight = store.sleepEndingOn(today),
            latestHealth = store.latestHealthReading(),
            lastSynced = lastSynced ?: _state.value.lastSynced,
        )
    }

    private companion object {
        const val TAG = "HistorySync"
        const val AFTER_CONNECT_DELAY_MS = 6_000L
        const val SYNC_INTERVAL_MS = 60 * 60 * 1000L
        const val REPLY_TIMEOUT_MS = 5_000L
        const val DAY_TIMEOUT_MS = 20_000L
        /** The watch saves a day's last slot just after midnight. */
        val LAST_SLOT_SAVED: LocalTime = LocalTime.of(0, 5)
    }
}
