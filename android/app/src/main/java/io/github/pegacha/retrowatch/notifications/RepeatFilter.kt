package io.github.pegacha.retrowatch.notifications

/**
 * Keeps out what has just been on the watch: apps post a notification again for every small
 * change, and some post the same words over and over. [clock] gives the time in milliseconds.
 */
class RepeatFilter(private val clock: () -> Long) {

    data class Post(
        /** Android's key of the notification: the same one updated keeps it. */
        val key: String,
        val packageName: String,
        val text: String,
        /** When the newest message in it was written, or 0. */
        val messageTime: Long,
        /** A message or a reminder: the same words in another notification are news. */
        val repeatsMatter: Boolean,
    )

    /** What each notification on the phone last said. */
    private val shown = mutableMapOf<String, Pair<String, Long>>()

    /** When each app's text last went to the watch. */
    private val recent = mutableMapOf<Pair<String, String>, Long>()

    /** True if [post] should go to the watch; it's then taken as sent. */
    fun take(post: Post): Boolean {
        val content = post.text to post.messageTime
        if (shown.put(post.key, content) == content) return false

        val now = clock()
        recent.values.removeAll { now - it > REPEAT_WINDOW_MS }
        val words = post.packageName to post.text
        if (!post.repeatsMatter && words in recent) return false
        recent[words] = now
        return true
    }

    /** [post] didn't reach the watch after all. */
    fun forget(post: Post) {
        shown.remove(post.key)
        recent.remove(post.packageName to post.text)
    }

    fun removed(key: String) {
        shown.remove(key)
    }

    private companion object {
        const val REPEAT_WINDOW_MS = 15 * 60 * 1000L
    }
}
