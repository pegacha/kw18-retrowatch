package io.github.pegacha.retrowatch.settings

import io.github.pegacha.retrowatch.protocol.Alarm
import java.time.DayOfWeek
import java.time.LocalDateTime
import java.time.LocalTime
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class OnceAlarmsTest {

    private val evening = LocalDateTime.parse("2026-12-01T22:00")
    private val morning = LocalTime.of(7, 0)

    private fun settings(vararg alarms: Alarm) =
        WatchSettings(alarmsSetAt = evening, alarms = List(Alarm.SLOTS) { slot -> alarms.getOrNull(slot) ?: Alarm(slot, false, morning) })

    @Test
    fun aOnceAlarmIsSpentAfterItRings() {
        val settings = settings(Alarm(0, true, morning), Alarm(1, true, morning, days = setOf(DayOfWeek.MONDAY)))
        assertEquals(LocalDateTime.parse("2026-12-02T07:00"), settings.onlyRingOf(settings.alarms[0]))
        assertNull(settings.onlyRingOf(settings.alarms[1]))
        assertTrue(settings.withoutSpentAlarms(LocalDateTime.parse("2026-12-02T06:59")).alarms[0].enabled)
        val after = settings.withoutSpentAlarms(LocalDateTime.parse("2026-12-02T07:01"))
        assertFalse(after.alarms[0].enabled)
        assertTrue(after.alarms[1].enabled)
    }

    @Test
    fun savingSomethingElseDoesNotSetASpentAlarmAgain() {
        val settings = settings(Alarm(0, true, morning))
        val noon = LocalDateTime.parse("2026-12-02T12:00")
        assertFalse(settings.replacedBy(settings.copy(twelveHourClock = true), noon).alarms[0].enabled)
        // Moved to another time, it is set again.
        val moved = settings.copy(alarms = settings.alarms.map { if (it.slot == 0) it.copy(time = LocalTime.of(8, 0)) else it })
        val saved = settings.replacedBy(moved, noon)
        assertEquals(LocalDateTime.parse("2026-12-03T08:00"), saved.onlyRingOf(saved.alarms[0]))
    }

    @Test
    fun savingBeforeItRingsKeepsIt() {
        val settings = settings(Alarm(0, true, morning))
        val saved = settings.replacedBy(settings.copy(twelveHourClock = true), LocalDateTime.parse("2026-12-02T06:00"))
        assertEquals(LocalDateTime.parse("2026-12-02T07:00"), saved.onlyRingOf(saved.alarms[0]))
    }
}
