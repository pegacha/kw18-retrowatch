package io.github.pegacha.retrowatch.notifications

import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class RepeatFilterTest {

    private var now = 0L
    private val filter = RepeatFilter { now }

    private fun post(key: String, text: String, messageTime: Long = 0, message: Boolean = false) =
        RepeatFilter.Post(key, "app", text, messageTime, repeatsMatter = message)

    @Test
    fun theSameWordsOverAndOverGoOnce() {
        assertTrue(filter.take(post("1", "Updating sensors")))
        assertFalse(filter.take(post("1", "Updating sensors")))
        filter.removed("1")
        assertFalse(filter.take(post("2", "Updating sensors")))
        now += 16 * 60 * 1000L
        assertTrue(filter.take(post("3", "Updating sensors")))
    }

    @Test
    fun aMessageWithTheSameWordsIsNews() {
        assertTrue(filter.take(post("chat", "Ana: ok", messageTime = 1, message = true)))
        assertFalse(filter.take(post("chat", "Ana: ok", messageTime = 1, message = true)))
        assertTrue(filter.take(post("chat", "Ana: ok", messageTime = 2, message = true)))
        filter.removed("chat")
        assertTrue(filter.take(post("chat", "Ana: ok", message = true)))
    }

    @Test
    fun whatNeverReachedTheWatchIsNoRepeat() {
        val post = post("1", "Parcel delivered")
        assertTrue(filter.take(post))
        filter.forget(post)
        assertTrue(filter.take(post))
    }
}
