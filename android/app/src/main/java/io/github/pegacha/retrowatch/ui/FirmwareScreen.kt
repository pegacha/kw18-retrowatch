package io.github.pegacha.retrowatch.ui

import android.content.ClipData
import android.content.ClipboardManager
import android.content.Context
import android.net.Uri
import android.provider.OpenableColumns
import androidx.activity.compose.BackHandler
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Button
import androidx.compose.material3.Checkbox
import androidx.compose.material3.LinearProgressIndicator
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Scaffold
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.unit.dp
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import androidx.lifecycle.viewmodel.compose.viewModel
import io.github.pegacha.retrowatch.R
import io.github.pegacha.retrowatch.ble.ConnectionState
import io.github.pegacha.retrowatch.firmware.Transfer
import io.github.pegacha.retrowatch.protocol.DumperCommands
import io.github.pegacha.retrowatch.protocol.DumperReply
import io.github.pegacha.retrowatch.protocol.RestoreError
import io.github.pegacha.retrowatch.protocol.RestoreState
import io.github.pegacha.retrowatch.watch.WatchStatus

/**
 * Backing up the watch's firmware with our dumper (firmware/dumper). With the stock firmware
 * running, it sends the dumper; with the dumper running, it reads the flash and probes the board.
 */
@Composable
fun FirmwareScreen(onBack: () -> Unit, viewModel: FirmwareViewModel = viewModel()) {
    var showingTools by rememberSaveable { mutableStateOf(false) }
    BackHandler { if (showingTools) showingTools = false else onBack() }
    val status by viewModel.watchStatus.collectAsStateWithLifecycle()
    val state by viewModel.state.collectAsStateWithLifecycle()
    val linkLog by viewModel.linkLog.collectAsStateWithLifecycle()

    Scaffold(
        containerColor = Color.Transparent,
        topBar = {
            ScreenHeader(if (showingTools) "Developer tools" else "Firmware") {
                TextButton(onClick = { if (showingTools) showingTools = false else onBack() }) { Text("Back") }
            }
        },
    ) { padding ->
        if (showingTools) {
            TabContent(Modifier.padding(padding)) {
                DeveloperTools(status, state, linkLog, viewModel)
            }
            return@Scaffold
        }
        TabContent(Modifier.padding(padding)) {
            WatchFirmwareSection(status, state, onCancelUpdate = viewModel::cancelWatchUpdate)
            state.transfer?.let { TransferSection(it) }
            state.problem?.let { Text(it, color = MaterialTheme.colorScheme.error) }

            if (status.runningRetroWatch) {
                RetroWatchSection(state.dumperStatus, viewModel)
                if (state.dumperStatus?.kept == true) {
                    SendImageSection(
                        title = "Send an update",
                        intro = "The update goes into the watch's other bank, where the previous firmware is: that " +
                            "firmware is replaced. If it's the stock firmware, send the stock image " +
                            "(firmware/stock in the project) the same way to get it back. RetroWatch keeps running " +
                            "until the new image has arrived whole and checked out; the new one then starts on trial.",
                        status = status,
                        state = state,
                        viewModel = viewModel,
                    )
                }
            } else if (status.runningOurFirmware) {
                DumperStatusSection(state.dumperStatus, viewModel)
            }
            if (status.runningOurFirmware && state.dumperStatus?.let { it.updateAllowed && !it.kept } == true) {
                SendImageSection(
                    title = "Rescue: send an image",
                    intro = "The watch couldn't put the previous firmware back, so it takes a new image into that " +
                        "firmware's place: the stock firmware, a fixed dumper, or RetroWatch.",
                    status = status,
                    state = state,
                    viewModel = viewModel,
                )
            } else if (!status.runningOurFirmware && status.connection == ConnectionState.READY && status.deviceInfo != null) {
                SendImageSection(
                    title = "Send our firmware",
                    intro = "Our dumper or RetroWatch goes in through the watch's own update path. Before anything else " +
                        "either one makes the stock firmware the one that starts again, so it runs on trial: any " +
                        "restart brings the stock firmware back. The dumper keeps the screen dark and lets this app " +
                        "read the flash; RetroWatch runs the watch, and once kept, takes its own updates.",
                    status = status,
                    state = state,
                    viewModel = viewModel,
                )
            }
            Section(title = "More", icon = R.drawable.ic_try_it) {
                NavigationRow(
                    "Developer tools",
                    R.drawable.ic_try_it,
                    "Flash backup, chip IDs, pins, I²C, the Bluetooth log",
                ) { showingTools = true }
            }
        }
    }
}

/** What our firmware offers for looking inside the watch, and the Bluetooth log. */
@Composable
private fun DeveloperTools(status: WatchStatus, state: FirmwareUiState, linkLog: List<String>, viewModel: FirmwareViewModel) {
    if (status.runningOurFirmware) {
        FlashBackupSection(state, viewModel)
        ChipSection(state.chipIds, viewModel::readChipIds)
    }
    // Only the dumper can drive pins and buses: RetroWatch is using them.
    if (status.runningOurFirmware && !status.runningRetroWatch) {
        PinsSection(state, viewModel)
        I2cSection(state.i2cResult, viewModel)
        AnalogSection(state.analogResult, viewModel::readAnalog)
    }
    if (!status.runningOurFirmware) {
        Text(
            "The flash backup and the chip, pin and bus tools need our firmware on the watch.",
            style = MaterialTheme.typography.bodyMedium,
        )
    }
    LinkLogSection(linkLog)
}

/** The latest Bluetooth events, to copy and pass on when something goes wrong. */
@Composable
private fun LinkLogSection(lines: List<String>) {
    val context = LocalContext.current
    Section(title = "Bluetooth log", icon = R.drawable.ic_update) {
        Text(
            "Link changes, connection settings and transfer progress since the app started. " +
                "Copy it after a failed send.",
            style = MaterialTheme.typography.bodySmall,
        )
        OutlinedButton(onClick = { copyToClipboard(context, lines.joinToString("\n")) }, enabled = lines.isNotEmpty()) {
            Text("Copy log")
        }
        Text(
            lines.takeLast(SHOWN_LOG_LINES).joinToString("\n").ifEmpty { "Nothing yet." },
            style = MaterialTheme.typography.bodySmall,
            fontFamily = FontFamily.Monospace,
        )
    }
}

private fun copyToClipboard(context: Context, text: String) {
    val clipboard = context.getSystemService(ClipboardManager::class.java) ?: return
    clipboard.setPrimaryClip(ClipData.newPlainText("RetroWatch Bluetooth log", text))
}

private const val SHOWN_LOG_LINES = 30

@Composable
private fun WatchFirmwareSection(status: WatchStatus, state: FirmwareUiState, onCancelUpdate: () -> Unit) {
    Section(title = "On the watch", icon = R.drawable.ic_update) {
        val running = when {
            status.connection != ConnectionState.READY -> "not connected"
            status.deviceInfo == null -> "asking…"
            else -> "${status.deviceInfo.firmware.label} ${status.deviceInfo.firmwareVersion}"
        }
        InfoRow("Running", running)
        if (status.runningOurFirmware) {
            InfoRow("Restore", state.dumperStatus?.state?.label ?: "asking…")
        }
        if (!status.runningOurFirmware) {
            Text(
                "If the watch is stuck on its update screen after a transfer stopped, this ends the update; " +
                    "it restarts with the firmware it had.",
                style = MaterialTheme.typography.bodySmall,
            )
            OutlinedButton(onClick = onCancelUpdate, enabled = status.connection == ConnectionState.READY && !status.updating) {
                Text("End a stuck update")
            }
        }
        Text(
            "Details and safety notes: firmware/dumper/README.md and firmware/retrowatch/README.md in the project.",
            style = MaterialTheme.typography.bodySmall,
        )
    }
}

@Composable
private fun TransferSection(transfer: Transfer) {
    Section(title = "Sending", icon = R.drawable.ic_update) {
        if (transfer.total > 0) {
            LinearProgressIndicator(progress = { transfer.sent.toFloat() / transfer.total }, modifier = Modifier.fillMaxWidth())
            Text("${transfer.sent} of ${transfer.total} packets")
        }
        transfer.message?.let { Text(it) }
    }
}

@Composable
private fun SendImageSection(title: String, intro: String, status: WatchStatus, state: FirmwareUiState, viewModel: FirmwareViewModel) {
    val context = LocalContext.current
    var confirming by remember { mutableStateOf<ChosenImage?>(null) }
    val pickFile = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { uri: Uri? ->
        if (uri != null) viewModel.chooseImage(uri, displayName(context, uri))
    }
    val checks = viewModel.sendChecks(status, state)

    Section(title = title, icon = R.drawable.ic_update) {
        Text(intro)
        ProjectImagesPicker(state.projectImages, viewModel)
        OutlinedButton(onClick = { pickFile.launch(arrayOf("*/*")) }) { Text("Or choose an image file") }
        state.chosen?.let { chosen ->
            InfoRow("File", chosen.name)
            chosen.image?.let { InfoRow("Size", "${it.size} bytes") }
            chosen.problem?.let { Text(it, color = MaterialTheme.colorScheme.error) }
        }
        checks.forEach { check ->
            val mark = when {
                check.passed -> "✓  "
                check.required -> "✗  "
                else -> "!  "
            }
            val colour = if (check.passed || !check.required) Color.Unspecified else MaterialTheme.colorScheme.error
            Text(mark + check.label, color = colour)
        }
        Button(onClick = { confirming = state.chosen }, enabled = checks.allowSend()) { Text("Send to the watch") }
    }

    confirming?.let { chosen ->
        ConfirmSendDialog(
            imageName = chosen.name,
            onConfirm = {
                confirming = null
                viewModel.sendImage(chosen)
            },
            onDismiss = { confirming = null },
        )
    }
}

/** The images the project publishes on GitHub: RetroWatch, the stock firmware and the dumper. */
@Composable
private fun ProjectImagesPicker(images: ProjectImages, viewModel: FirmwareViewModel) {
    Text("From the project on GitHub", style = MaterialTheme.typography.titleSmall)
    when {
        images.loading -> Text("Reading the list…", style = MaterialTheme.typography.bodySmall)
        images.entries.isEmpty() -> {
            images.error?.let { Text(it, color = MaterialTheme.colorScheme.error) }
            OutlinedButton(onClick = viewModel::loadProjectImages) { Text("Try again") }
        }
        else -> {
            images.entries.forEach { entry ->
                Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                    Column(Modifier.weight(1f)) {
                        Text(entry.label)
                        Text("%.1f KB".format(entry.size / 1024.0), style = MaterialTheme.typography.bodySmall)
                    }
                    OutlinedButton(onClick = { viewModel.downloadProjectImage(entry) }, enabled = images.downloading == null) {
                        Text(if (images.downloading == entry) "Downloading…" else "Use")
                    }
                }
            }
            images.error?.let { Text(it, color = MaterialTheme.colorScheme.error) }
        }
    }
}

@Composable
private fun ConfirmSendDialog(imageName: String, onConfirm: () -> Unit, onDismiss: () -> Unit) {
    var onCharger by rememberSaveable { mutableStateOf(false) }
    var understood by rememberSaveable { mutableStateOf(false) }

    AlertDialog(
        onDismissRequest = onDismiss,
        title = { Text("Replace the watch's firmware?") },
        text = {
            Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
                Text(imageName, style = MaterialTheme.typography.titleSmall)
                Text(
                    "The watch checks the whole image before it switches; if anything is off it keeps the firmware " +
                        "it has. A new image of ours starts on trial: the next restart goes back to the firmware " +
                        "before it, unless you keep it here. Keep the phone near the watch until it has restarted.",
                )
                CheckRow("The watch is on its charger", onCharger) { onCharger = it }
                CheckRow("I understand the risk", understood) { understood = it }
            }
        },
        confirmButton = {
            TextButton(onClick = onConfirm, enabled = onCharger && understood) { Text("Send") }
        },
        dismissButton = { TextButton(onClick = onDismiss) { Text("Cancel") } },
    )
}

@Composable
private fun CheckRow(label: String, checked: Boolean, onChange: (Boolean) -> Unit) {
    Row(verticalAlignment = Alignment.CenterVertically) {
        Checkbox(checked = checked, onCheckedChange = onChange)
        Text(label)
    }
}

@Composable
private fun DumperStatusSection(status: DumperReply.Status?, viewModel: FirmwareViewModel) {
    Section(title = "Dumper", icon = R.drawable.ic_connection) {
        if (status == null) {
            Text("Asking the watch how the restore went…")
        } else {
            RestoreRows(status)
            when (status.state) {
                RestoreState.DONE -> Text(
                    "The stock firmware starts again the next time the watch restarts: from here, " +
                        "or by itself 10 minutes after the app disconnects.",
                )
                RestoreState.FAILED -> StuckText()
                else -> Unit
            }
        }
        Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
            OutlinedButton(onClick = viewModel::refreshStatus) { Text("Refresh") }
            Button(onClick = viewModel::restartWatch, enabled = status?.state == RestoreState.DONE) { Text("Back to stock") }
        }
    }
}

/** RetroWatch's state: on trial, kept or stuck, with the buttons that change it. */
@Composable
private fun RetroWatchSection(status: DumperReply.Status?, viewModel: FirmwareViewModel) {
    var confirmingKeep by remember { mutableStateOf(false) }
    var confirmingBack by remember { mutableStateOf(false) }

    Section(title = "RetroWatch", icon = R.drawable.ic_connection) {
        if (status == null) {
            Text("Asking RetroWatch how it started…")
        } else {
            RestoreRows(status)
            when (status.state) {
                RestoreState.DONE -> Text(
                    "On trial: the firmware before it starts again the next time the watch restarts, from here or " +
                        "by holding the watch's button for 10 s. Keep it to make it the firmware that starts, and " +
                        "to send it updates. Check that the watch stays connected first.",
                )
                RestoreState.KEPT -> Text(
                    if (status.canGoBack) {
                        "Kept: RetroWatch starts after every restart. The firmware before it is still on the " +
                            "watch; go back to it from here or by holding the watch's button for 10 s."
                    } else {
                        "Kept: RetroWatch starts after every restart. The other bank was freed for an update, so " +
                            "there's nothing to go back to; send another image instead."
                    },
                )
                RestoreState.FAILED -> StuckText()
                else -> Unit
            }
        }
        Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
            OutlinedButton(onClick = viewModel::refreshStatus) { Text("Refresh") }
            if (status?.onTrial == true) {
                Button(onClick = { confirmingKeep = true }) { Text("Keep RetroWatch") }
            }
            OutlinedButton(onClick = { confirmingBack = true }, enabled = status?.canGoBack == true) { Text("Go back") }
        }
    }

    if (confirmingKeep) {
        AlertDialog(
            onDismissRequest = { confirmingKeep = false },
            title = { Text("Keep RetroWatch?") },
            text = {
                Text(
                    "RetroWatch becomes the firmware that starts after every restart. The firmware before it " +
                        "stays on the watch, and you can go back to it from here or with the button. Keep it " +
                        "only once it has stayed connected for a while: if its Bluetooth breaks later, the " +
                        "button is the only way back.",
                )
            },
            confirmButton = {
                TextButton(onClick = { confirmingKeep = false; viewModel.keepRetroWatch() }) { Text("Keep") }
            },
            dismissButton = { TextButton(onClick = { confirmingKeep = false }) { Text("Cancel") } },
        )
    }
    if (confirmingBack) {
        AlertDialog(
            onDismissRequest = { confirmingBack = false },
            title = { Text("Go back?") },
            text = {
                Text(
                    if (status?.onTrial == true) {
                        "The watch restarts into the firmware it had before RetroWatch."
                    } else {
                        "The watch puts the firmware it had before RetroWatch back in charge and restarts into " +
                            "it. RetroWatch stays in its bank until something else is sent."
                    },
                )
            },
            confirmButton = {
                TextButton(onClick = {
                    confirmingBack = false
                    if (status?.onTrial == true) viewModel.restartWatch() else viewModel.goBack()
                }) { Text("Go back") }
            },
            dismissButton = { TextButton(onClick = { confirmingBack = false }) { Text("Cancel") } },
        )
    }
}

@Composable
private fun RestoreRows(status: DumperReply.Status) {
    InfoRow("State", status.state.label)
    if (status.error != RestoreError.OK) InfoRow("Stopped because", status.error.label)
    if (status.resumed) InfoRow("Resumed", "finished an interrupted earlier run")
    InfoRow("Running from", "0x%06X".format(status.ownBank))
    if (status.banksKnown) {
        InfoRow("Previous firmware at", "0x%06X, %d bytes".format(status.stockBank, status.stockSize))
    }
    InfoRow("Takes updates", if (status.updateAllowed) "yes" else "no")
}

@Composable
private fun StuckText() {
    Text(
        "The firmware before it can't start yet. Don't restart the watch: it would come back in the same " +
            "state. Send a rescue image below.",
        color = MaterialTheme.colorScheme.error,
    )
}

@Composable
private fun FlashBackupSection(state: FirmwareUiState, viewModel: FirmwareViewModel) {
    val dump = state.dump
    val save = rememberLauncherForActivityResult(ActivityResultContracts.CreateDocument("application/octet-stream")) { uri ->
        if (uri != null) viewModel.saveDumpTo(uri)
    }

    Section(title = "Back up the flash", icon = R.drawable.ic_export) {
        val size = state.chipIds?.flashSize
        Text("Reads all ${(size ?: 512 * 1024) / 1024} KB, checking each 4 KB against the dumper's own CRC. " +
            "The copy holds the vendor's firmware: keep it private.")
        if (dump.running || dump.read > 0) {
            LinearProgressIndicator(progress = { if (dump.total > 0) dump.read.toFloat() / dump.total else 0f }, modifier = Modifier.fillMaxWidth())
            Text("${dump.read / 1024} of ${dump.total / 1024} KB")
        }
        dump.error?.let { Text(it, color = MaterialTheme.colorScheme.error) }
        dump.file?.let { InfoRow("Kept in the app as", it.name) }
        dump.sha256?.let { Text("SHA-256 $it", style = MaterialTheme.typography.bodySmall, fontFamily = FontFamily.Monospace) }
        Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
            Button(onClick = viewModel::dumpFlash, enabled = !dump.running) { Text(if (dump.file == null) "Read the flash" else "Read again") }
            if (dump.file != null) {
                OutlinedButton(onClick = { save.launch(FirmwareViewModel.suggestedDumpName()) }) { Text("Save a copy") }
            }
        }
    }
}

@Composable
private fun ChipSection(ids: DumperReply.ChipIds?, onRead: () -> Unit) {
    Section(title = "Chip", icon = R.drawable.ic_about) {
        if (ids != null) {
            InfoRow("Chip ID", "0x%04X".format(ids.chipId))
            InfoRow("Flash ID", "%06X".format(ids.flashId) + (ids.flashSize?.let { " (${it / 1024} KB)" } ?: ""))
            Text("Flash unique ID ${ids.flashUniqueId}", style = MaterialTheme.typography.bodySmall, fontFamily = FontFamily.Monospace)
        }
        OutlinedButton(onClick = onRead) { Text("Read IDs") }
    }
}

@Composable
private fun PinsSection(state: FirmwareUiState, viewModel: FirmwareViewModel) {
    Section(title = "Pins", icon = R.drawable.ic_try_it) {
        Text("A snapshot of every pin, and a watch that lists each change: press the buttons and see which pins move. " +
            "Read-only; PC7 is the debug pin.")
        state.pins?.let { pins ->
            Text(
                pinTable(pins),
                style = MaterialTheme.typography.bodySmall,
                fontFamily = FontFamily.Monospace,
            )
        }
        OutlinedButton(onClick = viewModel::readPins) { Text("Read pins") }
        SwitchRow("Watch for changes", state.watchingPins, viewModel::setPinWatch)
        state.pinChanges.forEach { Text(it, style = MaterialTheme.typography.bodySmall, fontFamily = FontFamily.Monospace) }
    }
}

/** One row per port, bit 7 on the left: input level, input enabled, output on, latch, GPIO. */
private fun pinTable(pins: DumperReply.Pins): String {
    fun bits(value: Int) = (7 downTo 0).joinToString("") { if (value shr it and 1 == 1) "1" else "0" }
    val header = "     in       in-en    out-on   latch    gpio"
    val rows = pins.ports.mapIndexed { index, port ->
        "P${'A' + index}   " + listOf(port.input, port.inputEnabled, port.outputDisabled.inv() and 0xFF, port.outputLatch, port.gpioFunction)
            .joinToString(" ") { bits(it) }
    }
    return (listOf(header) + rows).joinToString("\n")
}

@Composable
private fun I2cSection(result: String?, viewModel: FirmwareViewModel) {
    var sda by rememberSaveable { mutableStateOf("") }
    var scl by rememberSaveable { mutableStateOf("") }
    var device by rememberSaveable { mutableStateOf("") }
    var register by rememberSaveable { mutableStateOf("") }
    val sdaPin = parsePin(sda)
    val sclPin = parsePin(scl)
    val deviceAddress = device.toIntOrNull(16)?.takeIf { it in 0x08..0x77 }
    val registerAddress = register.toIntOrNull(16)?.takeIf { it in 0..0xFF }

    Section(title = "I²C", icon = R.drawable.ic_try_it) {
        Text("Pins as PA0…PC6. The probe only pulls lines low or lets them go, so it can't fight a chip " +
            "that drives them. Start with the SDA and SCL test pads.")
        Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
            SmallField("SDA", sda, Modifier.weight(1f)) { sda = it }
            SmallField("SCL", scl, Modifier.weight(1f)) { scl = it }
        }
        OutlinedButton(onClick = { viewModel.scanI2c(sdaPin!!, sclPin!!) }, enabled = sdaPin != null && sclPin != null && sdaPin != sclPin) {
            Text("Scan")
        }
        Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
            SmallField("Device (hex)", device, Modifier.weight(1f)) { device = it }
            SmallField("Register (hex)", register, Modifier.weight(1f)) { register = it }
        }
        OutlinedButton(
            onClick = { viewModel.readI2c(sdaPin!!, sclPin!!, deviceAddress!!, registerAddress!!, I2C_READ_LENGTH) },
            enabled = sdaPin != null && sclPin != null && sdaPin != sclPin && deviceAddress != null && registerAddress != null,
        ) { Text("Read $I2C_READ_LENGTH bytes") }
        result?.let { Text(it, fontFamily = FontFamily.Monospace, style = MaterialTheme.typography.bodySmall) }
    }
}

@Composable
private fun AnalogSection(result: String?, onRead: (Int, Int) -> Unit) {
    var start by rememberSaveable { mutableStateOf("00") }
    val startRegister = start.toIntOrNull(16)?.takeIf { it in 0..0xFF }

    Section(title = "Analog registers", icon = R.drawable.ic_try_it) {
        Text("Power and clock set-up, ${DumperCommands.MAX_ANALOG_READ} registers at a time.")
        Row(horizontalArrangement = Arrangement.spacedBy(8.dp), verticalAlignment = Alignment.CenterVertically) {
            SmallField("From (hex)", start, Modifier.width(140.dp)) { start = it }
            OutlinedButton(onClick = { onRead(startRegister!!, DumperCommands.MAX_ANALOG_READ) }, enabled = startRegister != null) { Text("Read") }
        }
        result?.let { Text(it, fontFamily = FontFamily.Monospace, style = MaterialTheme.typography.bodySmall) }
    }
}

@Composable
private fun SmallField(label: String, value: String, modifier: Modifier, onChange: (String) -> Unit) {
    OutlinedTextField(
        value = value,
        onValueChange = { onChange(it.trim().uppercase().take(4)) },
        label = { Text(label) },
        singleLine = true,
        keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Ascii),
        modifier = modifier,
    )
}

/** "PB3" → 11. The debug pin PC7 is left out: the dumper refuses it. */
private fun parsePin(text: String): Int? {
    if (text.length != 3 || text[0] != 'P' || text[1] !in 'A'..'C' || text[2] !in '0'..'7') return null
    val pin = (text[1] - 'A') * 8 + (text[2] - '0')
    return pin.takeIf { it != DumperCommands.SWS_PIN }
}

private fun displayName(context: Context, uri: Uri): String =
    context.contentResolver.query(uri, arrayOf(OpenableColumns.DISPLAY_NAME), null, null, null)?.use { cursor ->
        if (cursor.moveToFirst()) cursor.getString(0) else null
    } ?: uri.lastPathSegment ?: "image"

private const val I2C_READ_LENGTH = 8
