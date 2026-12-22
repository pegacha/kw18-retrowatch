package io.github.pegacha.retrowatch.weather

import android.content.Context
import android.util.Log
import io.github.pegacha.retrowatch.ble.ConnectionState
import io.github.pegacha.retrowatch.data.WatchPreferences
import io.github.pegacha.retrowatch.protocol.WeatherReport
import io.github.pegacha.retrowatch.watch.WatchManager
import java.time.LocalDateTime
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.update
import kotlinx.coroutines.launch
import kotlinx.coroutines.sync.Mutex
import kotlinx.coroutines.sync.withLock

/** What the weather card shows. */
data class WeatherState(
    val place: Place? = null,
    val lastReport: WeatherReport? = null,
    /** Where [lastReport] is for. */
    val reportPlace: Place? = null,
    /** When [lastReport] was fetched. */
    val reportTime: LocalDateTime? = null,
    val lastSent: LocalDateTime? = null,
    /** Credit for the source of [lastReport]. */
    val creditLine: String? = null,
    val error: String? = null,
)

/**
 * Keeps the watch's weather screen current: sends a report after every connection and
 * then every hour. Uses the place saved the last time the app was open.
 *
 * In Portugal the weather comes from IPMA; elsewhere, or if IPMA fails, from Open-Meteo.
 */
class WeatherUpdater(
    context: Context,
    private val preferences: WatchPreferences,
    private val watchManager: WatchManager,
) {
    private val scope = CoroutineScope(SupervisorJob() + Dispatchers.Default)
    private val placeFinder = PlaceFinder(context.applicationContext)
    private val ipma = IpmaClient()
    private val openMeteo = OpenMeteoClient()
    private val updateLock = Mutex()

    private val _state = MutableStateFlow(WeatherState(place = preferences.weatherPlace))
    val state: StateFlow<WeatherState> = _state.asStateFlow()

    init {
        scope.launch {
            watchManager.sessions.collect { session ->
                if (session > 0) {
                    delay(AFTER_CONNECT_DELAY_MS) // let the connect-time commands go first
                    sendWeather()
                }
            }
        }
        scope.launch {
            while (true) {
                delay(UPDATE_INTERVAL_MS)
                sendWeather()
            }
        }
    }

    /** Call while the app is open: saves where the phone is now, and sends if the watch's report is out of date. */
    fun onAppOpened() {
        scope.launch {
            refreshPlace()
            sendWeather(onlyIfStale = true)
        }
    }

    /** The "Send weather now" button. */
    fun sendNow() {
        scope.launch {
            refreshPlace()
            _state.update { it.copy(lastSent = null) }  // fetched afresh, however recent the last
            sendWeather()
        }
    }

    private suspend fun refreshPlace() {
        val found = placeFinder.currentPlace() ?: return
        // Offline, Android can't name the town: near the last one, keep that name.
        val known = _state.value.place
        val place = if (found.city.isEmpty() && known != null && known.isNear(found)) known else found
        preferences.weatherPlace = place
        _state.update { it.copy(place = place) }
    }

    /**
     * Sends a report for the saved place: a fresh one, or the last again when it's recent and for
     * the same town. [onlyIfStale] skips it altogether then: the watch already has it.
     */
    private suspend fun sendWeather(onlyIfStale: Boolean = false) {
        // Checked inside the lock, so triggers that arrive together send only once.
        updateLock.withLock {
            val place = _state.value.place ?: return
            if (watchManager.status.value.connection != ConnectionState.READY) return
            if (!isStale(place)) {
                if (!onlyIfStale) _state.value.lastReport?.let(watchManager::sendWeather)
                return
            }

            val sources = if (place.countryCode == PORTUGAL) listOf(ipma, openMeteo) else listOf(openMeteo)
            var lastError: Exception? = null
            for (source in sources) {
                try {
                    val report = source.fetch(place)
                    watchManager.sendWeather(report)
                    _state.update {
                        it.copy(lastReport = report, reportPlace = place, reportTime = LocalDateTime.now(), lastSent = LocalDateTime.now(), creditLine = source.creditLine, error = null)
                    }
                    return
                } catch (error: Exception) {
                    Log.w(TAG, "${source.creditLine} failed", error)
                    lastError = error
                }
            }
            _state.update { it.copy(error = lastError?.message ?: lastError?.javaClass?.simpleName) }
        }
    }

    private fun isStale(place: Place): Boolean {
        val state = _state.value
        val lastSent = state.lastSent ?: return true
        return state.reportPlace != place ||
            lastSent.isBefore(LocalDateTime.now().minusMinutes(STALE_AFTER_MINUTES))
    }

    private companion object {
        const val TAG = "WeatherUpdater"
        const val PORTUGAL = "PT"
        const val AFTER_CONNECT_DELAY_MS = 3_000L
        const val UPDATE_INTERVAL_MS = 60 * 60 * 1000L
        const val STALE_AFTER_MINUTES = 30L
    }
}
