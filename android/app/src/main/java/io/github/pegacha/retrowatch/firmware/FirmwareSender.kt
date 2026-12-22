package io.github.pegacha.retrowatch.firmware

import android.util.Log
import io.github.pegacha.retrowatch.protocol.FirmwareImage
import io.github.pegacha.retrowatch.protocol.InvalidImageException
import io.github.pegacha.retrowatch.protocol.TelinkOta
import io.github.pegacha.retrowatch.watch.WatchManager
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.update
import kotlinx.coroutines.launch

/** Progress of a firmware transfer, or how it ended. */
data class Transfer(val sent: Int, val total: Int, val finished: Boolean = false, val message: String? = null)

/**
 * Sends firmware images to the watch. App-wide, so a transfer carries on when the firmware
 * screen, or the whole app, is closed: the background service keeps the process alive.
 */
class FirmwareSender(private val watchManager: WatchManager) {

    private val scope = CoroutineScope(SupervisorJob() + Dispatchers.Default)

    private val _transfer = MutableStateFlow<Transfer?>(null)
    val transfer: StateFlow<Transfer?> = _transfer.asStateFlow()

    private val running: Boolean get() = _transfer.value?.finished == false

    /** Forgets how the last transfer ended. */
    fun clear() = _transfer.update { if (it?.finished == true) null else it }

    /** Sends [chosen]; the caller has checked that it may go. Does nothing while another goes out. */
    fun send(chosen: FirmwareImage) {
        if (!claim()) return
        scope.launch {
            val packets = try {
                TelinkOta.allPackets(withIdentity(chosen).bytes())
            } catch (e: InvalidImageException) {
                finish(e.message)
                return@launch
            }
            _transfer.value = Transfer(0, packets.size, message = SETTLING)
            val startedAt = System.currentTimeMillis()
            var started = false
            val stopped = watchManager.sendFirmwareUpdate(
                packets,
                onPreparing = { erased, count ->
                    _transfer.value = Transfer(0, packets.size, message = "Making room on the watch: $erased of $count sectors erased.")
                },
                onProgress = { sent ->
                    started = true
                    _transfer.value = Transfer(sent, packets.size)
                },
            )
            val seconds = (System.currentTimeMillis() - startedAt) / 1000
            Log.i(TAG, "Transfer of ${packets.size} packets: ${stopped ?: "complete"}")
            finish(
                when {
                    stopped == null ->
                        "All sent in $seconds s. The watch checks the image and restarts: into the new firmware if it checked out, " +
                            "into the old one if not. The app reconnects by itself."
                    started ->
                        "Stopped after $seconds s: $stopped. The watch keeps the firmware it had. If it stays on its update " +
                            "screen, reconnect and use End a stuck update."
                    else -> "Nothing was sent: $stopped."
                },
            )
        }
    }

    /** Gets the watch out of an update that stopped part-way; see [WatchManager.cancelWatchUpdate]. */
    fun cancelWatchUpdate() {
        if (!claim()) return
        scope.launch {
            _transfer.value = Transfer(0, 0, message = SETTLING)
            val stopped = watchManager.cancelWatchUpdate()
            Log.i(TAG, "Cancel update: ${stopped ?: "sent"}")
            finish(
                if (stopped == null) {
                    "Sent the end of the update. The watch should restart within a few seconds with the firmware it had."
                } else {
                    "Couldn't end the update: $stopped."
                },
            )
        }
    }

    /** Our images keep the watch's address, so the app finds the watch again by itself. */
    private fun withIdentity(image: FirmwareImage): FirmwareImage {
        val address = watchManager.status.value.savedAddress
        val deviceInfo = watchManager.deviceInfoPacket
        return if (image.isOurs && address != null && deviceInfo != null) image.withIdentity(address, deviceInfo) else image
    }

    @Synchronized
    private fun claim(): Boolean {
        if (running) return false
        _transfer.value = Transfer(0, 0)
        return true
    }

    private fun finish(message: String?) =
        _transfer.update { (it ?: Transfer(0, 0)).copy(finished = true, message = message) }

    private companion object {
        const val TAG = "FirmwareSender"
        const val SETTLING =
            "Waiting for the link to settle on the watch's own slow setting (up to 30 s). Keep the phone near the watch."
    }
}
