package io.github.pegacha.retrowatch.service

import android.app.Notification
import android.app.NotificationChannel
import android.app.NotificationManager
import android.app.PendingIntent
import android.app.Service
import android.content.Context
import android.content.Intent
import android.content.pm.ServiceInfo
import android.os.IBinder
import android.util.Log
import androidx.core.app.NotificationCompat
import androidx.core.app.ServiceCompat
import androidx.core.content.ContextCompat
import io.github.pegacha.retrowatch.R
import io.github.pegacha.retrowatch.RetroWatchApplication
import io.github.pegacha.retrowatch.ble.ConnectionState
import io.github.pegacha.retrowatch.data.Permissions
import io.github.pegacha.retrowatch.ui.MainActivity
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.cancel
import kotlinx.coroutines.flow.distinctUntilChanged
import kotlinx.coroutines.flow.map
import kotlinx.coroutines.launch

/**
 * Foreground service that keeps the app alive so the watch stays connected
 * and notifications can be forwarded while the app is in the background.
 */
class WatchService : Service() {

    private val scope = CoroutineScope(Job() + Dispatchers.Main)
    private val watchManager get() = (application as RetroWatchApplication).watchManager

    override fun onCreate() {
        super.onCreate()
        createNotificationChannel()
        try {
            ServiceCompat.startForeground(
                this,
                NOTIFICATION_ID,
                buildNotification(connected = false),
                ServiceInfo.FOREGROUND_SERVICE_TYPE_CONNECTED_DEVICE,
            )
        } catch (e: SecurityException) {
            // Android restarted the service after the Bluetooth permission was taken away.
            Log.w(TAG, "Not allowed to run", e)
            stopSelf()
            return
        }

        scope.launch {
            watchManager.status
                .map { it.connection == ConnectionState.READY }
                .distinctUntilChanged()
                .collect { connected -> updateNotification(connected) }
        }
    }

    override fun onStartCommand(intent: Intent?, flags: Int, startId: Int): Int {
        if (Permissions.hasBluetooth(this)) watchManager.connectToSavedWatch()
        return START_STICKY
    }

    override fun onDestroy() {
        scope.cancel()
        super.onDestroy()
    }

    override fun onBind(intent: Intent?): IBinder? = null

    private fun createNotificationChannel() {
        val channel = NotificationChannel(
            CHANNEL_ID,
            getString(R.string.service_channel_name),
            NotificationManager.IMPORTANCE_LOW,
        )
        getSystemService(NotificationManager::class.java).createNotificationChannel(channel)
    }

    private fun buildNotification(connected: Boolean): Notification {
        val openApp = PendingIntent.getActivity(
            this,
            0,
            Intent(this, MainActivity::class.java),
            PendingIntent.FLAG_IMMUTABLE,
        )
        val text = if (connected) R.string.service_notification_connected else R.string.service_notification_waiting

        return NotificationCompat.Builder(this, CHANNEL_ID)
            .setSmallIcon(R.drawable.ic_tab_watch)
            .setContentTitle(getString(R.string.service_notification_title))
            .setContentText(getString(text))
            .setContentIntent(openApp)
            .setOngoing(true)
            .build()
    }

    private fun updateNotification(connected: Boolean) {
        getSystemService(NotificationManager::class.java)
            .notify(NOTIFICATION_ID, buildNotification(connected))
    }

    companion object {
        private const val TAG = "WatchService"
        private const val CHANNEL_ID = "watch_connection"
        private const val NOTIFICATION_ID = 1

        /** Does nothing without the Bluetooth permission: Android wouldn't let it run. */
        fun start(context: Context) {
            if (!Permissions.hasBluetooth(context)) return
            ContextCompat.startForegroundService(context, Intent(context, WatchService::class.java))
        }

        fun stop(context: Context) {
            context.stopService(Intent(context, WatchService::class.java))
        }
    }
}
