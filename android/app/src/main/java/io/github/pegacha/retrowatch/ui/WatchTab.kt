package io.github.pegacha.retrowatch.ui

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.Row
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.FilterChip
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.unit.dp
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import io.github.pegacha.retrowatch.R
import io.github.pegacha.retrowatch.battery.BatteryHistory
import io.github.pegacha.retrowatch.ble.ConnectionState
import io.github.pegacha.retrowatch.data.Permissions
import io.github.pegacha.retrowatch.protocol.WeatherCondition
import io.github.pegacha.retrowatch.watch.WatchStatus
import io.github.pegacha.retrowatch.weather.WeatherState
import java.time.Duration
import java.time.Instant
import java.time.LocalDateTime
import java.time.ZoneId
import java.time.format.DateTimeFormatter

/** The watch itself: connection, battery, quick actions and the weather it shows. */
@Composable
fun WatchTab(viewModel: MainViewModel, modifier: Modifier, onOpenCamera: () -> Unit) {
    val status by viewModel.watchStatus.collectAsStateWithLifecycle()
    val permissions by viewModel.permissions.collectAsStateWithLifecycle()
    val weather by viewModel.weather.collectAsStateWithLifecycle()
    val battery by viewModel.battery.collectAsStateWithLifecycle()
    val connected = status.connection == ConnectionState.READY

    TabContent(modifier) {
        StatusSection(status, connected, viewModel::refresh)
        BatterySection(status, battery)
        ActionsSection(connected, viewModel::syncTime, viewModel::findWatch, viewModel::sendTestNotification, onOpenCamera)
        WeatherSection(weather, permissions.location, connected, viewModel::onResume, viewModel::sendWeatherNow)
        RestartSection(connected, viewModel::restartWatch, viewModel::clearWatchData)
        TextButton(onClick = viewModel::forgetWatch) { Text("Forget this watch") }
    }
}

@Composable
private fun StatusSection(status: WatchStatus, connected: Boolean, onRefresh: () -> Unit) {
    val timeFormat = DateTimeFormatter.ofPattern("yyyy-MM-dd HH:mm:ss")

    Section(title = "Connection", icon = R.drawable.ic_connection) {
        InfoRow("Status", connectionLabel(status.connection))
        InfoRow("Firmware", status.deviceInfo?.let { "${it.firmware.label} ${it.firmwareVersion}" } ?: "-")
        InfoRow("Address", status.savedAddress ?: "-")
        InfoRow("Clock set to", status.lastTimeSync?.format(timeFormat) ?: "-")
        OutlinedButton(onClick = onRefresh, enabled = connected) { Text("Refresh") }
    }
}

/** Battery now, when it will run out, a chart of past levels and a week of daily use. */
@OptIn(ExperimentalLayoutApi::class)
@Composable
private fun BatterySection(status: WatchStatus, history: BatteryHistory) {
    var range by rememberSaveable { mutableStateOf(ChartRange.WEEK) }
    val forecast = history.forecast
    val emptyFormat = DateTimeFormatter.ofPattern("EEE d MMM, HH:mm")
    val chargedFormat = DateTimeFormatter.ofPattern("EEE d MMM")
    val dayFormat = DateTimeFormatter.ofPattern("EEE d")

    Section(title = "Battery", icon = R.drawable.ic_battery) {
        val latest = history.readings.lastOrNull()
        val level = status.batteryPercent ?: latest?.percent
        InfoRow("Level", level?.let { if (status.charging) "$it%, charging" else "$it%" } ?: "-")
        when {
            forecast == null -> Text(
                "A forecast appears after a few hours of readings while the watch is connected.",
                style = MaterialTheme.typography.bodySmall,
                color = MaterialTheme.colorScheme.onSurfaceVariant,
            )
            else -> {
                forecast.emptyAt?.let { emptyAt ->
                    val local = emptyAt.atZone(ZoneId.systemDefault())
                    InfoRow("Runs out", "${local.format(emptyFormat)} (${durationLabel(Duration.between(Instant.now(), emptyAt))})")
                }
                InfoRow("Uses", "about %.0f%% a day".format(forecast.drainPerHour * 24))
                InfoRow("A full charge lasts", durationLabel(forecast.fullChargeLasts))
                if (!forecast.fromCurrentDischarge) {
                    Text(
                        "Based on earlier days until this charge has run a while.",
                        style = MaterialTheme.typography.bodySmall,
                        color = MaterialTheme.colorScheme.onSurfaceVariant,
                    )
                }
            }
        }
        lastCharge(history)?.let { InfoRow("Last charged", it.atZone(ZoneId.systemDefault()).format(chargedFormat)) }

        FlowRow(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
            ChartRange.entries.forEach { option ->
                FilterChip(selected = option == range, onClick = { range = option }, label = { Text(option.label) })
            }
        }
        BatteryChart(history.readings, forecast, range)
        Text(
            "Dashed: forecast. Shaded: charging. Tap or drag the chart to read a value.",
            style = MaterialTheme.typography.bodySmall,
            color = MaterialTheme.colorScheme.onSurfaceVariant,
        )

        Text("Last 7 days", style = MaterialTheme.typography.titleSmall)
        history.days.forEach { day ->
            val used = day.usedPercent?.let { "$it% used" } ?: "no readings"
            InfoRow(day.date.format(dayFormat), if (day.charged) "$used, charged" else used)
        }
    }
}

/** When the latest charge ended: the first reading after the last charging or rising one. */
private fun lastCharge(history: BatteryHistory): Instant? =
    history.readings.zipWithNext().lastOrNull { (before, after) -> after.charging || after.percent > before.percent }?.second?.time

/** "3 d 4 h", "5 h 10 min". */
private fun durationLabel(duration: Duration): String = when {
    duration.isNegative -> "overdue"
    duration.toDays() >= 1 -> "${duration.toDays()} d ${duration.toHoursPart()} h"
    else -> "${duration.toHours()} h ${duration.toMinutesPart()} min"
}

@Composable
private fun ActionsSection(
    connected: Boolean,
    onSyncTime: () -> Unit,
    onFindWatch: (Boolean) -> Unit,
    onTestNotification: () -> Unit,
    onOpenCamera: () -> Unit,
) {
    Section(title = "Try it", icon = R.drawable.ic_try_it) {
        Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
            OutlinedButton(onClick = { onFindWatch(true) }, enabled = connected) { Text("Vibrate") }
            OutlinedButton(onClick = { onFindWatch(false) }, enabled = connected) { Text("Stop") }
        }
        OutlinedButton(onClick = onTestNotification, enabled = connected) { Text("Send test notification") }
        OutlinedButton(onClick = onSyncTime, enabled = connected) { Text("Set watch clock to phone time") }
        OutlinedButton(onClick = onOpenCamera, enabled = connected) { Text("Camera remote") }
    }
}

/** Restart, or wipe the settings, messages and history it keeps; each asked twice. */
@Composable
private fun RestartSection(connected: Boolean, onRestart: () -> Unit, onClearData: () -> Unit) {
    var asking by rememberSaveable { mutableStateOf<String?>(null) }

    Section(title = "Restart", icon = R.drawable.ic_connection) {
        Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
            OutlinedButton(onClick = { asking = RESTART }, enabled = connected) { Text("Restart the watch") }
            OutlinedButton(onClick = { asking = CLEAR }, enabled = connected) { Text("Clear its data") }
        }
    }

    asking?.let { what ->
        AlertDialog(
            onDismissRequest = { asking = null },
            title = { Text(if (what == RESTART) "Restart the watch?" else "Clear the watch's data?") },
            text = {
                Text(
                    if (what == RESTART) {
                        "It reconnects by itself in a few seconds."
                    } else {
                        "The watch forgets its settings, messages and step and sleep history, then restarts. " +
                            "The app sends its settings again; history it hasn't synced yet is lost."
                    },
                )
            },
            confirmButton = {
                TextButton(onClick = {
                    if (what == RESTART) onRestart() else onClearData()
                    asking = null
                }) { Text(if (what == RESTART) "Restart" else "Clear") }
            },
            dismissButton = { TextButton(onClick = { asking = null }) { Text("Cancel") } },
        )
    }
}

private const val RESTART = "restart"
private const val CLEAR = "clear"

@Composable
private fun WeatherSection(
    weather: WeatherState,
    locationGranted: Boolean,
    connected: Boolean,
    onLocationGranted: () -> Unit,
    onSendNow: () -> Unit,
) {
    val timeFormat = DateTimeFormatter.ofPattern("HH:mm")
    val dayAndTimeFormat = DateTimeFormatter.ofPattern("EEE d MMM, HH:mm")

    Section(title = "Weather", icon = R.drawable.ic_weather) {
        if (!locationGranted) {
            Text("Allow approximate location so RetroWatch can send the forecast for where you are. It is updated every hour while the watch is connected.")
            PermissionButton("Allow location", Permissions.location, onResult = onLocationGranted)
            return@Section
        }

        val report = weather.lastReport
        InfoRow("Place", weather.place?.city?.ifEmpty { "Unknown town" } ?: "Finding…")
        val now = LocalDateTime.now()
        // A report from hours ago isn't the weather now: it says when it's from.
        val fetched = weather.reportTime?.takeIf { it.isBefore(now.minusHours(CURRENT_WEATHER_HOURS)) }
        val today = fetched == null || fetched.toLocalDate() == now.toLocalDate()
        InfoRow(fetched?.format(if (today) timeFormat else dayAndTimeFormat) ?: "Now", report?.let { "${it.temperatureCelsius}° ${conditionLabel(it.condition)}, ${it.humidityPercent}% humidity" } ?: "-")
        InfoRow(if (today) "Today" else "That day", report?.let { "${it.today.lowCelsius}° to ${it.today.highCelsius}°" } ?: "-")
        InfoRow("Sent to watch", weather.lastSent?.format(timeFormat) ?: "-")
        weather.error?.let { Text("Last update failed: $it", color = MaterialTheme.colorScheme.error) }
        OutlinedButton(onClick = onSendNow, enabled = connected) { Text("Send weather now") }
        weather.creditLine?.let { Text(it, style = MaterialTheme.typography.bodySmall) }
    }
}

private const val CURRENT_WEATHER_HOURS = 2L

private fun conditionLabel(condition: WeatherCondition): String =
    condition.name.lowercase().replace('_', ' ')

private fun connectionLabel(state: ConnectionState): String = when (state) {
    ConnectionState.DISCONNECTED -> "Disconnected"
    ConnectionState.BLUETOOTH_OFF -> "Bluetooth is off"
    ConnectionState.CONNECTING -> "Connecting…"
    ConnectionState.READY -> "Connected"
}
