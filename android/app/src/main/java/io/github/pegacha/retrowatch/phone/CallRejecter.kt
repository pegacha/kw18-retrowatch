package io.github.pegacha.retrowatch.phone

import android.Manifest
import android.content.Context
import android.content.pm.PackageManager
import android.media.AudioManager
import android.os.Build
import android.telecom.TelecomManager
import android.util.Log
import androidx.core.content.ContextCompat

/** Hangs up the ringing phone call when the watch's "reject" key is pressed. */
class CallRejecter(context: Context) {

    private val appContext = context.applicationContext

    fun rejectRingingCall() {
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.P || !canReject(appContext)) {
            Log.i(TAG, "Reject pressed, but hanging up isn't allowed")
            return
        }
        // The watch may still show a call that has been answered on the phone meanwhile, and
        // endCall() would hang that one up.
        if (appContext.getSystemService(AudioManager::class.java).mode != AudioManager.MODE_RINGTONE) {
            Log.i(TAG, "Reject pressed, but nothing is ringing")
            return
        }
        val telecom = appContext.getSystemService(TelecomManager::class.java)
        try {
            // Deprecated for dialer apps, but still how other apps end a call.
            @Suppress("DEPRECATION")
            val ended = telecom.endCall()
            Log.i(TAG, if (ended) "Call rejected" else "No call to reject")
        } catch (e: SecurityException) {
            Log.w(TAG, "Not allowed to end the call", e)
        }
    }

    companion object {
        private const val TAG = "CallRejecter"

        const val PERMISSION = Manifest.permission.ANSWER_PHONE_CALLS

        /** Android 9 is the first to let apps end calls. */
        val isSupported: Boolean = Build.VERSION.SDK_INT >= Build.VERSION_CODES.P

        fun canReject(context: Context): Boolean =
            isSupported && ContextCompat.checkSelfPermission(context, PERMISSION) == PackageManager.PERMISSION_GRANTED
    }
}
