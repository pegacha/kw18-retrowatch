package io.github.pegacha.retrowatch.ui

import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.annotation.DrawableRes
import androidx.compose.animation.Crossfade
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.BoxScope
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.material3.Button
import androidx.compose.material3.CircularProgressIndicator
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Scaffold
import androidx.compose.material3.Text
import androidx.compose.material3.pulltorefresh.PullToRefreshBox
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.unit.dp
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import io.github.pegacha.retrowatch.R
import io.github.pegacha.retrowatch.ble.ConnectionState
import io.github.pegacha.retrowatch.ble.FoundWatch
import io.github.pegacha.retrowatch.data.Permissions
import io.github.pegacha.retrowatch.watch.WatchStatus
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch

/** The tabs on the floating bar. */
private enum class Tab(val label: String, @DrawableRes val icon: Int) {
    TODAY("Today", R.drawable.ic_tab_today),
    WATCH("Watch", R.drawable.ic_tab_watch),
    SETTINGS("Settings", R.drawable.ic_tab_settings),
    PHONE("Phone", R.drawable.ic_tab_phone),
}

/**
 * The app's single screen. Until the app has its permissions and a paired watch it shows
 * the setup step; after that, four tabs on a floating bar.
 */
@Composable
fun MainScreen(viewModel: MainViewModel) {
    val status by viewModel.watchStatus.collectAsStateWithLifecycle()
    val permissions by viewModel.permissions.collectAsStateWithLifecycle()
    var tab by rememberSaveable { mutableStateOf(Tab.TODAY) }
    var choosingNotificationApps by rememberSaveable { mutableStateOf(false) }
    val setupDone = permissions.allGranted && status.savedAddress != null
    val appearance by viewModel.appearance.collectAsStateWithLifecycle()
    var choosingAppearance by rememberSaveable { mutableStateOf(false) }
    var openFirmware by rememberSaveable { mutableStateOf(false) }
    var openCamera by rememberSaveable { mutableStateOf(false) }

    AppBackground(appearance.background, appearance.parallax) {
        if (choosingAppearance) {
            AppearanceScreen(appearance, onChange = viewModel::setAppearance, onBack = { choosingAppearance = false })
            return@AppBackground
        }

        if (openFirmware) {
            FirmwareScreen(onBack = { openFirmware = false })
            return@AppBackground
        }

        if (openCamera) {
            CameraScreen(viewModel, onBack = { openCamera = false })
            return@AppBackground
        }

        if (choosingNotificationApps) {
            val apps by viewModel.notificationAppList.collectAsStateWithLifecycle()
            NotificationAppsScreen(
                apps = apps,
                onForwardedChange = viewModel::setAppForwarded,
                onBack = { choosingNotificationApps = false },
            )
            return@AppBackground
        }

        Scaffold(
            containerColor = Color.Transparent,
            topBar = {
                ScreenHeader(if (setupDone) tab.label else "RetroWatch") {
                    if (setupDone) ConnectionPill(status)
                }
            },
            bottomBar = {
                if (setupDone) {
                    FloatingBar {
                        Tab.entries.forEach { item ->
                            FloatingBarItem(selected = item == tab, label = item.label, icon = item.icon, onClick = { tab = item })
                        }
                    }
                }
            },
        ) { padding ->
            val modifier = Modifier.padding(padding)
            when {
                !permissions.allGranted -> TabContent(modifier) { PermissionsStep(onGranted = viewModel::onResume) }
                status.savedAddress == null -> TabContent(modifier) { PairingStep(viewModel) }
                else -> PullToRefresh(onRefresh = viewModel::refresh, modifier = modifier) {
                    Crossfade(targetState = tab, label = "tab") { shown ->
                        when (shown) {
                            Tab.TODAY -> TodayTab(viewModel, Modifier)
                            Tab.WATCH -> WatchTab(viewModel, Modifier, onOpenCamera = { openCamera = true })
                            Tab.SETTINGS -> SettingsTab(
                                viewModel,
                                Modifier,
                                onOpenAppearance = { choosingAppearance = true },
                                onOpenFirmware = { openFirmware = true },
                            )
                            Tab.PHONE -> PhoneTab(viewModel, Modifier, onChooseNotificationApps = { choosingNotificationApps = true })
                        }
                    }
                }
            }
        }
    }
}

/**
 * Pull down on any tab to refresh. The spinner only acknowledges the gesture; the connection
 * pill and the tabs show what comes of it.
 */
@OptIn(ExperimentalMaterial3Api::class)
@Composable
private fun PullToRefresh(onRefresh: () -> Unit, modifier: Modifier, content: @Composable BoxScope.() -> Unit) {
    var refreshing by remember { mutableStateOf(false) }
    val scope = rememberCoroutineScope()

    PullToRefreshBox(
        isRefreshing = refreshing,
        onRefresh = {
            refreshing = true
            onRefresh()
            scope.launch {
                delay(1_000)
                refreshing = false
            }
        },
        modifier = modifier,
        content = content,
    )
}

/** The connection state and battery, at the top right of every tab. */
@Composable
private fun ConnectionPill(status: WatchStatus) {
    val colors = MaterialTheme.colorScheme
    when (status.connection) {
        ConnectionState.READY -> {
            val battery = status.batteryPercent?.let { if (status.charging) " · $it% ⚡" else " · $it%" }
            StatusPill("Connected" + battery.orEmpty(), dotColor = colors.tertiary)
        }
        ConnectionState.CONNECTING -> StatusPill("Connecting", dotColor = colors.secondary)
        ConnectionState.DISCONNECTED -> StatusPill("Offline", dotColor = colors.error)
        ConnectionState.BLUETOOTH_OFF -> StatusPill("Bluetooth off", dotColor = colors.error)
    }
}

@Composable
private fun PermissionsStep(onGranted: () -> Unit) {
    val launcher = rememberLauncherForActivityResult(ActivityResultContracts.RequestMultiplePermissions()) {
        onGranted()
    }

    Section(title = "Permissions needed", icon = R.drawable.ic_about) {
        Text("RetroWatch needs Bluetooth access to find and talk to your watch, and permission to show a notification while it stays connected.")
        Button(onClick = { launcher.launch(Permissions.all) }) { Text("Grant permissions") }
    }
}

@Composable
private fun PairingStep(viewModel: MainViewModel) {
    val scan by viewModel.scan.collectAsStateWithLifecycle()

    Section(title = "Pair your watch", icon = R.drawable.ic_connection) {
        Text("Wake the watch and make sure no other app is connected to it.")

        Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(12.dp)) {
            Button(onClick = viewModel::startScan, enabled = !scan.isScanning) { Text("Find my watch") }
            if (scan.isScanning) CircularProgressIndicator()
        }

        scan.error?.let { Text(it, color = MaterialTheme.colorScheme.error) }

        scan.foundWatches.forEach { watch: FoundWatch ->
            Text(
                text = "${watch.name}  ·  ${watch.address}  ·  ${watch.signalStrength} dBm",
                modifier = Modifier
                    .fillMaxWidth()
                    .clickable { viewModel.pair(watch) }
                    .padding(vertical = 12.dp),
            )
        }

        if (!scan.isScanning && scan.foundWatches.isEmpty() && scan.error == null) {
            Text("No watch found yet.", style = MaterialTheme.typography.bodySmall)
        }
    }
}
