package io.github.pegacha.retrowatch.ble

import android.annotation.SuppressLint
import android.bluetooth.BluetoothAdapter
import android.bluetooth.BluetoothDevice
import android.bluetooth.BluetoothGatt
import android.bluetooth.BluetoothGattCallback
import android.bluetooth.BluetoothGattCharacteristic
import android.bluetooth.BluetoothGattDescriptor
import android.bluetooth.BluetoothManager
import android.bluetooth.BluetoothProfile
import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import android.content.IntentFilter
import android.os.Build
import android.util.Log
import androidx.core.content.ContextCompat
import io.github.pegacha.retrowatch.BuildConfig
import io.github.pegacha.retrowatch.protocol.WatchUuids
import io.github.pegacha.retrowatch.protocol.toHex
import kotlinx.coroutines.CompletableDeferred
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Job
import kotlinx.coroutines.channels.BufferOverflow
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.MutableSharedFlow
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.SharedFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asSharedFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.isActive
import kotlinx.coroutines.launch
import kotlinx.coroutines.sync.Mutex
import kotlinx.coroutines.sync.withLock
import kotlinx.coroutines.withTimeoutOrNull

enum class ConnectionState { DISCONNECTED, BLUETOOTH_OFF, CONNECTING, READY }

/** The connection parameters Android last reported for the link. */
data class LinkSettings(val intervalMs: Double, val latency: Int, val timeoutMs: Int)

/**
 * A GATT connection to one watch.
 *
 * Android allows only one GATT operation at a time, so every read and write goes through
 * [runOperation], which waits for the matching callback before the next operation starts.
 *
 * Callers must hold the Bluetooth connect permission before using this class.
 */
@SuppressLint("MissingPermission")
class WatchConnection(
    private val context: Context,
    private val scope: CoroutineScope,
) {
    private val _state = MutableStateFlow(ConnectionState.DISCONNECTED)
    val state: StateFlow<ConnectionState> = _state.asStateFlow()

    // Roomy, because the dumper firmware streams flash faster than one packet per connection event.
    private val _incomingPackets = MutableSharedFlow<ByteArray>(
        extraBufferCapacity = 256,
        onBufferOverflow = BufferOverflow.DROP_OLDEST,
    )

    /** Raw packets the watch sends on its notify characteristic. */
    val incomingPackets: SharedFlow<ByteArray> = _incomingPackets.asSharedFlow()

    /** Link events, readable on the phone. */
    val log = LinkLog()

    private val _linkSettings = MutableStateFlow<LinkSettings?>(null)

    /**
     * The current link's connection parameters, or null until Android reports them. Android
     * starts each link at 30 ms, runs it at 7.5 ms while it reads the watch's services, then
     * takes the watch's own request (62.5 ms on the KW18).
     */
    val linkSettings: StateFlow<LinkSettings?> = _linkSettings.asStateFlow()

    /**
     * Guards which link there is ([gatt], [address], the jobs below and [state]): the app's
     * calls, Android's callbacks and scan results all arrive on threads of their own.
     */
    private val linkLock = Any()

    @Volatile
    private var gatt: BluetoothGatt? = null
    private val operationLock = Mutex()

    /** Held for a whole message, so the packets of two never mix: the watch puts them together again. */
    private val messageLock = Mutex()

    /** The watch to stay connected to, or null after [disconnect]. */
    @Volatile
    private var address: String? = null

    /** The one scheduled reconnection, if any. */
    private var reconnectJob: Job? = null

    /** Gives up on a link that isn't ready in time; see [expectReadyWithin]. */
    private var setupJob: Job? = null

    /** Watches for the watch's advertising while autoConnect waits; see [lookFor]. */
    private val lookout = WatchLookout(context, scope)

    /** True from the link coming up until it drops, including while services are being set up. */
    @Volatile
    private var linkUp = false

    @Volatile
    private var pendingOperation: CompletableDeferred<ByteArray?>? = null

    /** Android's reason for refusing the last write, on Android 13 and later. */
    @Volatile
    private var refusalCode: Int? = null

    /** Why the last GATT operation failed, for reporting. */
    @Volatile
    private var lastFailure: String? = null

    /** True once the app has asked for another interval on this link than the watch's own. */
    @Volatile
    var intervalRequested = false
        private set

    /** Set when the watch's firmware is about to change, so its service list must be read afresh. */
    @Volatile
    private var refreshServices = false

    /** Failed connection attempts in a row; sets how long to wait before the next one. */
    @Volatile
    private var failedAttempts = 0

    /**
     * Android doesn't report a dropped link when Bluetooth is switched off, so this follows the
     * switch itself: it closes the link when Bluetooth goes off and reconnects when it's back.
     */
    private val bluetoothSwitch = object : BroadcastReceiver() {
        override fun onReceive(context: Context, intent: Intent) {
            when (intent.getIntExtra(BluetoothAdapter.EXTRA_STATE, BluetoothAdapter.ERROR)) {
                BluetoothAdapter.STATE_TURNING_OFF, BluetoothAdapter.STATE_OFF -> {
                    logEvent("Bluetooth switched off")
                    closeLink(ConnectionState.BLUETOOTH_OFF)
                }
                BluetoothAdapter.STATE_ON -> synchronized(linkLock) {
                    logEvent("Bluetooth switched on")
                    failedAttempts = 0
                    address?.let { openConnection(it, autoConnect = false) }
                }
            }
        }
    }

    init {
        ContextCompat.registerReceiver(
            context,
            bluetoothSwitch,
            IntentFilter(BluetoothAdapter.ACTION_STATE_CHANGED),
            ContextCompat.RECEIVER_NOT_EXPORTED,
        )
    }

    /**
     * Connects with autoConnect, so Android reconnects by itself whenever the watch comes back
     * into range. The first connection can take a few seconds longer because of this.
     */
    fun connect(address: String): Unit = synchronized(linkLock) {
        disconnect()
        this.address = address
        openConnection(address, autoConnect = true)
        lookFor(address)
    }

    /**
     * Drops whatever attempt is waiting and tries directly, which is quicker than autoConnect.
     * Does nothing while the link is up. If this attempt fails, autoConnect takes over again.
     */
    fun connectNow(address: String): Unit = synchronized(linkLock) {
        if (linkUp) return
        disconnect()
        this.address = address
        failedAttempts = 0
        openConnection(address, autoConnect = false)
    }

    fun disconnect(): Unit = synchronized(linkLock) {
        address = null
        closeLink(ConnectionState.DISCONNECTED)
    }

    /** Ends the current link and any planned reconnection, and reports [newState]. */
    private fun closeLink(newState: ConnectionState): Unit = synchronized(linkLock) {
        lookout.stop()
        linkUp = false
        _linkSettings.value = null
        reconnectJob?.cancel()
        reconnectJob = null
        setupJob?.cancel()
        setupJob = null
        gatt?.let { shutDown(it) }
        gatt = null
        pendingOperation?.complete(null)
        _state.value = newState
    }

    /** Drops [link] if it's still the current one, and plans the next attempt. */
    private fun dropLink(link: BluetoothGatt, reason: String): Unit = synchronized(linkLock) {
        // A dropped connection object is closed, never reused: reusing it piles up connection
        // requests that all fail together.
        shutDown(link)
        if (gatt !== link) return
        gatt = null
        linkUp = false
        _linkSettings.value = null
        setupJob?.cancel()
        lastFailure = reason
        finishOperation(null)
        if (address != null) {
            _state.value = ConnectionState.CONNECTING
            reconnectAfterBackoff()
        }
    }

    /**
     * Android sometimes never reports how an attempt ended, or a link comes up and its services
     * never arrive. Either way the link is dropped after [timeoutMs] and tried afresh.
     */
    private fun expectReadyWithin(timeoutMs: Long) {
        setupJob?.cancel()
        setupJob = scope.launch {
            delay(timeoutMs)
            synchronized(linkLock) {
                val link = gatt
                if (isActive && link != null && _state.value != ConnectionState.READY) {
                    logEvent("Not ready after ${timeoutMs / 1000} s: starting over")
                    dropLink(link, "the link never got ready")
                }
            }
        }
    }

    /** Writes the packets of one message to the command characteristic, one after another. */
    suspend fun write(packets: List<ByteArray>): Boolean = messageLock.withLock {
        for (packet in packets) {
            val written = runOperation(gatt) { gatt ->
                val characteristic = commandCharacteristic(gatt) ?: return@runOperation false
                Log.d(TAG, "-> ${describe(packet)}")
                writeCharacteristic(gatt, characteristic, packet)
            }
            if (written == null) return@withLock false
        }
        true
    }

    /**
     * Writes firmware update packets to the Telink update service the way the vendor app does
     * (BleService and FirmwareUpdateActivity in AdorHealth 2.0.60), since that is the only way
     * known to work with the watch:
     * - write without response, one packet at a time, the next one after Android confirms the
     *   last (the vendor app then waits 1 ms on its handler);
     * - after the start packet, wait 3 s before the first data packet;
     * - nothing else on the link meanwhile: no reads, no connection-speed request.
     *
     * One difference, invisible to the watch: when Android refuses to take a packet at all, the
     * vendor app gives up and leaves the watch waiting on its update screen; this tries the same
     * packet again. A "congested" confirmation means the packet was taken, so it counts as sent.
     *
     * Starts at packet [from]; anything but 0 carries on an update after a lost link (see
     * [TelinkOta.resumeIndex]). [pauseMs] is the wait after each data packet. [onProgress] gets
     * the number written so far. Returns null when every packet is written, or why it stopped,
     * as when the watch restarts.
     */
    suspend fun writeUpdate(
        packets: List<ByteArray>,
        from: Int = 0,
        pauseMs: Long = PACKET_PAUSE_MS,
        onProgress: (Int) -> Unit,
    ): String? {
        val startedAt = System.currentTimeMillis()
        if (from == 0) {
            logEvent("Update: sending ${packets.size} packet(s)")
        } else {
            logEvent("Update: carrying on from packet ${from + 1} of ${packets.size}")
        }
        for (index in from until packets.size) {
            val packet = packets[index]
            var attempt = 0
            while (true) {
                val written = runOperation(gatt) { gatt ->
                    val characteristic = gatt.getService(WatchUuids.TELINK_OTA_SERVICE)
                        ?.getCharacteristic(WatchUuids.TELINK_OTA_DATA)
                    if (characteristic == null) {
                        // Android's saved list is out of date; the next connection reads it afresh.
                        refreshServices = true
                        lastFailure = NO_UPDATE_SERVICE
                        return@runOperation false
                    }
                    writeCharacteristic(gatt, characteristic, packet)
                }
                if (written != null) break
                val reason = lastFailure ?: "unknown"
                logEvent("Update: packet ${index + 1} of ${packets.size} not sent: $reason (try ${attempt + 1})")
                if (reason != REFUSED || ++attempt >= WRITE_ATTEMPTS || !linkUp) {
                    return "packet ${index + 1} of ${packets.size}: $reason"
                }
                delay(RETRY_DELAY_MS)
            }
            val sent = index + 1
            if (sent % PROGRESS_LOG_EVERY == 0 || sent == packets.size) {
                logEvent("Update: $sent of ${packets.size} sent after ${System.currentTimeMillis() - startedAt} ms")
            }
            onProgress(sent)
            delay(if (index == 0 && packets.size > 1) START_PAUSE_MS else pauseMs)
        }
        return null
    }

    /**
     * Drops the link and connects again straight away: for a link that stopped confirming writes
     * while Android still counts it as up. If the attempt fails, autoConnect takes over.
     */
    fun restartLink(): Unit = synchronized(linkLock) {
        val target = address ?: return
        closeLink(ConnectionState.CONNECTING)
        failedAttempts = 0
        openConnection(target, autoConnect = false)
    }

    /** Asks for the shortest connection interval, for transfers. [relaxConnection] ends it. */
    fun requestFastConnection() {
        intervalRequested = true
        gatt?.requestConnectionPriority(BluetoothGatt.CONNECTION_PRIORITY_HIGH)
    }

    /** Back to Android's normal interval after [requestFastConnection], to spare both batteries. */
    fun relaxConnection() {
        if (intervalRequested) gatt?.requestConnectionPriority(BluetoothGatt.CONNECTION_PRIORITY_BALANCED)
    }

    /**
     * The next connection reads the watch's services afresh instead of from Android's cache:
     * for when its firmware changes but its address stays the same.
     */
    fun refreshServicesOnNextConnection() {
        refreshServices = true
    }

    /** Battery percentage from the standard Battery Service, or null if it can't be read. */
    suspend fun readBatteryLevel(): Int? {
        val value = runOperation(gatt) { gatt ->
            val characteristic = gatt.getService(WatchUuids.BATTERY_SERVICE)
                ?.getCharacteristic(WatchUuids.BATTERY_LEVEL)
                ?: return@runOperation false
            gatt.readCharacteristic(characteristic)
        }
        return value?.firstOrNull()?.toInt()?.and(0xFF)
    }

    private suspend fun enableNotifications(gatt: BluetoothGatt): Boolean {
        val characteristic = gatt.getService(WatchUuids.COMMAND_SERVICE)
            ?.getCharacteristic(WatchUuids.COMMAND_NOTIFY)
            ?: return false
        val descriptor = characteristic.getDescriptor(WatchUuids.CLIENT_CHARACTERISTIC_CONFIG) ?: return false

        gatt.setCharacteristicNotification(characteristic, true)
        val written = runOperation(gatt) { writeDescriptor(it, descriptor, BluetoothGattDescriptor.ENABLE_NOTIFICATION_VALUE) }
        return written != null
    }

    /**
     * Starts one GATT operation on [target] and waits for its callback. [start] returns false if
     * Android refused to start it. Returns the callback's value, or null on failure or timeout.
     *
     * The connection is passed in rather than read from [gatt] because, when the link is still up,
     * Android can report the connection before connectGatt() has returned and [gatt] is set.
     */
    private suspend fun runOperation(target: BluetoothGatt?, start: (BluetoothGatt) -> Boolean): ByteArray? = operationLock.withLock {
        val currentGatt = target ?: return@withLock null
        val result = CompletableDeferred<ByteArray?>()
        pendingOperation = result

        // Android throws if its Bluetooth service stopped meanwhile, as when Bluetooth is switched off.
        lastFailure = null
        refusalCode = null
        val started = try {
            start(currentGatt)
        } catch (e: RuntimeException) {
            Log.w(TAG, "GATT operation failed", e)
            false
        }
        if (!started) {
            pendingOperation = null
            if (lastFailure == null) lastFailure = REFUSED
            refusalCode?.let { logEvent("Android refused the write: code $it") }
            return@withLock null
        }

        lastFailure = null
        val value = withTimeoutOrNull(OPERATION_TIMEOUT_MS) { result.await() }
        if (value == null && lastFailure == null) lastFailure = if (linkUp) "no confirmation from Android" else "the link dropped"
        pendingOperation = null
        value
    }

    private fun logEvent(event: String) {
        Log.i(TAG, event)
        log.add(event)
    }

    private fun finishOperation(value: ByteArray?) {
        pendingOperation?.complete(value)
    }

    private fun commandCharacteristic(gatt: BluetoothGatt): BluetoothGattCharacteristic? =
        gatt.getService(WatchUuids.COMMAND_SERVICE)?.getCharacteristic(WatchUuids.COMMAND_WRITE)

    // The watch only accepts write-without-response on its command characteristic.
    @Suppress("DEPRECATION")
    private fun writeCharacteristic(
        gatt: BluetoothGatt,
        characteristic: BluetoothGattCharacteristic,
        value: ByteArray,
    ): Boolean {
        val writeType = BluetoothGattCharacteristic.WRITE_TYPE_NO_RESPONSE
        return if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
            // Android 13+ says why it refuses: 201 means busy, 200 not allowed.
            val code = gatt.writeCharacteristic(characteristic, value, writeType)
            if (code != BluetoothGatt.GATT_SUCCESS) refusalCode = code
            code == BluetoothGatt.GATT_SUCCESS
        } else {
            characteristic.writeType = writeType
            characteristic.value = value
            gatt.writeCharacteristic(characteristic)
        }
    }

    @Suppress("DEPRECATION")
    private fun writeDescriptor(gatt: BluetoothGatt, descriptor: BluetoothGattDescriptor, value: ByteArray): Boolean {
        return if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
            gatt.writeDescriptor(descriptor, value) == BluetoothGatt.GATT_SUCCESS
        } else {
            descriptor.value = value
            gatt.writeDescriptor(descriptor)
        }
    }

    private fun openConnection(address: String, autoConnect: Boolean) {
        val adapter = context.getSystemService(BluetoothManager::class.java)?.adapter ?: return
        if (!adapter.isEnabled) {
            // Picked up again when Bluetooth is switched on.
            _state.value = ConnectionState.BLUETOOTH_OFF
            return
        }
        val device = adapter.getRemoteDevice(address)

        gatt?.let { shutDown(it) }
        _state.value = ConnectionState.CONNECTING
        gatt = device.connectGatt(context, autoConnect, gattCallback, BluetoothDevice.TRANSPORT_LE)
        when {
            gatt == null -> reconnectAfterBackoff()
            autoConnect -> setupJob?.cancel()  // it may well wait for hours
            else -> expectReadyWithin(ATTEMPT_TIMEOUT_MS)
        }
    }

    /**
     * Opens a fresh connection after a wait that grows with each failure in a row. Only one
     * reconnection is ever scheduled: a new one replaces the old.
     */
    private fun reconnectAfterBackoff() {
        val waitMs = minOf(FIRST_RETRY_DELAY_MS shl minOf(failedAttempts, 5), MAX_RETRY_DELAY_MS)
        failedAttempts++
        Log.i(TAG, "Reconnecting in $waitMs ms")
        reconnectJob?.cancel()
        reconnectJob = scope.launch {
            delay(waitMs)
            synchronized(linkLock) {
                val target = address
                if (isActive && target != null && gatt == null) {
                    openConnection(target, autoConnect = true)
                    lookFor(target)
                }
            }
        }
    }

    /**
     * While autoConnect waits, which can take minutes, connects directly the moment the watch's
     * advertising is seen. If that attempt fails, the usual backoff and autoConnect follow.
     */
    private fun lookFor(address: String) {
        lookout.start(address) {
            synchronized(linkLock) {
                if (linkUp || this.address != address) return@start
                logEvent("Watch seen: connecting directly")
                // It's in range now, so failures while it was away say nothing about this attempt.
                failedAttempts = 0
                reconnectJob?.cancel()
                gatt?.let { shutDown(it) }
                gatt = null
                // Connecting straight after closing the waiting request fails with status 133 while
                // Android is still tearing that request down, so it gets a moment first.
                reconnectJob = scope.launch {
                    delay(SETTLE_AFTER_CLOSE_MS)
                    synchronized(linkLock) {
                        if (isActive && gatt == null && this@WatchConnection.address == address) {
                            openConnection(address, autoConnect = false)
                        }
                    }
                }
            }
        }
    }

    /** Ends and releases one connection object. */
    private fun shutDown(link: BluetoothGatt) {
        // Fails if the Bluetooth service has already stopped; the link is gone then anyway.
        try {
            link.disconnect()
            link.close()
        } catch (e: RuntimeException) {
            Log.w(TAG, "Closing the link failed", e)
        }
    }

    private fun onReady(link: BluetoothGatt): Unit = synchronized(linkLock) {
        if (gatt !== link || !linkUp) return
        setupJob?.cancel()
        failedAttempts = 0
        _state.value = ConnectionState.READY
    }

    private val gattCallback = object : BluetoothGattCallback() {

        override fun onConnectionStateChange(gatt: BluetoothGatt, status: Int, newState: Int): Unit = synchronized(linkLock) {
            if (gatt !== this@WatchConnection.gatt) {
                // An attempt already given up on: were it left to come up, there would be two links.
                shutDown(gatt)
                return
            }
            val stateName = when (newState) {
                BluetoothProfile.STATE_CONNECTED -> "up"
                BluetoothProfile.STATE_DISCONNECTED -> "down"
                else -> "state $newState"
            }
            logEvent("Link $stateName (Android status $status)")
            when (newState) {
                BluetoothProfile.STATE_CONNECTED -> {
                    lookout.stop()
                    linkUp = true
                    intervalRequested = false
                    _linkSettings.value = null
                    _state.value = ConnectionState.CONNECTING
                    expectReadyWithin(SETUP_TIMEOUT_MS)
                    if (refreshServices) {
                        refreshServices = false
                        clearServiceCache(gatt)
                    }
                    if (!gatt.discoverServices()) dropLink(gatt, "Android wouldn't read the services")
                }
                // 8 means the watch went silent; 19 means it ended the connection itself.
                BluetoothProfile.STATE_DISCONNECTED -> dropLink(gatt, "the link dropped (Android status $status)")
            }
        }

        override fun onServicesDiscovered(gatt: BluetoothGatt, status: Int) {
            if (status != BluetoothGatt.GATT_SUCCESS) {
                logEvent("Service discovery failed: status $status")
                dropLink(gatt, "the services couldn't be read")
                return
            }
            val hasUpdateService = gatt.getService(WatchUuids.TELINK_OTA_SERVICE) != null
            logEvent("Services found: ${gatt.services.size}, update service ${if (hasUpdateService) "present" else "missing"}")
            scope.launch {
                if (enableNotifications(gatt)) {
                    onReady(gatt)
                } else {
                    Log.w(TAG, "Could not enable notifications; is this a KW18 watch?")
                    dropLink(gatt, "its replies couldn't be switched on")
                }
            }
        }

        override fun onDescriptorWrite(gatt: BluetoothGatt, descriptor: BluetoothGattDescriptor, status: Int) {
            finishOperation(if (status == BluetoothGatt.GATT_SUCCESS) ByteArray(0) else null)
        }

        override fun onCharacteristicWrite(
            gatt: BluetoothGatt,
            characteristic: BluetoothGattCharacteristic,
            status: Int,
        ) {
            val written = status == BluetoothGatt.GATT_SUCCESS || status == BluetoothGatt.GATT_CONNECTION_CONGESTED
            if (!written) {
                lastFailure = "Android reported status $status"
                logEvent("Write confirmed with status $status")
            }
            finishOperation(if (written) ByteArray(0) else null)
        }

        override fun onMtuChanged(gatt: BluetoothGatt, mtu: Int, status: Int) {
            logEvent("MTU $mtu (status $status)")
        }

        /**
         * Hidden in the SDK, but Android calls it whenever the connection parameters change, as
         * when the watch asks for different ones. Interval in 1.25 ms units, timeout in 10 ms.
         */
        @Suppress("unused")
        fun onConnectionUpdated(gatt: BluetoothGatt, interval: Int, latency: Int, timeout: Int, status: Int) {
            logEvent(
                "Connection parameters: interval %.2f ms, latency %d, timeout %d ms (status %d)"
                    .format(interval * 1.25, latency, timeout * 10, status),
            )
            if (status == BluetoothGatt.GATT_SUCCESS) {
                _linkSettings.value = LinkSettings(interval * 1.25, latency, timeout * 10)
            }
        }

        // Android 13+ delivers the value as a parameter.
        override fun onCharacteristicRead(
            gatt: BluetoothGatt,
            characteristic: BluetoothGattCharacteristic,
            value: ByteArray,
            status: Int,
        ) {
            finishOperation(if (status == BluetoothGatt.GATT_SUCCESS) value else null)
        }

        // Android 12 and older.
        @Deprecated("Replaced on Android 13 by the overload with a value parameter")
        @Suppress("DEPRECATION")
        override fun onCharacteristicRead(
            gatt: BluetoothGatt,
            characteristic: BluetoothGattCharacteristic,
            status: Int,
        ) {
            finishOperation(if (status == BluetoothGatt.GATT_SUCCESS) characteristic.value else null)
        }

        // Android 13+.
        override fun onCharacteristicChanged(
            gatt: BluetoothGatt,
            characteristic: BluetoothGattCharacteristic,
            value: ByteArray,
        ) {
            handleIncoming(characteristic, value)
        }

        // Android 12 and older.
        @Deprecated("Replaced on Android 13 by the overload with a value parameter")
        @Suppress("DEPRECATION")
        override fun onCharacteristicChanged(gatt: BluetoothGatt, characteristic: BluetoothGattCharacteristic) {
            handleIncoming(characteristic, characteristic.value ?: return)
        }
    }

    /**
     * Android has no public call for this; BluetoothGatt.refresh() is the hidden one firmware
     * update tools use. If it's missing, discovery may return the old firmware's services.
     */
    private fun clearServiceCache(gatt: BluetoothGatt) {
        try {
            val refresh = gatt.javaClass.getMethod("refresh")
            Log.i(TAG, "Service cache cleared: ${refresh.invoke(gatt)}")
        } catch (e: ReflectiveOperationException) {
            Log.w(TAG, "Couldn't clear the service cache", e)
        }
    }

    private fun handleIncoming(characteristic: BluetoothGattCharacteristic, value: ByteArray) {
        if (characteristic.uuid != WatchUuids.COMMAND_NOTIFY) return
        Log.d(TAG, "<- ${describe(value)}")
        _incomingPackets.tryEmit(value.copyOf())
    }

    /** For the log. Packets hold messages and health readings: only a debug build writes them out. */
    private fun describe(packet: ByteArray): String = when {
        BuildConfig.DEBUG -> packet.toHex()
        packet.isEmpty() -> "empty"
        else -> "%02X, %d bytes".format(packet[0], packet.size)
    }

    companion object {
        /** The vendor app's wait between update packets. */
        const val PACKET_PAUSE_MS = 1L

        private const val TAG = "WatchConnection"
        private const val OPERATION_TIMEOUT_MS = 5_000L
        private const val REFUSED = "Android refused to start the write"
        private const val NO_UPDATE_SERVICE = "Android's service list has no update service; reconnect and try again"
        private const val PROGRESS_LOG_EVERY = 32
        /** The vendor app's wait after the start packet. */
        private const val START_PAUSE_MS = 3_000L
        private const val WRITE_ATTEMPTS = 20
        private const val RETRY_DELAY_MS = 15L
        private const val FIRST_RETRY_DELAY_MS = 1_000L
        private const val MAX_RETRY_DELAY_MS = 30_000L
        private const val SETTLE_AFTER_CLOSE_MS = 600L
        /** Android's own limit for a direct attempt is 30 s. */
        private const val ATTEMPT_TIMEOUT_MS = 40_000L
        /** From the link coming up to the replies switched on: 1 to 3 s as a rule. */
        private const val SETUP_TIMEOUT_MS = 30_000L
    }
}
