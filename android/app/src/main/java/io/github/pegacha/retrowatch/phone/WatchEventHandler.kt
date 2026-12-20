package io.github.pegacha.retrowatch.phone

import android.content.Context
import android.media.AudioAttributes
import android.media.AudioManager
import android.media.Ringtone
import android.media.RingtoneManager
import android.os.SystemClock
import android.util.Log
import android.view.KeyEvent
import io.github.pegacha.retrowatch.protocol.MusicKey
import io.github.pegacha.retrowatch.protocol.WatchReply
import io.github.pegacha.retrowatch.sleepasandroid.SleepAsAndroidAlarm
import io.github.pegacha.retrowatch.watch.WatchManager
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch

/**
 * Does on the phone what the watch asks for: rings it for "find phone", hangs up a call when
 * "reject" is pressed, and passes the music screen's keys to whatever is playing. The camera keys
 * belong to the camera remote (CameraScreen), which reads them while it's open.
 */
class WatchEventHandler(
    context: Context,
    watchManager: WatchManager,
    private val sleepAsAndroidAlarm: SleepAsAndroidAlarm,
) {

    private val appContext = context.applicationContext
    private val audioManager = appContext.getSystemService(AudioManager::class.java)
    private val scope = CoroutineScope(SupervisorJob() + Dispatchers.Main)

    private val callRejecter = CallRejecter(context)
    private var ringtone: Ringtone? = null
    private var ringTimeout: Job? = null

    init {
        scope.launch {
            watchManager.replies.collect { reply ->
                // While a Sleep as Android alarm rings, the keys snooze or dismiss it instead.
                if (sleepAsAndroidAlarm.handleWatchKey(reply)) return@collect
                when (reply) {
                    is WatchReply.FindPhone -> if (reply.start) startRinging() else stopRinging()
                    is WatchReply.MusicControl -> reply.key?.let(::handleMusicKey)
                    is WatchReply.RejectCall -> callRejecter.rejectRingingCall()
                    is WatchReply.CameraShutter, is WatchReply.CameraMode -> Log.i(TAG, "Camera key: $reply")
                    else -> Unit
                }
            }
        }
    }

    private fun startRinging() {
        if (ringtone?.isPlaying == true) return
        val uri = RingtoneManager.getActualDefaultRingtoneUri(appContext, RingtoneManager.TYPE_ALARM)
            ?: RingtoneManager.getDefaultUri(RingtoneManager.TYPE_RINGTONE)
        ringtone = RingtoneManager.getRingtone(appContext, uri)?.apply {
            // The alarm stream rings even when the phone is on silent.
            audioAttributes = AudioAttributes.Builder().setUsage(AudioAttributes.USAGE_ALARM).build()
            play()
        }
        ringTimeout?.cancel()
        ringTimeout = scope.launch {
            delay(MAX_RING_MS)
            stopRinging()
        }
    }

    private fun stopRinging() {
        ringTimeout?.cancel()
        ringtone?.stop()
        ringtone = null
    }

    private fun handleMusicKey(key: MusicKey) {
        when (key) {
            MusicKey.PLAY -> pressMediaKey(KeyEvent.KEYCODE_MEDIA_PLAY)
            MusicKey.PAUSE -> pressMediaKey(KeyEvent.KEYCODE_MEDIA_PAUSE)
            MusicKey.PREVIOUS -> pressMediaKey(KeyEvent.KEYCODE_MEDIA_PREVIOUS)
            MusicKey.NEXT -> pressMediaKey(KeyEvent.KEYCODE_MEDIA_NEXT)
            MusicKey.VOLUME_UP -> adjustVolume(AudioManager.STREAM_MUSIC, AudioManager.ADJUST_RAISE)
            MusicKey.VOLUME_DOWN -> adjustVolume(AudioManager.STREAM_MUSIC, AudioManager.ADJUST_LOWER)
            MusicKey.CALL_VOLUME_UP -> adjustVolume(AudioManager.STREAM_VOICE_CALL, AudioManager.ADJUST_RAISE)
            MusicKey.CALL_VOLUME_DOWN -> adjustVolume(AudioManager.STREAM_VOICE_CALL, AudioManager.ADJUST_LOWER)
            MusicKey.CAMERA -> Log.i(TAG, "Camera key ignored")
        }
    }

    /** A key press (down and up), delivered to the active media session. */
    private fun pressMediaKey(keyCode: Int) {
        val time = SystemClock.uptimeMillis()
        audioManager.dispatchMediaKeyEvent(KeyEvent(time, time, KeyEvent.ACTION_DOWN, keyCode, 0))
        audioManager.dispatchMediaKeyEvent(KeyEvent(time, time, KeyEvent.ACTION_UP, keyCode, 0))
    }

    private fun adjustVolume(stream: Int, direction: Int) =
        audioManager.adjustStreamVolume(stream, direction, AudioManager.FLAG_SHOW_UI)

    private companion object {
        const val TAG = "WatchEventHandler"
        const val MAX_RING_MS = 30_000L
    }
}
