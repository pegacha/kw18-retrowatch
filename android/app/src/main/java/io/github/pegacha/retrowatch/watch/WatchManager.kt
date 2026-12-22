package io.github.pegacha.retrowatch.watch

import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import android.content.IntentFilter
import android.os.PowerManager
import android.os.SystemClock
import android.util.Log
import androidx.core.content.ContextCompat
import io.github.pegacha.retrowatch.ble.ConnectionState
import io.github.pegacha.retrowatch.ble.LinkSettings
import io.github.pegacha.retrowatch.ble.WatchConnection
import io.github.pegacha.retrowatch.data.WatchPreferences
import io.github.pegacha.retrowatch.protocol.DumperCommands
import io.github.pegacha.retrowatch.protocol.DumperReply
import io.github.pegacha.retrowatch.protocol.FaceTransfer
import io.github.pegacha.retrowatch.protocol.FlashBanks
import io.github.pegacha.retrowatch.protocol.NotificationType
import io.github.pegacha.retrowatch.protocol.Opcode
import io.github.pegacha.retrowatch.protocol.ReplyParser
import io.github.pegacha.retrowatch.protocol.RestoreState
import io.github.pegacha.retrowatch.protocol.TelinkOta
import io.github.pegacha.retrowatch.protocol.RestoreError
import io.github.pegacha.retrowatch.protocol.UpdateGate
import io.github.pegacha.retrowatch.protocol.WatchCommands
import io.github.pegacha.retrowatch.protocol.WatchFirmware
import io.github.pegacha.retrowatch.protocol.WatchReply
import io.github.pegacha.retrowatch.protocol.WeatherReport
import java.time.Instant
import java.time.LocalDateTime
import java.time.ZoneId
import java.time.ZoneOffset
import java.time.ZonedDateTime
import java.util.concurrent.atomic.AtomicInteger
import java.util.zip.CRC32
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.CoroutineStart
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.async
import kotlinx.coroutines.coroutineScope
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.MutableSharedFlow
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.SharedFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asSharedFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.distinctUntilChanged
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.flow.map
import kotlinx.coroutines.flow.update
import kotlinx.coroutines.launch
import kotlinx.coroutines.sync.Mutex
import kotlinx.coroutines.sync.withLock
import kotlinx.coroutines.withTimeoutOrNull

/** Everything the UI shows about the watch. */
data class WatchStatus(
    val savedAddress: String? = null,
    val connection: ConnectionState = ConnectionState.DISCONNECTED,
    val deviceInfo: WatchReply.DeviceInfo? = null,
    val batteryPercent: Int? = null,
    /** Only the watch's own battery reports say this, so it's unknown until one arrives. */
    val charging: Boolean = false,
    val activity: WatchReply.ActivitySummary? = null,
    val lastTimeSync: LocalDateTime? = null,
    /** True while a firmware image is going to the watch; everything else waits. */
    val updating: Boolean = false,
    /** The version the watch last said it runs, also while it isn't connected. */
    val lastFirmwareVersion: Int? = null,
    /** Whether the watch draws a face the app sent; null until it says. */
    val customFace: Boolean? = null,
) {
    /** The firmware the connected watch runs, once it has said; null while not connected. */
    val firmware: WatchFirmware?
        get() = if (connection == ConnectionState.READY) deviceInfo?.firmware else null

    /** The dumper or RetroWatch: both answer the dumper's maintenance commands. */
    val runningOurFirmware: Boolean get() = firmware?.isOurs == true

    val runningRetroWatch: Boolean get() = firmware == WatchFirmware.RETROWATCH

    /** Whether to offer what only RetroWatch has: it's what the watch runs, or last ran. */
    val hasRetroWatch: Boolean
        get() = lastFirmwareVersion?.let { WatchFirmware.fromVersion(it) } == WatchFirmware.RETROWATCH

    /** Whether the watch takes faces from the app. */
    val takesFaces: Boolean get() = hasRetroWatch && (lastFirmwareVersion ?: 0) >= FaceTransfer.FIRST_VERSION

    /** Connected, and not taken up by an update. */
    val ready: Boolean get() = connection == ConnectionState.READY && !updating
}

/**
 * App-wide owner of the watch connection. The UI, the background service and the
 * notification forwarder all talk to the watch through this class.
 */
class WatchManager(
    context: Context,
    private val preferences: WatchPreferences,
) {
    private val scope = CoroutineScope(SupervisorJob() + Dispatchers.Default)
    private val connection = WatchConnection(context.applicationContext, scope)

    private val _status = MutableStateFlow(
        WatchStatus(savedAddress = preferences.savedWatchAddress, lastFirmwareVersion = preferences.lastFirmwareVersion),
    )
    val status: StateFlow<WatchStatus> = _status.asStateFlow()

    private val _replies = MutableSharedFlow<WatchReply>(extraBufferCapacity = 256)

    /** Every decoded packet from the watch, for the classes that react to them (history, phone events). */
    val replies: SharedFlow<WatchReply> = _replies.asSharedFlow()

    val isConnected: Boolean get() = connection.state.value == ConnectionState.READY

    /** The watch's last reply to `0C`, as it sent it: the dumper copies it. */
    @Volatile
    var deviceInfoPacket: ByteArray? = null
        private set

    private val _sessions = MutableStateFlow(0)

    /**
     * Goes up each time the watch becomes [WatchStatus.ready]: connected, or done with an update
     * that kept everything else waiting. What has to be sent on every connection follows this.
     */
    val sessions: StateFlow<Int> = _sessions.asStateFlow()

    /**
     * Held by whatever needs the watch to itself: an update, a face, a flash read, or the app
     * about to replace itself with a newer build.
     */
    private val transferLock = Mutex()

    /** Keeps the phone's processor on during a transfer, also with the screen off. */
    private val wakeLock = context.getSystemService(PowerManager::class.java)
        .newWakeLock(PowerManager.PARTIAL_WAKE_LOCK, "RetroWatch:transfer")
        .apply { setReferenceCounted(false) }

    /** The offset from UTC the watch's clock was last set with. */
    @Volatile
    private var clockOffset: ZoneOffset? = null

    private val clockChanges = object : BroadcastReceiver() {
        override fun onReceive(context: Context, intent: Intent) = syncTime()
    }

    init {
        ContextCompat.registerReceiver(
            context.applicationContext,
            clockChanges,
            IntentFilter().apply {
                addAction(Intent.ACTION_TIME_CHANGED)
                addAction(Intent.ACTION_TIMEZONE_CHANGED)
            },
            ContextCompat.RECEIVER_NOT_EXPORTED,
        )
        scope.launch {
            // Android says nothing when summer time starts or ends. Every few hours it's set
            // anyway: the watch's clock drifts.
            var checks = 0
            while (true) {
                delay(CLOCK_CHECK_MS)
                val offset = ZoneId.systemDefault().rules.getOffset(Instant.now())
                if (offset != clockOffset || ++checks % CLOCK_CHECKS_PER_SYNC == 0) syncTime()
            }
        }
        scope.launch {
            status.map { it.ready }.distinctUntilChanged().collect { ready ->
                if (ready) _sessions.update { it + 1 }
            }
        }
        scope.launch {
            sessions.collect { if (it > 0) onWatchReady() }
        }
        scope.launch {
            connection.state.collect { state ->
                if (state != ConnectionState.READY) deviceInfoPacket = null
                _status.update {
                    // The battery level and device info are read afresh on every connection: an old
                    // one would look current, and the firmware may have changed in between.
                    if (state == ConnectionState.READY) {
                        it.copy(connection = state)
                    } else {
                        it.copy(connection = state, batteryPercent = null, deviceInfo = null, customFace = null)
                    }
                }
            }
        }
        scope.launch {
            connection.incomingPackets.collect { packet ->
                if (packet.isNotEmpty() && packet[0].toInt() == Opcode.DEVICE_INFO.code) deviceInfoPacket = packet
                handleReply(ReplyParser.parse(packet))
            }
        }
    }

    /** Pairs the app with a watch and remembers it for next time. */
    fun pair(address: String) {
        preferences.savedWatchAddress = address
        _status.update { WatchStatus(savedAddress = address) }
        connection.connect(address)
    }

    /** Connects to the remembered watch, if there is one. */
    fun connectToSavedWatch() {
        val address = preferences.savedWatchAddress ?: return
        if (connection.state.value == ConnectionState.DISCONNECTED) {
            connection.connect(address)
        }
    }

    /** Reads the watch's current figures, or if it isn't connected, tries to connect right away. */
    fun refresh() {
        if (isConnected) {
            refreshActivity()
            refreshBattery()
        } else {
            preferences.savedWatchAddress?.let(connection::connectNow)
        }
    }

    fun forgetWatch() {
        connection.disconnect()
        preferences.savedWatchAddress = null
        preferences.lastFirmwareVersion = null
        _status.value = WatchStatus()
    }

    fun disconnect() = connection.disconnect()

    fun syncTime() = send(listOf(timePacket()))

    private fun timePacket(): ByteArray {
        val now = ZonedDateTime.now()
        clockOffset = now.offset
        return WatchCommands.timeSync(now)
    }

    fun findWatch(enabled: Boolean) = send(listOf(WatchCommands.findWatch(enabled)))

    /** Opens or closes the watch's camera screen; its button then asks for photos. */
    fun setCameraMode(open: Boolean) = send(listOf(WatchCommands.cameraMode(open)))

    fun restartWatch() = send(listOf(WatchCommands.restart()))

    /** Wipes the watch's settings, messages and history; it restarts, and the app sets it up again. */
    fun clearWatchData() = send(listOf(WatchCommands.clearData()))

    fun refreshActivity() = send(listOf(WatchCommands.requestCurrentActivity()))

    fun refreshBattery() {
        if (_status.value.updating) return // nothing else goes to the watch during an update
        scope.launch {
            val level = connection.readBatteryLevel()
            if (level != null) _status.update { it.copy(batteryPercent = level) }
        }
    }

    fun sendNotification(type: NotificationType, text: String) =
        send(WatchCommands.notification(type, text))

    fun sendWeather(report: WeatherReport) = send(WatchCommands.weather(report))

    /** For protocol experiments (the debug build's RawCommandReceiver). */
    fun sendRaw(packets: List<ByteArray>) = send(packets)

    /** Sends packets and waits until they are written. Returns false if not connected. */
    suspend fun sendAndWait(packets: List<ByteArray>): Boolean =
        isConnected && !_status.value.updating && connection.write(packets)

    /**
     * Sends one command to our dumper firmware. Refused unless the watch is running it: the stock
     * firmware has never been tried with these opcodes.
     */
    suspend fun sendDumperCommand(packet: ByteArray): Boolean =
        _status.value.runningOurFirmware && !_status.value.updating && connection.write(listOf(packet))

    /**
     * Sends a face file (see FaceTransfer) and has the watch draw it. Needs RetroWatch 31 or later.
     * The watch first erases the flash slot it goes into, then takes the bytes, paced as for an
     * update; if it refuses some, the transfer goes back to where it is. [onProgress] gets the
     * percentage sent. Returns null once the face is drawn, or why not.
     */
    suspend fun sendFace(face: ByteArray, onProgress: (Int) -> Unit): String? = alone { transferFace(face, onProgress) }

    private suspend fun transferFace(face: ByteArray, onProgress: (Int) -> Unit): String? {
        val info = _status.value.deviceInfo
        if (!isConnected || info == null) return "the watch isn't connected"
        if (info.firmware != WatchFirmware.RETROWATCH || info.firmwareVersion < FaceTransfer.FIRST_VERSION) {
            return "the watch needs RetroWatch ${FaceTransfer.FIRST_VERSION} or later"
        }
        // The slot is erased a sector every 150 ms; ask until it's done.
        val erasingUntil = SystemClock.elapsedRealtime() + FACE_ERASE_TIMEOUT_MS
        while (true) {
            val progress = awaitReply(FaceTransfer.begin(face.size)) { it is WatchReply.FaceProgress } as WatchReply.FaceProgress?
                ?: return "the watch didn't answer"
            if (progress.error != 0) return FaceTransfer.describe(progress.error)
            if (progress.needed > 0 && progress.erased >= progress.needed) break
            if (SystemClock.elapsedRealtime() > erasingUntil) return "the watch didn't get its flash ready"
            delay(FACE_ERASE_POLL_MS)
        }

        // Where the watch wants the bytes from after refusing some; -1 while it takes them.
        val refusedAt = AtomicInteger(-1)
        val refusals = scope.launch {
            replies.collect { if (it is WatchReply.FaceDataRefused) refusedAt.set(it.next) }
        }
        try {
            var offset = 0
            var goingBack = 0
            while (true) {
                while (offset < face.size) {
                    val back = refusedAt.getAndSet(-1)
                    if (back >= 0) {
                        if (++goingBack > MAX_FACE_RESENDS) return "the watch kept refusing the face's bytes"
                        offset = back
                    }
                    if (!connection.write(listOf(FaceTransfer.data(face, offset)))) return "the link dropped"
                    offset += FaceTransfer.CHUNK
                    onProgress(minOf(offset, face.size) * 100 / face.size)
                    delay(OUR_PACKET_PAUSE_MS)
                }
                // A refusal of the last bytes may still be on its way.
                delay(FACE_LAST_REFUSAL_MS)
                val back = refusedAt.getAndSet(-1)
                if (back < 0) break
                if (++goingBack > MAX_FACE_RESENDS) return "the watch kept refusing the face's bytes"
                offset = back
            }
        } finally {
            refusals.cancel()
        }
        val result = awaitReply(FaceTransfer.finish()) { it is WatchReply.FaceResult } as WatchReply.FaceResult?
            ?: return "the watch didn't answer"
        return if (result.code == 0) null else FaceTransfer.describe(result.code)
    }

    /** Back to the watch's built-in face. Returns null once it's drawn, or why not. */
    suspend fun useBuiltInFace(): String? = alone {
        val reply = awaitReply(FaceTransfer.useBuiltIn()) { it is WatchReply.BuiltInFaceResult } as WatchReply.BuiltInFaceResult?
        when {
            reply == null -> "the watch didn't answer"
            reply.error != 0 -> FaceTransfer.describe(reply.error)
            else -> null
        }
    }

    /** Runs a transfer with the watch to itself, or says that something else has it. */
    private suspend fun alone(transfer: suspend () -> String?): String? {
        if (!transferLock.tryLock()) return BUSY
        try {
            wakeLock.acquire(MAX_TRANSFER_MS)
            return transfer()
        } finally {
            if (wakeLock.isHeld) wakeLock.release()
            transferLock.unlock()
        }
    }

    /** Runs a long [read] with the watch to itself, on a fast link. Null if something else has it. */
    suspend fun <T : Any> readFast(read: suspend () -> T): T? {
        var result: T? = null
        alone {
            connection.requestFastConnection()
            try {
                result = read()
            } finally {
                connection.relaxConnection()
            }
            null
        }
        return result
    }

    /** Waits until no transfer runs, and lets none start while [block] does. */
    suspend fun whenIdle(block: suspend () -> Unit) = transferLock.withLock { block() }

    /** Sends [packet] and waits for the first reply that [matches], or null after a while. */
    private suspend fun awaitReply(
        packet: ByteArray,
        timeoutMs: Long = STATUS_TIMEOUT_MS,
        matches: (WatchReply) -> Boolean,
    ): WatchReply? = coroutineScope {
        val answer = async(start = CoroutineStart.UNDISPATCHED) { replies.first(matches) }
        if (!connection.write(listOf(packet))) {
            answer.cancel()
            return@coroutineScope null
        }
        withTimeoutOrNull(timeoutMs) { answer.await() }.also { if (it == null) answer.cancel() }
    }

    /**
     * Sends a whole firmware update (see TelinkOta). Everything else the app would send waits
     * until it's over, and the update itself waits for [waitForSettledLink] first. Once every
     * packet is out the watch restarts, possibly into new firmware, so the next connection reads
     * its services afresh. Returns null when every packet went out, or why it stopped.
     *
     * When the link stalls or drops part-way, it reconnects and carries on (see
     * [TelinkOta.resumeIndex]), up to [MAX_RESUMES] times and while the watch's time limit for
     * the update has room left.
     *
     * RetroWatch first frees and erases the bank the update goes into; [onPreparing] gets the
     * sectors erased so far and how many there are.
     */
    suspend fun sendFirmwareUpdate(
        packets: List<ByteArray>,
        onPreparing: (Int, Int) -> Unit,
        onProgress: (Int) -> Unit,
    ): String? = alone { transferFirmware(packets, onPreparing, onProgress) }

    private suspend fun transferFirmware(
        packets: List<ByteArray>,
        onPreparing: (Int, Int) -> Unit,
        onProgress: (Int) -> Unit,
    ): String? {
        val info = _status.value.deviceInfo
        if (!isConnected || info == null) return "not connected"
        val toStock = info.firmware == WatchFirmware.STOCK
        val windowMs = if (toStock) STOCK_UPDATE_WINDOW_MS else OUR_UPDATE_WINDOW_MS
        // The stock firmware gets the vendor app's pace. Ours runs a 60 ms link and has room
        // for 8 incoming packets: unpaced, Android packs about 5 into each connection event,
        // and RetroWatch stopped answering about 40 packets in (2026-12-17).
        val pauseMs = if (toStock) WatchConnection.PACKET_PAUSE_MS else OUR_PACKET_PAUSE_MS
        _status.update { it.copy(updating = true) }
        try {
            // After an earlier transfer the interval is one this app asked for, and stays it.
            waitForSettledLink { isSlowSetting(it) || (!toStock && connection.intervalRequested) }?.let { return it }
            var prepared = false
            if (!toStock) {
                // Without the watch's status there's no telling where the update would land.
                val status = readWatchStatus() ?: return NO_STATUS_REFUSED
                if (preparesItsBank(info, status)) {
                    prepareForUpdate(onPreparing)?.let { return it }
                    prepared = true
                } else if (inRescueModeWithUnknownBanks(status)) {
                    if (!rescueBankBlank(status)) {
                        logBankHeaders()
                        return RESCUE_MODE_REFUSED
                    }
                    connection.log.add("Update: rescue mode, and the bank it lands in is blank: sending")
                }
                speedUpLink()
            }
            // The vendor app's closing 02 FF follows the end packet, which has already restarted
            // the watch; it's sent like the vendor app sends it, and its fate doesn't matter.
            val finish = packets.lastOrNull()?.takeIf { it.contentEquals(TelinkOta.FINISH) }
            val body = if (finish != null) packets.dropLast(1) else packets
            val startedAt = SystemClock.elapsedRealtime()
            var confirmed = 0
            var furthest = 0
            var from = 0
            var resumes = 0
            while (true) {
                val stopped = connection.writeUpdate(body, from, pauseMs) { sent ->
                    confirmed = sent
                    onProgress(sent)
                }
                if (stopped == null) break
                if (confirmed == 0 || resumes == MAX_RESUMES) return stopped
                // A try that got no further than the last one would only repeat it.
                if (confirmed <= furthest) return "$stopped again, no further than before"
                furthest = confirmed
                val timeLeftMs = windowMs - (SystemClock.elapsedRealtime() - startedAt)
                if (timeLeftMs < MIN_TIME_TO_RESUME_MS) return "$stopped, too late in the watch's time limit to carry on"
                resumes++
                connection.log.add("Update: $stopped; reconnecting to carry on (try $resumes of $MAX_RESUMES)")
                reconnectForResume(timeLeftMs, toStock, prepared)?.let { return "$stopped; $it" }
                from = TelinkOta.resumeIndex(confirmed)
            }
            connection.refreshServicesOnNextConnection()
            if (finish == null) return null
            connection.writeUpdate(listOf(finish)) {}
            onProgress(packets.size)
            return null
        } finally {
            connection.relaxConnection()
            _status.update { it.copy(updating = false) }
        }
    }

    /** Whether this RetroWatch erases the bank an update goes into when asked: kept, or from 33 on also in a rescue. */
    private fun preparesItsBank(info: WatchReply.DeviceInfo, status: DumperReply.Status): Boolean =
        info.firmware == WatchFirmware.RETROWATCH &&
            (status.kept || (status.updateAllowed && info.firmwareVersion >= FIRST_WITH_PREPARED_RESCUE))

    /**
     * Has RetroWatch free and erase its other bank, and waits until it takes the update.
     * Returns null when it's ready, or why not.
     */
    private suspend fun prepareForUpdate(onPreparing: (Int, Int) -> Unit): String? {
        val until = SystemClock.elapsedRealtime() + PREPARE_TIMEOUT_MS
        while (SystemClock.elapsedRealtime() < until) {
            val reply = awaitReply(DumperCommands.prepareUpdate(), PREPARE_REPLY_TIMEOUT_MS) {
                it is DumperReply.UpdatePreparation || (it is DumperReply.Refused && it.opcode == DumperCommands.UPDATE)
            }
            when {
                reply is DumperReply.Refused -> return "RetroWatch refused the update (${reply.code})"
                reply is DumperReply.UpdatePreparation && reply.error != RestoreError.OK ->
                    return "RetroWatch can't take an update: ${reply.error.label}"
                reply is DumperReply.UpdatePreparation && reply.gate == UpdateGate.FAILED ->
                    return "RetroWatch couldn't erase its other bank; it keeps running as it was"
                reply is DumperReply.UpdatePreparation && reply.ready -> {
                    connection.log.add("Update: the watch's other bank is erased")
                    return null
                }
                reply is DumperReply.UpdatePreparation -> onPreparing(reply.sectorsErased, reply.sectorCount)
                !isConnected -> return "the link dropped while the watch made room"
                else -> Unit  // busy erasing, or a slow link: ask again
            }
            delay(PREPARE_POLL_MS)
        }
        return "RetroWatch didn't get ready for the update in time"
    }

    /**
     * Gets a fresh link to a watch in the middle of an update, waits until it runs at a setting
     * the watch asked for, and checks the watch is still in the update: a restart loses it, and
     * then carrying on is pointless. Returns null when ready, or why not.
     */
    private suspend fun reconnectForResume(timeLeftMs: Long, toStock: Boolean, prepared: Boolean): String? {
        connection.restartLink()
        val waitMs = minOf(RECONNECT_TIMEOUT_MS, timeLeftMs - MIN_TIME_TO_RESUME_MS / 2)
        val ready = withTimeoutOrNull(waitMs) {
            connection.state.first { it == ConnectionState.READY }
        }
        if (ready == null) return "the watch didn't come back in time"
        if (toStock) {
            // The stock firmware asks for its update setting while an update is under way, and
            // for its slow one once it has restarted.
            waitForSettledLink(quietMs = STUCK_QUIET_PAUSE_MS) { isSlowSetting(it) || isUpdateSetting(it) }
                ?.let { return it }
            val settings = connection.linkSettings.value
            if (settings == null || !isUpdateSetting(settings)) return RESTARTED
        } else {
            waitForSettledLink(quietMs = STUCK_QUIET_PAUSE_MS, accept = ::isWatchSetting)?.let { return it }
            if (!updateGateStillOpen(prepared)) return RESTARTED
            speedUpLink()
        }
        return null
    }

    /**
     * Our firmware only: asks Android for its fastest link before sending an update. On its own
     * 60 ms link RetroWatch stopped taking update packets about 40 in, every try (2026-12-17),
     * while the stock firmware, at 15-22.5 ms, never did. The stock firmware keeps the vendor
     * app's way: no request.
     */
    private suspend fun speedUpLink() {
        connection.requestFastConnection()
        val fast = withTimeoutOrNull(FAST_LINK_WAIT_MS) {
            connection.linkSettings.first { it != null && it.intervalMs < SETTLED_INTERVAL_MS }
        }
        if (fast != null) {
            connection.log.add("Update: link at %.2f ms for the transfer".format(fast.intervalMs))
        } else {
            connection.log.add("Update: the link stayed at its slow setting")
        }
    }

    /**
     * Whether our firmware still takes the update: its gate is open until it restarts. Asks
     * its status directly, since [sendDumperCommand] refuses while an update runs.
     */
    private suspend fun updateGateStillOpen(prepared: Boolean): Boolean {
        val status = readWatchStatus()
        val takesIt = status != null && status.updateAllowed && (prepared || !inRescueModeWithUnknownBanks(status))
        connection.log.add("Update: the watch ${if (takesIt) "still takes the update" else "no longer takes the update"}")
        return takesIt
    }

    /** See [RESCUE_MODE_REFUSED]. */
    private fun inRescueModeWithUnknownBanks(status: DumperReply.Status): Boolean =
        status.state == RestoreState.FAILED && !status.banksKnown

    /**
     * Whether the bank a rescue-mode update lands in is blank all the way, sector by sector. With
     * its banks unknown our firmware leaves the SDK its own default: the other bank, written with
     * no erase first. Into a blank bank that works, and a failed try erases only what it wrote;
     * over anything else the first packet fails (see [RESCUE_MODE_REFUSED]).
     */
    private suspend fun rescueBankBlank(status: DumperReply.Status): Boolean {
        val target = if (status.ownBank == 0) FlashBanks.SECOND_BANK else 0
        for (address in target until target + FlashBanks.UPDATE_ROOM step FlashBanks.SECTOR_SIZE) {
            val crc = readFlashCrc(address, FlashBanks.SECTOR_SIZE)
            if (crc != ERASED_SECTOR_CRC) {
                connection.log.add("Update: sector 0x%05X isn't blank (CRC %s)".format(address, crc?.let { "%08X".format(it) }))
                return false
            }
        }
        return true
    }

    /** The watch's CRC-32 of [length] bytes of flash, or null when no answer came. */
    private suspend fun readFlashCrc(address: Int, length: Int): Int? = coroutineScope {
        val answer = async(start = CoroutineStart.UNDISPATCHED) {
            replies.first { it is DumperReply.FlashCrc && it.address == address } as DumperReply.FlashCrc
        }
        if (!connection.write(listOf(DumperCommands.flashCrc(address, length)))) {
            answer.cancel()
            return@coroutineScope null
        }
        val reply = withTimeoutOrNull(STATUS_TIMEOUT_MS) { answer.await() }
        answer.cancel()
        reply?.crc
    }

    /**
     * Logs the first 32 bytes of every 64 KB bank, and which of them our firmware's start-up
     * check would take for the previous image (common/restore.c, looks_like_zeroed_image).
     */
    private suspend fun logBankHeaders() {
        for (bank in 0 until FlashBanks.FLASH_SIZE step FlashBanks.BANK_STEP) {
            val header = readFlashBlocks(bank, BANK_HEADER_BLOCKS)
            if (header == null) {
                connection.log.add("Bank 0x%05X: no answer".format(bank))
                continue
            }
            val hex = header.joinToString("") { "%02x".format(it) }
            val counts = FlashBanks.looksLikePreviousImage(bank, header)
            val countedUpTo14 = FlashBanks.looksLikePreviousImage(bank, header, sizeWrapsAround = true)
            val verdict = when {
                bank == 0 -> "this firmware"
                counts -> "counts as a previous image"
                countedUpTo14 -> "counts as a previous image for RetroWatch 14 and older only"
                else -> "not an image"
            }
            connection.log.add("Bank 0x%05X: %s (%s)".format(bank, hex, verdict))
        }
    }

    /** Reads [blocks] × 16 bytes of the watch's flash, or returns null if some never come. */
    private suspend fun readFlashBlocks(address: Int, blocks: Int): ByteArray? = coroutineScope {
        val data = ByteArray(blocks * DumperCommands.READ_BLOCK)
        val received = BooleanArray(blocks)
        val collector = launch(start = CoroutineStart.UNDISPATCHED) {
            replies.first { reply ->
                val piece = reply as? DumperReply.FlashData
                val block = piece?.let { (it.address - address) / DumperCommands.READ_BLOCK } ?: -1
                if (piece != null && block in 0 until blocks) {
                    piece.data.copyInto(data, block * DumperCommands.READ_BLOCK)
                    received[block] = true
                }
                received.all { it }
            }
        }
        if (!connection.write(listOf(DumperCommands.readFlash(address, blocks)))) {
            collector.cancel()
            return@coroutineScope null
        }
        val finished = withTimeoutOrNull(STATUS_TIMEOUT_MS) { collector.join() } != null
        collector.cancel()
        if (finished) data else null
    }

    /**
     * Asks our firmware for its status and logs it whole: whether it runs kept or came up in its
     * rescue mode after a restart, and its start-up check's error, tell a stalled send's causes
     * apart. Returns null when no answer came.
     */
    private suspend fun readWatchStatus(): DumperReply.Status? = coroutineScope {
        val answer = async(start = CoroutineStart.UNDISPATCHED) {
            replies.first { it is DumperReply.Status } as DumperReply.Status
        }
        if (!connection.write(listOf(DumperCommands.status()))) {
            answer.cancel()
            return@coroutineScope null
        }
        val status = withTimeoutOrNull(STATUS_TIMEOUT_MS) { answer.await() }
        if (status == null) {
            answer.cancel()
            connection.log.add("Update: no status from the watch")
        } else {
            connection.log.add(
                "Update: watch status: %s; error: %s; own bank 0x%05X; other bank 0x%05X (%s); updates %s".format(
                    status.state.label, status.error.label, status.ownBank, status.stockBank,
                    if (status.banksKnown) "known" else "unknown",
                    if (status.updateAllowed) "open" else "closed",
                ),
            )
        }
        status
    }

    /**
     * Ends an update the watch started but never finished, so it restarts. The stock firmware
     * keeps showing its update screen after a transfer stops; this gets it out. The end packet
     * restarts the watch whatever it says, and the new firmware is only switched on when every
     * packet of the image arrived, so the watch comes back with the firmware it had.
     * Returns null when the packet went out, or why it didn't.
     */
    suspend fun cancelWatchUpdate(): String? = alone { endWatchUpdate() }

    private suspend fun endWatchUpdate(): String? {
        if (!isConnected) return "not connected"
        _status.update { it.copy(updating = true) }
        try {
            // A watch stuck on its update screen never asks for its slow setting: it asks for
            // its update setting instead, so either will do here.
            waitForSettledLink(quietMs = STUCK_QUIET_PAUSE_MS) { isSlowSetting(it) || isUpdateSetting(it) }
                ?.let { return it }
            return connection.writeUpdate(listOf(TelinkOta.endPacket(0))) {}
        } finally {
            _status.update { it.copy(updating = false) }
        }
    }

    /**
     * Waits until the link runs at a setting the watch asked for itself ([accept]; by default its
     * slow setting), then for a quiet moment. The KW18 drops links it can't keep up with: most
     * die while Android runs them at 7.5 ms to read the services, and links that reach the
     * watch's 62.5 ms request stay up. Call with [WatchStatus.updating] set, so nothing else is
     * sent meanwhile. Returns null when settled, or why not.
     */
    private suspend fun waitForSettledLink(
        quietMs: Long = QUIET_PAUSE_MS,
        accept: (LinkSettings) -> Boolean = ::isSlowSetting,
    ): String? {
        connection.log.add("Update: waiting for the watch's own link setting")
        val settled = withTimeoutOrNull(SETTLE_TIMEOUT_MS) {
            connection.linkSettings.first { it != null && accept(it) }
        }
        if (settled == null) {
            val last = connection.linkSettings.value
            return if (last == null) {
                "Android never reported the link's settings; reconnect and try again"
            } else {
                "the link stayed at %.2f ms instead of the watch's slower setting; reconnect and try again".format(last.intervalMs)
            }
        }
        delay(quietMs)
        val now = connection.linkSettings.value
        if (!isConnected || now == null || !accept(now)) {
            return "the link changed while waiting for it to settle; try again"
        }
        connection.log.add("Update: link settled at %.2f ms, latency %d".format(settled.intervalMs, settled.latency))
        return null
    }

    /** The watch's own request in normal use: 62.5 ms, latency 20. */
    private fun isSlowSetting(settings: LinkSettings) = settings.intervalMs >= SETTLED_INTERVAL_MS

    /**
     * Any setting the watch asked for, not one Android picked: Android's own (7.5 ms while it
     * reads the services, then 30 ms) come with a 5 s timeout, the watch's with 1, 2 or 6 s.
     */
    private fun isWatchSetting(settings: LinkSettings) = settings.timeoutMs != ANDROID_TIMEOUT_MS

    /** The watch's request while it shows its update screen: 15 ms, latency 0, 1 s timeout. */
    private fun isUpdateSetting(settings: LinkSettings) =
        settings.latency == 0 && settings.timeoutMs == UPDATE_SETTING_TIMEOUT_MS

    private fun send(packets: List<ByteArray>) {
        if (connection.state.value != ConnectionState.READY || _status.value.updating) {
            Log.d(TAG, "Not connected or updating; dropping ${packets.size} packet(s)")
            return
        }
        scope.launch { connection.write(packets) }
    }

    /** Bluetooth events, newest last, for reading on the phone. */
    val linkLog: StateFlow<List<String>> get() = connection.log.lines

    /** Runs once a [sessions]: sets the clock, then reads what the watch reports. */
    private suspend fun onWatchReady() {
        if (!_status.value.ready) return
        connection.write(listOf(timePacket()))
        // The watch sometimes drops a reply when commands arrive back to back.
        delay(COMMAND_SPACING_MS)
        connection.write(listOf(WatchCommands.requestDeviceInfo()))
        delay(COMMAND_SPACING_MS)
        connection.write(listOf(WatchCommands.requestCurrentActivity()))
        refreshBattery()
        if (_status.value.runningRetroWatch && _status.value.takesFaces) {
            delay(COMMAND_SPACING_MS)
            connection.write(listOf(FaceTransfer.info()))
        }
    }

    private fun handleReply(reply: WatchReply) {
        Log.d(TAG, "Reply: ${reply.javaClass.simpleName}")
        when (reply) {
            is WatchReply.TimeEcho -> _status.update { it.copy(lastTimeSync = reply.watchTime) }
            is WatchReply.DeviceInfo -> onDeviceInfo(reply)
            is WatchReply.FaceInUse -> _status.update { it.copy(customFace = reply.custom) }
            is WatchReply.FaceResult -> if (reply.code == 0) _status.update { it.copy(customFace = true) }
            is WatchReply.BuiltInFaceResult -> if (reply.error == 0) _status.update { it.copy(customFace = false) }
            is WatchReply.ActivitySummary -> _status.update { it.copy(activity = reply) }
            is WatchReply.BatteryLevel -> _status.update { it.copy(batteryPercent = reply.percent, charging = reply.charging) }
            else -> Unit // handled by the classes listening to [replies]
        }
        _replies.tryEmit(reply)
    }

    private fun onDeviceInfo(info: WatchReply.DeviceInfo) {
        if (preferences.lastFirmwareVersion != info.firmwareVersion) preferences.lastFirmwareVersion = info.firmwareVersion
        _status.update { it.copy(deviceInfo = info, lastFirmwareVersion = info.firmwareVersion) }
    }

    private companion object {
        const val TAG = "WatchManager"
        const val COMMAND_SPACING_MS = 500L
        /** The watch asks for 62.5 ms; Android's own settings are 30 ms or less. */
        const val SETTLED_INTERVAL_MS = 50.0
        const val SETTLE_TIMEOUT_MS = 30_000L
        /** Lets the replies to the sync that follows each connection come in first. */
        const val QUIET_PAUSE_MS = 3_000L
        const val STUCK_QUIET_PAUSE_MS = 1_000L
        const val UPDATE_SETTING_TIMEOUT_MS = 1_000
        const val ANDROID_TIMEOUT_MS = 5_000
        const val MAX_RESUMES = 5
        const val RECONNECT_TIMEOUT_MS = 45_000L
        // The watch's time limit for a whole update, from its start packet (see TelinkOta).
        const val STOCK_UPDATE_WINDOW_MS = 100_000L
        const val OUR_UPDATE_WINDOW_MS = 200_000L
        // Carrying on is only worth it with this much of the limit left.
        const val MIN_TIME_TO_RESUME_MS = 15_000L
        const val STATUS_TIMEOUT_MS = 3_000L
        private val ERASED_SECTOR_CRC = CRC32().apply { update(ByteArray(FlashBanks.SECTOR_SIZE) { -1 }) }.value.toInt()
        const val OUR_PACKET_PAUSE_MS = 15L
        private const val FACE_ERASE_TIMEOUT_MS = 15_000L
        private const val FACE_ERASE_POLL_MS = 300L
        private const val FACE_LAST_REFUSAL_MS = 500L
        private const val MAX_FACE_RESENDS = 5
        const val FAST_LINK_WAIT_MS = 3_000L
        const val BANK_HEADER_BLOCKS = 2

        /** Longer than any transfer: a whole flash read on a slow link takes about 20 minutes. */
        const val MAX_TRANSFER_MS = 40 * 60 * 1000L
        const val BUSY = "something else is being sent or read"

        /** The first RetroWatch that erases the bank before a rescue update too. */
        const val FIRST_WITH_PREPARED_RESCUE = 33
        /** Erasing the other bank takes about 5 s; leave room for a slow link. */
        const val PREPARE_TIMEOUT_MS = 60_000L
        const val PREPARE_REPLY_TIMEOUT_MS = 6_000L
        const val PREPARE_POLL_MS = 1_000L

        const val CLOCK_CHECK_MS = 5 * 60 * 1000L
        const val CLOCK_CHECKS_PER_SYNC = 72 // every 6 hours

        /**
         * RetroWatch before 33, in rescue mode with no known banks, lets the SDK write to the other
         * bank without erasing it first, so the update can't land, and the receiver's clean-up after
         * a failed packet could erase a bank its start-up check counts on (2026-12-17).
         */
        const val NO_STATUS_REFUSED = "The watch didn't say what state it's in, so nothing was sent. Try again."
        const val RESCUE_MODE_REFUSED = "RetroWatch is in its rescue mode and doesn't know its banks, and " +
            "the bank an update would land in isn't blank: it can't take an update this way, and a try " +
            "could change what it starts next. Not sent; the log lists the banks."

        const val RESTARTED = "the watch restarted, so the update has to start again"
    }
}
