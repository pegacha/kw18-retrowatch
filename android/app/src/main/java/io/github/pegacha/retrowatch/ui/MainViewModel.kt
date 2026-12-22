package io.github.pegacha.retrowatch.ui

import android.app.Application
import android.net.Uri
import android.util.Log
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.lifecycle.AndroidViewModel
import androidx.lifecycle.viewModelScope
import io.github.pegacha.retrowatch.RetroWatchApplication
import io.github.pegacha.retrowatch.appearance.Appearance
import io.github.pegacha.retrowatch.battery.BatteryHistory
import io.github.pegacha.retrowatch.ble.FoundWatch
import io.github.pegacha.retrowatch.ble.WatchScanner
import io.github.pegacha.retrowatch.data.Permissions
import io.github.pegacha.retrowatch.face.AndroidGlyphs
import io.github.pegacha.retrowatch.health.HealthConnectState
import io.github.pegacha.retrowatch.history.HistoryCsv
import io.github.pegacha.retrowatch.history.HistoryState
import io.github.pegacha.retrowatch.notifications.NotificationApp
import io.github.pegacha.retrowatch.phone.CallRejecter
import io.github.pegacha.retrowatch.phone.PhoneOptions
import io.github.pegacha.retrowatch.protocol.FaceDesign
import io.github.pegacha.retrowatch.protocol.FaceTemplates
import io.github.pegacha.retrowatch.protocol.NotificationType
import io.github.pegacha.retrowatch.protocol.WatchReply
import io.github.pegacha.retrowatch.service.WatchService
import io.github.pegacha.retrowatch.settings.WatchSettings
import io.github.pegacha.retrowatch.update.UpdateState
import io.github.pegacha.retrowatch.watch.MeasurementState
import io.github.pegacha.retrowatch.watch.WatchStatus
import io.github.pegacha.retrowatch.weather.WeatherState
import java.io.IOException
import java.time.LocalDateTime
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.flow.Flow
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.catch
import kotlinx.coroutines.flow.filter
import kotlinx.coroutines.flow.update
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import kotlinx.coroutines.withTimeoutOrNull

data class PermissionState(
    val allGranted: Boolean = false,
    val notificationAccess: Boolean = false,
    val location: Boolean = false,
    val installUpdates: Boolean = false,
    /** Allowed to hang up calls, for the watch's reject key. */
    val rejectCalls: Boolean = false,
)

data class ScanState(
    val isScanning: Boolean = false,
    val foundWatches: List<FoundWatch> = emptyList(),
    val error: String? = null,
)

class MainViewModel(application: Application) : AndroidViewModel(application) {

    private val watchManager = (application as RetroWatchApplication).watchManager
    private val weatherUpdater = (application as RetroWatchApplication).weatherUpdater
    private val appUpdater = (application as RetroWatchApplication).appUpdater
    private val historySync = (application as RetroWatchApplication).historySync
    private val settingsSync = (application as RetroWatchApplication).settingsSync
    private val liveMeasurement = (application as RetroWatchApplication).liveMeasurement
    private val notificationApps = (application as RetroWatchApplication).notificationApps
    private val healthConnectExport = (application as RetroWatchApplication).healthConnectExport
    private val phoneOptionsStore = (application as RetroWatchApplication).phoneOptionsStore
    private val historyStore = (application as RetroWatchApplication).historyStore
    private val batteryLogger = (application as RetroWatchApplication).batteryLogger
    private val scanner = WatchScanner(application)
    private var scanJob: Job? = null

    val watchStatus: StateFlow<WatchStatus> = watchManager.status
    val weather: StateFlow<WeatherState> = weatherUpdater.state
    val updates: StateFlow<UpdateState> = appUpdater.state
    val history: StateFlow<HistoryState> = historySync.state
    val watchSettings: StateFlow<WatchSettings> = settingsSync.settings
    val measurement: StateFlow<MeasurementState> = liveMeasurement.state
    val notificationAppList: StateFlow<List<NotificationApp>> = notificationApps.apps
    val healthConnect: StateFlow<HealthConnectState> = healthConnectExport.state
    val phoneOptions: StateFlow<PhoneOptions> = phoneOptionsStore.options
    val battery: StateFlow<BatteryHistory> = batteryLogger.history

    private val _permissions = MutableStateFlow(PermissionState())
    val permissions: StateFlow<PermissionState> = _permissions.asStateFlow()

    private val _scan = MutableStateFlow(ScanState())
    val scan: StateFlow<ScanState> = _scan.asStateFlow()

    /** Call when the screen resumes: permissions may have changed in system settings. */
    fun onResume() {
        val context = getApplication<Application>()
        _permissions.value = PermissionState(
            allGranted = Permissions.hasAll(context),
            notificationAccess = Permissions.hasNotificationAccess(context),
            location = Permissions.hasLocation(context),
            installUpdates = Permissions.canInstallUpdates(context),
            rejectCalls = CallRejecter.canReject(context),
        )
        healthConnectExport.refresh()
        watchManager.refreshActivity()  // the watch only sends its steps when asked
        if (_permissions.value.allGranted && watchStatus.value.savedAddress != null) {
            WatchService.start(context)
        }
        if (_permissions.value.location) {
            weatherUpdater.onAppOpened()
        }
    }

    private val appearanceStore = (application as RetroWatchApplication).appearanceStore
    val appearance: StateFlow<Appearance> = appearanceStore.appearance

    fun setAppearance(appearance: Appearance) = appearanceStore.save(appearance)

    fun setPhoneOptions(options: PhoneOptions) = phoneOptionsStore.save(options)

    /** Writes all stored history to [uri] as CSV, then reports success through [onDone]. */
    fun exportHistory(uri: Uri, onDone: (Boolean) -> Unit) {
        val resolver = getApplication<Application>().contentResolver
        viewModelScope.launch {
            val written = withContext(Dispatchers.IO) {
                try {
                    val output = resolver.openOutputStream(uri) ?: return@withContext false
                    HistoryCsv.write(historyStore.slotsSince(LocalDateTime.MIN), output)
                    true
                } catch (e: IOException) {
                    Log.w("MainViewModel", "History export failed", e)
                    false
                }
            }
            onDone(written)
        }
    }

    fun sendWeatherNow() = weatherUpdater.sendNow()

    fun checkForUpdates() = appUpdater.checkNow()

    fun syncHistory() = historySync.syncNow()

    /** The watch settings being edited, until they're saved or undone; null when nothing differs. */
    var settingsDraft: WatchSettings? by mutableStateOf(null)
        private set

    init {
        // Settings can change by themselves: an alarm that rings once is off after it. What the
        // user hasn't touched follows.
        viewModelScope.launch {
            var before = watchSettings.value
            watchSettings.collect { saved ->
                settingsDraft?.let { draft ->
                    val alarms = draft.alarms.mapIndexed { i, alarm -> if (alarm == before.alarms[i]) saved.alarms[i] else alarm }
                    editSettings(draft.copy(alarms = alarms, alarmsSetAt = saved.alarmsSetAt))
                }
                before = saved
            }
        }
    }

    fun editSettings(edited: WatchSettings) {
        settingsDraft = edited.takeIf { it != watchSettings.value }
    }

    /** Saves the edited settings, except the face: that has a button of its own. */
    fun saveSettings() {
        val draft = settingsDraft ?: return
        settingsSync.save(draft.withFaceOf(watchSettings.value))
        editSettings(watchSettings.value.withFaceOf(draft))
    }

    fun undoSettings() {
        val draft = settingsDraft ?: return
        editSettings(watchSettings.value.withFaceOf(draft))
    }

    fun startMeasurement() = liveMeasurement.start()

    fun stopMeasurement() = liveMeasurement.stop()

    fun setAppForwarded(packageName: String, forwarded: Boolean) = notificationApps.setForwarded(packageName, forwarded)

    fun startScan() {
        scanJob?.cancel()
        _scan.value = ScanState(isScanning = true)

        scanJob = viewModelScope.launch {
            withTimeoutOrNull(SCAN_DURATION_MS) {
                scanner.scan()
                    .catch { error -> _scan.update { it.copy(error = error.message) } }
                    .collect { watch -> addFoundWatch(watch) }
            }
            _scan.update { it.copy(isScanning = false) }
        }
    }

    fun pair(watch: FoundWatch) {
        scanJob?.cancel()
        _scan.value = ScanState()
        watchManager.pair(watch.address)
        WatchService.start(getApplication())
    }

    fun forgetWatch() {
        watchManager.forgetWatch()
        WatchService.stop(getApplication())
    }

    fun syncTime() = watchManager.syncTime()

    fun findWatch(enabled: Boolean) = watchManager.findWatch(enabled)

    val googleFonts = (application as RetroWatchApplication).googleFonts

    private val _faceSend = MutableStateFlow(FaceSendState())

    /** A face being sent to the watch, or how the last one went. */
    val faceSend: StateFlow<FaceSendState> = _faceSend.asStateFlow()

    /**
     * Puts the face being edited on the watch, and saves it once it's there. The watch ignores
     * colours while a face the app sent is drawn, so the original goes back before its colours.
     */
    fun putFaceOnWatch() {
        if (_faceSend.value.sending) return
        val chosen = settingsDraft ?: watchSettings.value
        viewModelScope.launch {
            _faceSend.value = FaceSendState(sending = true)
            val problem = when {
                !chosen.originalFace -> sendFace(chosen.faceDesign)
                watchStatus.value.takesFaces -> watchManager.useBuiltInFace()
                else -> null  // it has no other face
            }
            if (problem == null) {
                settingsSync.save(watchSettings.value.withFaceOf(chosen))
                settingsDraft?.let { editSettings(it.copy(alarmsSetAt = watchSettings.value.alarmsSetAt)) }
            }
            _faceSend.value = FaceSendState(message = if (problem == null) "On the watch now." else "Not changed: $problem.")
        }
    }

    private suspend fun sendFace(design: FaceDesign): String? {
        val downloaded = try {
            design.googleFont?.let { googleFonts.forFace(it) }
        } catch (e: IOException) {
            return "couldn't download the font ${design.googleFont}"
        }
        val face = withContext(Dispatchers.Default) { FaceTemplates(AndroidGlyphs(downloaded)).build(design).bytes }
        return watchManager.sendFace(face) { percent -> _faceSend.update { it.copy(percent = percent) } }
    }

    fun restartWatch() = watchManager.restartWatch()

    fun clearWatchData() = watchManager.clearWatchData()

    fun setWatchCameraMode(open: Boolean) = watchManager.setCameraMode(open)

    /** The watch's camera keys: a press there takes a photo; a hold closes the camera. */
    val cameraKeys: Flow<WatchReply> =
        watchManager.replies.filter { it is WatchReply.CameraShutter || it is WatchReply.CameraMode }

    fun refresh() {
        watchManager.refresh()
        historySync.syncNow()
    }

    fun sendTestNotification() =
        watchManager.sendNotification(NotificationType.SMS, "RetroWatch: Hello from your phone!")

    private fun addFoundWatch(watch: FoundWatch) {
        _scan.update { state ->
            val others = state.foundWatches.filterNot { it.address == watch.address }
            state.copy(foundWatches = (others + watch).sortedByDescending { it.signalStrength })
        }
    }

    private companion object {
        const val SCAN_DURATION_MS = 15_000L
    }
}

/** A face on its way to the watch: [percent] sent while [sending]; afterwards [message] says how it went. */
data class FaceSendState(val sending: Boolean = false, val percent: Int = 0, val message: String? = null)
