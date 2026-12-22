package io.github.pegacha.retrowatch.notifications

import android.app.Notification
import android.app.NotificationManager
import android.os.SystemClock
import android.os.Build
import android.provider.Telephony
import android.service.notification.NotificationListenerService
import android.service.notification.NotificationListenerService.Ranking
import android.service.notification.StatusBarNotification
import androidx.core.app.NotificationCompat
import io.github.pegacha.retrowatch.RetroWatchApplication
import io.github.pegacha.retrowatch.protocol.NotificationType
import io.github.pegacha.retrowatch.protocol.WatchCommands
import io.github.pegacha.retrowatch.protocol.WatchText
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.cancel
import kotlinx.coroutines.launch

/**
 * Receives the phone's notifications (once the user grants notification access in
 * system settings) and forwards them to the watch.
 */
class NotificationForwarder : NotificationListenerService() {

    private val watchManager get() = (application as RetroWatchApplication).watchManager
    private val notificationApps get() = (application as RetroWatchApplication).notificationApps
    private val phoneOptions get() = (application as RetroWatchApplication).phoneOptionsStore.options.value

    private val scope = CoroutineScope(SupervisorJob() + Dispatchers.Main)
    private val filter = RepeatFilter(SystemClock::elapsedRealtime)

    override fun onNotificationPosted(notification: StatusBarNotification) {
        if (notification.packageName == packageName || isGroupSummary(notification)) return
        // Seen, whether it goes on or not: the app's list is where the user looks for it.
        notificationApps.recordSeen(notification.packageName)
        if (!shouldForward(notification) || !notificationApps.isForwarded(notification.packageName)) return

        val text = formatText(notification.notification) ?: return
        val post = RepeatFilter.Post(
            key = notification.key,
            packageName = notification.packageName,
            text = text,
            messageTime = messageTime(notification.notification),
            repeatsMatter = isCall(notification) || notification.notification.category in PERSONAL_CATEGORIES,
        )
        if (!filter.take(post)) return
        scope.launch {
            val sent = watchManager.sendAndWait(WatchCommands.notification(typeFor(notification), text))
            // Not on the watch, so if it's posted again it isn't a repeat.
            if (!sent) filter.forget(post)
        }
    }

    override fun onNotificationRemoved(notification: StatusBarNotification) = filter.removed(notification.key)

    override fun onDestroy() {
        scope.cancel()
        super.onDestroy()
    }

    /** When the newest message in it was written, for telling "ok" and another "ok" apart; 0 if it doesn't say. */
    private fun messageTime(notification: Notification): Long =
        NotificationCompat.MessagingStyle.extractMessagingStyleFromNotification(notification)
            ?.messages?.lastOrNull()?.timestamp ?: 0

    private fun isGroupSummary(notification: StatusBarNotification): Boolean =
        (notification.notification.flags and Notification.FLAG_GROUP_SUMMARY) != 0

    private fun shouldForward(notification: StatusBarNotification): Boolean {
        if (phoneOptions.followDoNotDisturb && !passesDoNotDisturb(notification)) return false
        // A ringing call's notification is "ongoing", like an active call's; only the ringing one goes out.
        if (isCall(notification)) return phoneOptions.forwardCalls && isIncomingCall(notification)
        return !notification.isOngoing && !isBackgroundNotice(notification.notification) && !isSilent(notification)
    }

    /** Progress, a service at work, or a status: "Updating...", "Syncing...", downloads. */
    private fun isBackgroundNotice(notification: Notification): Boolean {
        val extras = notification.extras
        val showsProgress = extras.getInt(Notification.EXTRA_PROGRESS_MAX) > 0 ||
            extras.getBoolean(Notification.EXTRA_PROGRESS_INDETERMINATE)
        return showsProgress || notification.category in BACKGROUND_CATEGORIES
    }

    /** Whether the phone itself shows it without a sound or a buzz (a low or minimum importance channel). */
    private fun isSilent(notification: StatusBarNotification): Boolean {
        val ranking = Ranking()
        val ranked = currentRanking?.getRanking(notification.key, ranking) ?: false
        return ranked && ranking.importance < NotificationManager.IMPORTANCE_DEFAULT
    }

    /** Whether Do Not Disturb, with its exceptions, lets this notification through on the phone. */
    private fun passesDoNotDisturb(notification: StatusBarNotification): Boolean {
        val ranking = Ranking()
        val ranked = currentRanking?.getRanking(notification.key, ranking) ?: false
        return !ranked || ranking.matchesInterruptionFilter()
    }

    private fun isCall(notification: StatusBarNotification): Boolean =
        notification.notification.category == Notification.CATEGORY_CALL

    /** Android 14 says which kind of call it is; before that, only a ringing call shows full screen. */
    private fun isIncomingCall(notification: StatusBarNotification): Boolean {
        val extras = notification.notification.extras
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.UPSIDE_DOWN_CAKE && extras.containsKey(Notification.EXTRA_CALL_TYPE)) {
            return extras.getInt(Notification.EXTRA_CALL_TYPE) == Notification.CallStyle.CALL_TYPE_INCOMING
        }
        return notification.notification.fullScreenIntent != null
    }

    /** "Title: text", which is what the watch shows on its screen. Emoji are removed (no font for them). */
    private fun formatText(notification: Notification): String? {
        val extras = notification.extras
        val title = extras.getCharSequence(Notification.EXTRA_TITLE)
            ?.let { WatchText.removeEmoji(it.toString()) }
        val body = (extras.getCharSequence(Notification.EXTRA_BIG_TEXT) ?: extras.getCharSequence(Notification.EXTRA_TEXT))
            ?.let { WatchText.removeEmoji(it.toString()) }

        return when {
            title.isNullOrEmpty() && body.isNullOrEmpty() -> null
            title.isNullOrEmpty() -> body
            body.isNullOrEmpty() -> title
            else -> "$title: $body"
        }
    }

    private fun typeFor(notification: StatusBarNotification): NotificationType {
        if (isCall(notification)) return NotificationType.CALL
        if (notification.packageName == Telephony.Sms.getDefaultSmsPackage(this)) {
            return NotificationType.SMS
        }
        // Anything else goes out as SMS, which is known to show. The vendor app uses OTHER (100)
        // instead; switch once OTHER is confirmed on this watch.
        return APP_TYPES[notification.packageName] ?: NotificationType.SMS
    }

    private companion object {
        /** From people, or set by the user: the same words again are news. */
        val PERSONAL_CATEGORIES = setOf(
            Notification.CATEGORY_MESSAGE,
            Notification.CATEGORY_REMINDER,
            Notification.CATEGORY_EVENT,
            Notification.CATEGORY_ALARM,
        )

        val BACKGROUND_CATEGORIES = setOf(
            Notification.CATEGORY_PROGRESS,
            Notification.CATEGORY_SERVICE,
            Notification.CATEGORY_STATUS,
            Notification.CATEGORY_TRANSPORT,
        )

        // Package names the vendor app recognises, plus a few obvious ones.
        val APP_TYPES = mapOf(
            "com.whatsapp" to NotificationType.WHATSAPP,
            "com.instagram.android" to NotificationType.INSTAGRAM,
            "com.facebook.katana" to NotificationType.FACEBOOK,
            "com.facebook.orca" to NotificationType.MESSENGER,
            "com.twitter.android" to NotificationType.TWITTER,
            "com.google.android.youtube" to NotificationType.YOUTUBE,
            "com.google.android.gm" to NotificationType.GMAIL,
            "com.tencent.mm" to NotificationType.WECHAT,
            "com.tencent.mobileqq" to NotificationType.QQ,
            "com.tencent.qqlite" to NotificationType.QQ,
            "com.skype.raider" to NotificationType.SKYPE,
            "com.skype.rover" to NotificationType.SKYPE,
            "com.snapchat.android" to NotificationType.SNAPCHAT,
            "com.linkedin.android" to NotificationType.LINKEDIN,
            "jp.naver.line.android" to NotificationType.LINE,
            "com.kakao.talk" to NotificationType.KAKAOTALK,
            "com.zing.zalo" to NotificationType.ZALO,
            "org.telegram.messenger" to NotificationType.TELEGRAM,
            "com.pinterest" to NotificationType.PINTEREST,
            "com.amazon.mShop.android.shopping" to NotificationType.AMAZON,
            "com.vimeo.android.videoapp" to NotificationType.VIMEO,
        )
    }
}
