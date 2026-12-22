package io.github.pegacha.retrowatch.notifications

import android.app.Notification
import android.app.NotificationManager
import android.os.SystemClock
import android.os.Build
import android.provider.Telephony
import android.service.notification.NotificationListenerService
import android.service.notification.NotificationListenerService.Ranking
import android.service.notification.StatusBarNotification
import io.github.pegacha.retrowatch.RetroWatchApplication
import io.github.pegacha.retrowatch.protocol.NotificationType
import io.github.pegacha.retrowatch.protocol.WatchText

/**
 * Receives the phone's notifications (once the user grants notification access in
 * system settings) and forwards them to the watch.
 */
class NotificationForwarder : NotificationListenerService() {

    private val watchManager get() = (application as RetroWatchApplication).watchManager
    private val notificationApps get() = (application as RetroWatchApplication).notificationApps
    private val phoneOptions get() = (application as RetroWatchApplication).phoneOptionsStore.options.value

    /** Last text forwarded per notification, so updates that don't change the text aren't re-sent. */
    private val lastForwardedText = mutableMapOf<String, String>()

    /** When each app's text was last forwarded, so one posted again and again buzzes once. */
    private val recentlyForwarded = mutableMapOf<String, Long>()

    override fun onNotificationPosted(notification: StatusBarNotification) {
        if (!shouldForward(notification)) return
        notificationApps.recordSeen(notification.packageName)
        if (!notificationApps.isForwarded(notification.packageName)) return

        val text = formatText(notification.notification) ?: return
        if (lastForwardedText[notification.key] == text) return
        lastForwardedText[notification.key] = text
        if (!isCall(notification) && sentRecently(notification.packageName, text)) return

        watchManager.sendNotification(typeFor(notification), text)
    }

    override fun onNotificationRemoved(notification: StatusBarNotification) {
        lastForwardedText.remove(notification.key)
    }

    private fun shouldForward(notification: StatusBarNotification): Boolean {
        val isGroupSummary = (notification.notification.flags and Notification.FLAG_GROUP_SUMMARY) != 0
        if (notification.packageName == packageName || isGroupSummary) return false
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

    /** True if this app sent the same text within [REPEAT_WINDOW_MS]; otherwise notes it as sent now. */
    private fun sentRecently(packageName: String, text: String): Boolean {
        val now = SystemClock.elapsedRealtime()
        recentlyForwarded.values.removeAll { now - it > REPEAT_WINDOW_MS }
        val key = "$packageName\n$text"
        if (key in recentlyForwarded) return true
        recentlyForwarded[key] = now
        return false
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
        const val REPEAT_WINDOW_MS = 15 * 60 * 1000L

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
