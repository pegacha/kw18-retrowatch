package io.github.pegacha.retrowatch.update

import android.content.Context
import android.util.Log
import io.github.pegacha.retrowatch.BuildConfig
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

/** What the updates card shows. */
data class UpdateState(
    val installedBuild: Int = BuildConfig.VERSION_CODE,
    val lastChecked: LocalDateTime? = null,
    val message: String = "Not checked yet",
)

/**
 * Keeps the app up to date from the project's GitHub releases: checks when the app starts
 * and then every hour, and installs any newer build straight away.
 */
class AppUpdater(context: Context, watchManager: WatchManager) {

    private val scope = CoroutineScope(SupervisorJob() + Dispatchers.Default)
    private val checker = ReleaseChecker()
    private val installer = UpdateInstaller(context.applicationContext, watchManager)
    private val checkLock = Mutex()

    private val _state = MutableStateFlow(UpdateState())
    val state: StateFlow<UpdateState> = _state.asStateFlow()

    init {
        scope.launch {
            while (true) {
                checkAndInstall()
                delay(CHECK_INTERVAL_MS)
            }
        }
    }

    fun checkNow() {
        scope.launch { checkAndInstall() }
    }

    fun onInstallNeedsConfirmation() = setMessage("Update downloaded: tap the notification to install it")

    fun onInstallFailed(reason: String) = setMessage("Update failed: $reason")

    private suspend fun checkAndInstall() = checkLock.withLock {
        try {
            val release = checker.latestRelease()
            _state.update { it.copy(lastChecked = LocalDateTime.now()) }

            if (release == null || release.buildNumber <= BuildConfig.VERSION_CODE) {
                setMessage("Up to date")
                return@withLock
            }
            setMessage("Installing build ${release.buildNumber}…")
            installer.install(release)
        } catch (error: Exception) {
            Log.w(TAG, "Update check failed", error)
            setMessage("Check failed: ${error.message ?: error.javaClass.simpleName}")
        }
    }

    private fun setMessage(message: String) = _state.update { it.copy(message = message) }

    private companion object {
        const val TAG = "AppUpdater"
        const val CHECK_INTERVAL_MS = 60 * 60 * 1000L
    }
}
