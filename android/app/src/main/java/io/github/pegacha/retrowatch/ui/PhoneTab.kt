package io.github.pegacha.retrowatch.ui

import android.content.Intent
import android.net.Uri
import android.provider.Settings
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.material3.Button
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.health.connect.client.PermissionController
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import io.github.pegacha.retrowatch.R
import io.github.pegacha.retrowatch.health.HealthConnectExport
import io.github.pegacha.retrowatch.health.HealthConnectState
import io.github.pegacha.retrowatch.phone.CallRejecter
import io.github.pegacha.retrowatch.phone.PhoneOptions
import java.time.LocalDate
import java.time.format.DateTimeFormatter

/** What RetroWatch does on the phone: notifications, calls, alerts, Health Connect and exports. */
@Composable
fun PhoneTab(viewModel: MainViewModel, modifier: Modifier, onChooseNotificationApps: () -> Unit) {
    val permissions by viewModel.permissions.collectAsStateWithLifecycle()
    val healthConnect by viewModel.healthConnect.collectAsStateWithLifecycle()
    val options by viewModel.phoneOptions.collectAsStateWithLifecycle()

    TabContent(modifier) {
        NotificationsSection(permissions.notificationAccess, options, viewModel::setPhoneOptions, onChooseNotificationApps)
        CallsSection(options, permissions.rejectCalls, viewModel::setPhoneOptions, onPermissionsChanged = viewModel::onResume)
        Section(title = "Battery", icon = R.drawable.ic_battery) {
            SwitchRow("Notify me when the watch battery is low", options.lowBatteryAlert) {
                viewModel.setPhoneOptions(options.copy(lowBatteryAlert = it))
            }
        }
        HealthConnectSection(healthConnect, onPermissionsChanged = viewModel::onResume)
        ExportSection(viewModel::exportHistory)
    }
}

@Composable
private fun NotificationsSection(
    granted: Boolean,
    options: PhoneOptions,
    onOptionsChange: (PhoneOptions) -> Unit,
    onChooseApps: () -> Unit,
) {
    val context = LocalContext.current

    Section(title = "Notifications", icon = R.drawable.ic_notifications) {
        if (granted) {
            Text("On. New phone notifications are sent to the watch.")
            OutlinedButton(onClick = onChooseApps) { Text("Choose apps") }
            SwitchRow("Follow the phone's Do Not Disturb", options.followDoNotDisturb) {
                onOptionsChange(options.copy(followDoNotDisturb = it))
            }
        } else {
            Text("Off. Allow RetroWatch to read notifications so it can forward them to the watch.")
            Button(onClick = { context.startActivity(Intent(Settings.ACTION_NOTIFICATION_LISTENER_SETTINGS)) }) {
                Text("Open notification access settings")
            }
        }
    }
}

@Composable
private fun HealthConnectSection(healthConnect: HealthConnectState, onPermissionsChanged: () -> Unit) {
    val timeFormat = DateTimeFormatter.ofPattern("HH:mm")
    val requestPermissions = rememberLauncherForActivityResult(
        PermissionController.createRequestPermissionResultContract(),
    ) { onPermissionsChanged() }

    Section(title = "Health Connect", icon = R.drawable.ic_health_connect) {
        when {
            !healthConnect.available -> Text("Health Connect isn't available on this phone.")
            !healthConnect.permitted -> {
                Text("Copy steps, sleep, heart rate, blood pressure and SpO₂ to Health Connect, for other health apps.")
                Button(onClick = { requestPermissions.launch(HealthConnectExport.PERMISSIONS) }) { Text("Connect") }
            }
            else -> {
                Text("On. Watch data is copied after every sync.")
                InfoRow("Last copied", healthConnect.lastExport?.format(timeFormat) ?: "-")
                if (healthConnect.partly) {
                    Text("Some kinds of data aren't allowed, so those are left out.")
                    OutlinedButton(onClick = { requestPermissions.launch(HealthConnectExport.PERMISSIONS) }) { Text("Allow the rest") }
                }
                Text(
                    "To see it in Google Health, open Connections → Partner apps → Sync your favorite health apps there. It reads everything except blood pressure.",
                    style = MaterialTheme.typography.bodySmall,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                )
            }
        }
        healthConnect.error?.let { Text("Last copy failed: $it", style = MaterialTheme.typography.bodySmall) }
    }
}

@Composable
private fun CallsSection(
    options: PhoneOptions,
    canReject: Boolean,
    onOptionsChange: (PhoneOptions) -> Unit,
    onPermissionsChanged: () -> Unit,
) {
    Section(title = "Calls", icon = R.drawable.ic_calls) {
        SwitchRow("Show incoming calls on the watch", options.forwardCalls) {
            onOptionsChange(options.copy(forwardCalls = it))
        }
        Text(
            "Needs notification access. Works for phone calls and for apps that ring like one.",
            style = MaterialTheme.typography.bodySmall,
            color = MaterialTheme.colorScheme.onSurfaceVariant,
        )
        when {
            !CallRejecter.isSupported -> Text("Rejecting calls from the watch needs Android 9 or later.")
            canReject -> Text("The watch's reject key hangs up phone calls.")
            else -> PermissionButton("Allow rejecting calls from the watch", arrayOf(CallRejecter.PERMISSION), onResult = onPermissionsChanged)
        }
    }
}

@Composable
private fun ExportSection(onExport: (Uri, (Boolean) -> Unit) -> Unit) {
    var result by remember { mutableStateOf<String?>(null) }
    val createFile = rememberLauncherForActivityResult(ActivityResultContracts.CreateDocument("text/csv")) { uri ->
        if (uri != null) onExport(uri) { ok -> result = if (ok) "Saved." else "Couldn't save the file." }
    }

    Section(title = "Your data", icon = R.drawable.ic_export) {
        Text("Save everything the watch has recorded as a spreadsheet file (CSV), one row per 15 minutes.")
        OutlinedButton(onClick = { createFile.launch("retrowatch-history-${LocalDate.now()}.csv") }) { Text("Export") }
        result?.let { Text(it, style = MaterialTheme.typography.bodySmall) }
    }
}
