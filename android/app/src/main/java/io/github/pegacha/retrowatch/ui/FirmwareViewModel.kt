package io.github.pegacha.retrowatch.ui

import android.annotation.SuppressLint
import android.app.Application
import android.bluetooth.BluetoothDevice
import android.bluetooth.BluetoothManager
import android.net.Uri
import android.util.Log
import androidx.lifecycle.AndroidViewModel
import androidx.lifecycle.viewModelScope
import io.github.pegacha.retrowatch.RetroWatchApplication
import io.github.pegacha.retrowatch.ble.ConnectionState
import io.github.pegacha.retrowatch.firmware.DumperAnswer
import io.github.pegacha.retrowatch.firmware.DumperClient
import io.github.pegacha.retrowatch.firmware.FirmwareDownloads
import io.github.pegacha.retrowatch.firmware.FlashReadException
import io.github.pegacha.retrowatch.firmware.Transfer
import io.github.pegacha.retrowatch.protocol.CatalogEntry
import io.github.pegacha.retrowatch.protocol.CatalogMismatchException
import io.github.pegacha.retrowatch.protocol.DumperCommands
import io.github.pegacha.retrowatch.protocol.DumperReply
import io.github.pegacha.retrowatch.protocol.FirmwareImage
import io.github.pegacha.retrowatch.protocol.InvalidImageException
import io.github.pegacha.retrowatch.protocol.RestoreError
import io.github.pegacha.retrowatch.protocol.WatchFirmware
import io.github.pegacha.retrowatch.watch.WatchStatus
import java.io.ByteArrayOutputStream
import java.io.File
import java.io.IOException
import java.io.InputStream
import java.security.MessageDigest
import java.time.LocalDateTime
import java.time.format.DateTimeFormatter
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.distinctUntilChanged
import kotlinx.coroutines.flow.map
import kotlinx.coroutines.flow.update
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext

/** An image file the user picked, and whether it can be sent. */
data class ChosenImage(val name: String, val image: FirmwareImage?, val problem: String?)

/** One line of the list shown before a send. A check that isn't [required] is only a warning. */
data class SendCheck(val label: String, val passed: Boolean, val required: Boolean = true)

/** Whether a send may go ahead: every required check passes. */
fun List<SendCheck>.allowSend() = all { it.passed || !it.required }

data class FlashDump(
    val read: Int = 0,
    val total: Int = 0,
    val running: Boolean = false,
    val file: File? = null,
    val sha256: String? = null,
    val error: String? = null,
)

/** The project's published images, as the screen offers them. */
data class ProjectImages(
    val entries: List<CatalogEntry> = emptyList(),
    val loading: Boolean = false,
    /** The entry being downloaded. */
    val downloading: CatalogEntry? = null,
    val error: String? = null,
)

data class FirmwareUiState(
    val chosen: ChosenImage? = null,
    val projectImages: ProjectImages = ProjectImages(),
    val transfer: Transfer? = null,
    val dumperStatus: DumperReply.Status? = null,
    val chipIds: DumperReply.ChipIds? = null,
    val dump: FlashDump = FlashDump(),
    val pins: DumperReply.Pins? = null,
    val watchingPins: Boolean = false,
    /** Newest first. */
    val pinChanges: List<String> = emptyList(),
    val i2cResult: String? = null,
    val analogResult: String? = null,
    /** The last probe or command that got no answer, or was refused. */
    val problem: String? = null,
)

/**
 * The firmware screen: sends our images (the dumper, RetroWatch) to a watch running its stock
 * firmware; while the dumper runs, reads the flash and probes the board; while RetroWatch runs,
 * keeps it, goes back, or sends it an update through its own update path. See
 * firmware/dumper/README.md and firmware/retrowatch/README.md.
 */
class FirmwareViewModel(application: Application) : AndroidViewModel(application) {

    private val watchManager = (application as RetroWatchApplication).watchManager
    private val sender = (application as RetroWatchApplication).firmwareSender
    private val dumper = DumperClient(watchManager)
    private val downloads = FirmwareDownloads()

    val watchStatus: StateFlow<WatchStatus> = watchManager.status

    val linkLog: StateFlow<List<String>> = watchManager.linkLog

    private val _state = MutableStateFlow(FirmwareUiState())
    val state: StateFlow<FirmwareUiState> = _state.asStateFlow()

    /** The last pin levels seen, to name the pins that changed. */
    private var lastLevels: List<Int>? = null

    init {
        loadProjectImages()
        viewModelScope.launch {
            sender.transfer.collect { transfer -> _state.update { it.copy(transfer = transfer) } }
        }
        // Each time the dumper comes up, find out how its restore went.
        viewModelScope.launch {
            watchManager.status.map { it.runningOurFirmware }.distinctUntilChanged().collect { running ->
                if (running) {
                    refreshStatus()
                    readChipIds()
                } else {
                    _state.update { it.copy(watchingPins = false) }
                }
            }
        }
        viewModelScope.launch {
            watchManager.replies.collect { reply ->
                if (reply is DumperReply.PinsChanged) onPinsChanged(reply)
            }
        }
    }

    // ---- Sending an image ----

    fun chooseImage(uri: Uri, name: String) {
        viewModelScope.launch {
            val chosen = try {
                val bytes = withContext(Dispatchers.IO) { readSmallFile(uri) }
                ChosenImage(name, FirmwareImage.from(bytes), problem = null)
            } catch (e: InvalidImageException) {
                ChosenImage(name, image = null, problem = e.message)
            } catch (e: IOException) {
                ChosenImage(name, image = null, problem = "Couldn't read the file: ${e.message}")
            }
            sender.clear()
            _state.update { it.copy(chosen = chosen) }
        }
    }

    /** Reads the list of images the project publishes on GitHub. */
    fun loadProjectImages() {
        _state.update { it.copy(projectImages = it.projectImages.copy(loading = true, error = null)) }
        viewModelScope.launch {
            val images = try {
                ProjectImages(entries = downloads.catalog())
            } catch (e: IOException) {
                ProjectImages(error = "Couldn't read the project's image list: ${e.message}")
            }
            _state.update { it.copy(projectImages = images) }
        }
    }

    /** Downloads one of the project's images and makes it the chosen image, checked like a picked file. */
    fun downloadProjectImage(entry: CatalogEntry) {
        if (_state.value.projectImages.downloading != null) return
        _state.update { it.copy(projectImages = it.projectImages.copy(downloading = entry, error = null)) }
        viewModelScope.launch {
            val name = "${entry.label} (from the project)"
            val chosen = try {
                ChosenImage(name, downloads.image(entry), problem = null)
            } catch (e: CatalogMismatchException) {
                ChosenImage(name, image = null, problem = e.message)
            } catch (e: IOException) {
                ChosenImage(name, image = null, problem = "Couldn't download it: ${e.message}")
            }
            sender.clear()
            _state.update { it.copy(chosen = chosen, projectImages = it.projectImages.copy(downloading = null)) }
        }
    }

    /** Everything that must hold before [sendImage] will send; the screen shows the list. */
    fun sendChecks(status: WatchStatus, state: FirmwareUiState): List<SendCheck> {
        val image = state.chosen?.image
        val checks = mutableListOf(
            SendCheck("Connected to the watch", status.connection == ConnectionState.READY),
            SendCheck("Image file checks out (Telink header, size, CRC)", image != null),
        )
        val ourStatus = state.dumperStatus
        if (status.runningRetroWatch && ourStatus?.canKeep == true && !ourStatus.updateAllowed) {
            // RetroWatch's own update path: the image goes into the other bank.
            checks += SendCheck("RetroWatch is kept (a trial image can't take updates)", ourStatus.kept)
            checks += knownImageCheck(image)
            checks += SendCheck("Image fits a bank (${BANK_ROOM / 1024} KB)", image != null && image.size <= BANK_ROOM)
            checks += batteryCheck(status)
        } else if (status.runningOurFirmware) {
            checks += SendCheck("The watch is stuck and takes updates", ourStatus?.updateAllowed == true)
            checks += knownImageCheck(image)
            checks += batteryCheck(status)
            checks += SendCheck("Image fits before our image (${(ourStatus?.let(::updateRoom) ?: 0) / 1024} KB)",
                image != null && ourStatus != null && image.size <= updateRoom(ourStatus))
        } else {
            val info = status.deviceInfo
            checks += SendCheck("Watch runs its stock firmware (version ${info?.firmwareVersion ?: "?"})",
                info != null && info.firmware == WatchFirmware.STOCK && watchManager.deviceInfoPacket != null)
            checks += SendCheck("Image is ours (dumper or RetroWatch), with an identity block", image != null && image.isOurs && image.hasIdentityBlock)
            checks += SendCheck("Image fits the second bank, short of the stock graphics (${BANK_ROOM / 1024} KB)",
                image != null && image.size <= BANK_ROOM)
            checks += batteryCheck(status)
            checks += SendCheck("Not paired in Android's Bluetooth settings (the dumper can't encrypt a link)",
                status.savedAddress != null && !isBonded(status.savedAddress))
        }
        checks += SendCheck("Nothing else is being sent or read", state.transfer?.finished != false && !state.dump.running)
        return checks
    }

    /** The watch runs whatever passes its own checks, so only images known to work on it go out. */
    private fun knownImageCheck(image: FirmwareImage?) = SendCheck(
        "Image is RetroWatch, the dumper or the KW18's own stock firmware",
        image != null && ((image.isOurs && image.hasIdentityBlock) || image.isKnownStock),
    )

    /**
     * A gate: nothing is sent below [LOW_BATTERY], nor with the level unknown. Flash written at a
     * low supply voltage can be corrupted (the SDK's flash.c warns about it), and RetroWatch
     * from 18 refuses its own flash writes below the same level.
     */
    private fun batteryCheck(status: WatchStatus): SendCheck {
        val percent = status.batteryPercent
        val label = when {
            percent == null -> "Battery level known (reconnect if it stays unknown)"
            percent < LOW_BATTERY -> "Battery at $percent%: charge it to $LOW_BATTERY% first"
            else -> "Battery at $percent% (at least $LOW_BATTERY%)"
        }
        return SendCheck(label, percent != null && percent >= LOW_BATTERY)
    }

    /** Sends [chosen], the image the user confirmed, if every required one of [sendChecks] passes. */
    fun sendImage(chosen: ChosenImage) {
        val image = chosen.image ?: return
        if (sendChecks(watchManager.status.value, _state.value.copy(chosen = chosen)).allowSend()) sender.send(image)
    }

    // ---- While our firmware runs ----

    fun refreshStatus() = runCommand("Status") {
        answerOf(dumper.status())?.let { status -> _state.update { it.copy(dumperStatus = status) } }
    }

    fun readChipIds() = runCommand("Chip IDs") {
        answerOf(dumper.chipIds())?.let { ids -> _state.update { it.copy(chipIds = ids) } }
    }

    fun readPins() = runCommand("Pins") {
        answerOf(dumper.pins())?.let { pins ->
            lastLevels = pins.ports.map { it.input }
            _state.update { it.copy(pins = pins) }
        }
    }

    fun setPinWatch(on: Boolean) = runCommand("Pin watch") {
        answerOf(dumper.watchPins(on))?.let { reply ->
            _state.update { it.copy(watchingPins = reply.on, pinChanges = if (reply.on) emptyList() else it.pinChanges) }
        }
    }

    fun scanI2c(sda: Int, scl: Int) = runCommand("I²C scan") {
        val text = when (val answer = dumper.i2cScan(sda, scl)) {
            is DumperAnswer.Reply -> {
                val found = answer.reply.addresses
                if (found.isEmpty()) "Nothing answered on SDA ${pin(sda)}, SCL ${pin(scl)}."
                else "Answered on SDA ${pin(sda)}, SCL ${pin(scl)}: " + found.joinToString { "0x%02X".format(it) }
            }
            is DumperAnswer.Refused -> "SDA ${pin(sda)}, SCL ${pin(scl)}: ${answer.refusal.probeError}."
            DumperAnswer.NoAnswer -> "No answer from the dumper."
        }
        _state.update { it.copy(i2cResult = text) }
    }

    fun readI2c(sda: Int, scl: Int, device: Int, register: Int, length: Int) = runCommand("I²C read") {
        val text = when (val answer = dumper.i2cRead(sda, scl, device, register, length)) {
            is DumperAnswer.Reply -> "0x%02X register 0x%02X: ".format(device, register) +
                answer.reply.data.joinToString(" ") { "%02X".format(it) }
            is DumperAnswer.Refused -> "0x%02X: ${answer.refusal.probeError}.".format(device)
            DumperAnswer.NoAnswer -> "No answer from the dumper."
        }
        _state.update { it.copy(i2cResult = text) }
    }

    fun readAnalog(start: Int, count: Int) = runCommand("Analog read") {
        answerOf(dumper.analogRead(start, count))?.let { reply ->
            val text = reply.values.mapIndexed { i, value -> "%02X: %02X".format(reply.start + i, value) }.joinToString("\n")
            _state.update { it.copy(analogResult = text) }
        }
    }

    /** Reads the whole flash, checks every 4 KB against the dumper's CRC, and keeps a copy in the app. */
    fun dumpFlash() {
        if (_state.value.dump.running) return
        val size = _state.value.chipIds?.flashSize ?: DEFAULT_FLASH_SIZE
        _state.update { it.copy(dump = FlashDump(total = size, running = true)) }

        viewModelScope.launch {
            try {
                val flash = dumper.readFlash(size) { read -> _state.update { it.copy(dump = it.dump.copy(read = read)) } }
                val file = withContext(Dispatchers.IO) { keepDump(flash) }
                val sha = MessageDigest.getInstance("SHA-256").digest(flash).joinToString("") { "%02x".format(it) }
                lastDump = flash
                _state.update { it.copy(dump = it.dump.copy(running = false, file = file, sha256 = sha)) }
            } catch (e: FlashReadException) {
                _state.update { it.copy(dump = it.dump.copy(running = false, error = e.message)) }
            } catch (e: IOException) {
                _state.update { it.copy(dump = it.dump.copy(running = false, error = "Read, but couldn't save: ${e.message}")) }
            }
        }
    }

    /** The last complete dump, for [saveDumpTo]. */
    private var lastDump: ByteArray? = null

    fun saveDumpTo(uri: Uri) {
        val flash = lastDump ?: return
        viewModelScope.launch(Dispatchers.IO) {
            try {
                getApplication<Application>().contentResolver.openOutputStream(uri)?.use { it.write(flash) }
            } catch (e: IOException) {
                _state.update { it.copy(problem = "Couldn't save the copy: ${e.message}") }
            }
        }
    }

    fun cancelWatchUpdate() = sender.cancelWatchUpdate()

    /** Restarts the dumper; once the stock firmware is restored, the watch comes back as itself. */
    fun restartWatch() = runCommand("Restart") {
        answerOf(dumper.reboot())
    }

    /** Makes the RetroWatch on trial the firmware that boots from now on. */
    fun keepRetroWatch() = runCommand("Keep") {
        answerOf(dumper.keep())?.let { reply ->
            if (reply.error != RestoreError.OK) _state.update { it.copy(problem = "Keep: ${reply.error.label}.") }
        }
        answerOf(dumper.status())?.let { status -> _state.update { it.copy(dumperStatus = status) } }
    }

    /** Puts the previous firmware back; the watch restarts into it. */
    fun goBack() = runCommand("Go back") {
        answerOf(dumper.goBack())?.let { reply ->
            if (reply.error != RestoreError.OK) _state.update { it.copy(problem = "Go back: ${reply.error.label}.") }
        }
    }

    // ---- Helpers ----

    private fun onPinsChanged(change: DumperReply.PinsChanged) {
        val before = lastLevels
        lastLevels = change.levels
        val changed = if (before == null) {
            "levels " + change.levels.joinToString(" ") { "%02X".format(it) }
        } else {
            (0 until DumperCommands.SWS_PIN + 1).mapNotNull { pin ->
                val was = before[pin / 8] shr (pin % 8) and 1
                val now = change.levels[pin / 8] shr (pin % 8) and 1
                if (was == now) null else "${pin(pin)} ${if (now == 1) "high" else "low"}"
            }.joinToString(", ").ifEmpty { "no change" }
        }
        val line = "%d.%03d s  %s".format(change.timeMs / 1000, change.timeMs % 1000, changed)
        _state.update { it.copy(pinChanges = (listOf(line) + it.pinChanges).take(MAX_PIN_CHANGES)) }
    }

    /** Runs one dumper command, noting in [FirmwareUiState.problem] if it fails. */
    private fun runCommand(name: String, block: suspend CommandScope.() -> Unit) {
        viewModelScope.launch {
            val scope = CommandScope(name)
            _state.update { it.copy(problem = null) }
            scope.block()
        }
    }

    private inner class CommandScope(val name: String) {
        fun <T> answerOf(answer: DumperAnswer<T>): T? = when (answer) {
            is DumperAnswer.Reply -> answer.reply
            is DumperAnswer.Refused -> {
                _state.update { it.copy(problem = "$name: refused (${answer.refusal.code}).") }
                null
            }
            DumperAnswer.NoAnswer -> {
                _state.update { it.copy(problem = "$name: no answer from the dumper.") }
                null
            }
        }
    }

    /**
     * A bonded phone encrypts the link as soon as it connects, and the dumper has pairing switched
     * off, so the phone could refuse to talk to it. The app itself never bonds; this catches a
     * pairing made in Android's Bluetooth settings.
     */
    @SuppressLint("MissingPermission") // the app holds the connect permission before this screen opens
    private fun isBonded(address: String): Boolean {
        val adapter = getApplication<Application>().getSystemService(BluetoothManager::class.java)?.adapter ?: return false
        return adapter.getRemoteDevice(address).bondState != BluetoothDevice.BOND_NONE
    }

    private fun readSmallFile(uri: Uri): ByteArray {
        val input = getApplication<Application>().contentResolver.openInputStream(uri) ?: throw IOException("can't open it")
        return input.use { stream ->
            val bytes = stream.readBytesUpTo(MAX_IMAGE_FILE + 1)
            if (bytes.size > MAX_IMAGE_FILE) throw IOException("it's over ${MAX_IMAGE_FILE / 1024} KB, too big for a firmware image")
            bytes
        }
    }

    /**
     * Dumps hold the vendor's firmware and the watch's messages: only the last one stays, in the
     * app's own storage, unless the user saves a copy.
     */
    private fun keepDump(flash: ByteArray): File {
        val folder = File(getApplication<Application>().filesDir, "firmware").apply { mkdirs() }
        folder.listFiles { file -> file.name.startsWith("kw18-flash-") }?.forEach { it.delete() }
        val name = "kw18-flash-" + LocalDateTime.now().format(DateTimeFormatter.ofPattern("yyyyMMdd-HHmmss")) + ".bin"
        return File(folder, name).apply { writeBytes(flash) }
    }

    private fun pin(id: Int) = DumperCommands.pinName(id)

    private fun InputStream.readBytesUpTo(limit: Int): ByteArray {
        val out = ByteArrayOutputStream()
        val buffer = ByteArray(8192)
        while (out.size() < limit) {
            val count = read(buffer, 0, minOf(buffer.size, limit - out.size()))
            if (count < 0) break
            out.write(buffer, 0, count)
        }
        return out.toByteArray()
    }

    companion object {
        private const val TAG = "FirmwareViewModel"
        /** The vendor app's own minimum for an update, and the owner's: below it nothing is sent. */
        private const val LOW_BATTERY = 20
        private const val MAX_PIN_CHANGES = 40
        private const val MAX_IMAGE_FILE = 512 * 1024
        private const val DEFAULT_FLASH_SIZE = 512 * 1024
        /** An image's bank: from 0x20000 up to the stock graphics at 0x3C000 (check_image.py). */
        const val BANK_ROOM = 0x1C000

        /** The SDK's default update area, 128 KB, less a little for its own bookkeeping. */
        private const val MAX_STOCK_UPDATE = 124 * 1024

        /** Mirrors aim_updates_at_stock_bank() in the dumper: up to the dumper, at most 256 KB. */
        fun updateRoom(status: DumperReply.Status): Int {
            // Banks unknown: the SDK's own choice stands, the other bank with its default room.
            if (!status.banksKnown) return MAX_STOCK_UPDATE
            val room = if (status.stockBank < status.ownBank) status.ownBank - status.stockBank else DEFAULT_FLASH_SIZE - status.stockBank
            return minOf(room, 0x40000)
        }

        fun suggestedDumpName(): String = "kw18-flash-" + LocalDateTime.now().format(DateTimeFormatter.ofPattern("yyyyMMdd-HHmm")) + ".bin"
    }
}
