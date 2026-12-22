package io.github.pegacha.retrowatch.update

import android.app.PendingIntent
import android.content.Context
import android.content.Intent
import android.content.pm.PackageInstaller
import android.os.Build
import java.io.File
import java.net.HttpURLConnection
import java.net.URL
import io.github.pegacha.retrowatch.watch.WatchManager
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.delay
import kotlinx.coroutines.withContext

/**
 * Downloads a release's APK and installs it over the running app.
 *
 * On Android 12+ the install needs no tap when this app is the one that installed itself
 * last time. The first update after an adb install still asks once (see InstallResultReceiver).
 */
class UpdateInstaller(private val context: Context, private val watchManager: WatchManager) {

    suspend fun install(release: Release) {
        val apk = download(release)
        try {
            // Installing ends the app, and a watch update with it: it waits for a transfer to
            // finish, and none starts while the installer gets going.
            watchManager.whenIdle {
                writeSession(apk)
                delay(INSTALL_STARTS_WITHIN_MS)
            }
        } finally {
            apk.delete()
        }
    }

    private suspend fun download(release: Release): File = withContext(Dispatchers.IO) {
        val file = File(context.cacheDir, "update-${release.buildNumber}.apk")
        // GitHub answers with redirects to its file storage; HttpURLConnection follows them.
        val connection = URL(release.apkUrl).openConnection() as HttpURLConnection
        connection.connectTimeout = TIMEOUT_MS
        connection.readTimeout = TIMEOUT_MS
        try {
            connection.inputStream.use { input -> file.outputStream().use { input.copyTo(it) } }
        } finally {
            connection.disconnect()
        }
        file
    }

    private suspend fun writeSession(apk: File) = withContext(Dispatchers.IO) {
        val installer = context.packageManager.packageInstaller
        val params = PackageInstaller.SessionParams(PackageInstaller.SessionParams.MODE_FULL_INSTALL).apply {
            setAppPackageName(context.packageName)
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) {
                setRequireUserAction(PackageInstaller.SessionParams.USER_ACTION_NOT_REQUIRED)
            }
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.UPSIDE_DOWN_CAKE) {
                // Become the app's "update owner", so later updates can skip the prompt.
                setRequestUpdateOwnership(true)
            }
        }

        val sessionId = installer.createSession(params)
        installer.openSession(sessionId).use { session ->
            apk.inputStream().use { input ->
                session.openWrite("base.apk", 0, apk.length()).use { output ->
                    input.copyTo(output)
                    session.fsync(output)
                }
            }
            session.commit(resultIntent(sessionId).intentSender)
        }
    }

    private fun resultIntent(sessionId: Int): PendingIntent = PendingIntent.getBroadcast(
        context,
        sessionId,
        Intent(context, InstallResultReceiver::class.java),
        // Mutable: the installer adds the result to the intent.
        PendingIntent.FLAG_UPDATE_CURRENT or PendingIntent.FLAG_MUTABLE,
    )

    private companion object {
        const val TIMEOUT_MS = 60_000
        const val INSTALL_STARTS_WITHIN_MS = 15_000L
    }
}
