package io.github.pegacha.retrowatch.ui

import androidx.activity.compose.BackHandler
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Scaffold
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.unit.dp
import io.github.pegacha.retrowatch.notifications.NotificationApp

/** One switch per app that has posted notifications. Changes apply straight away. */
@Composable
fun NotificationAppsScreen(
    apps: List<NotificationApp>,
    onForwardedChange: (packageName: String, forwarded: Boolean) -> Unit,
    onBack: () -> Unit,
) {
    BackHandler(onBack = onBack)

    Scaffold(
        containerColor = Color.Transparent,
        topBar = {
            ScreenHeader("Apps on the watch") {
                TextButton(onClick = onBack) { Text("Back") }
            }
        },
    ) { padding ->
        LazyColumn(
            modifier = Modifier
                .fillMaxSize()
                .padding(padding)
                .padding(horizontal = 16.dp),
        ) {
            item {
                Text(
                    "Apps appear here after their first notification. Turn one off to keep its notifications on the phone only.",
                    style = MaterialTheme.typography.bodySmall,
                    modifier = Modifier.padding(vertical = 8.dp),
                )
            }
            items(apps, key = { it.packageName }) { app ->
                SwitchRow(app.label, app.forwarded) { onForwardedChange(app.packageName, it) }
            }
        }
    }
}
