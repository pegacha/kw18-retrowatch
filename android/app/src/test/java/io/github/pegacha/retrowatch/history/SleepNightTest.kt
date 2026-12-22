package io.github.pegacha.retrowatch.history

import io.github.pegacha.retrowatch.protocol.SleepState
import java.time.Duration
import java.time.LocalDate
import java.time.LocalDateTime
import java.time.ZoneId
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class SleepNightTest {

    private val lisbon = ZoneId.of("Europe/Lisbon")

    private fun minutes(from: String, count: Int, state: (Int) -> SleepState) =
        LocalDateTime.parse(from).let { start -> List(count) { start.plusMinutes(it.toLong()) to state(it) } }

    @Test
    fun joinsEqualMinutes() {
        val stages = SleepNight.stages(minutes("2026-12-01T23:50", 30) { if (it < 20) SleepState.LIGHT else SleepState.DEEP }, lisbon)
        assertEquals(listOf(SleepState.LIGHT, SleepState.DEEP), stages.map { it.state })
        assertEquals(listOf(20L, 10L), stages.map { Duration.between(it.start, it.end).toMinutes() })
    }

    @Test
    fun aGapStartsANewStage() {
        val slept = minutes("2026-12-01T23:00", 10) { SleepState.DEEP } + minutes("2026-12-01T23:30", 10) { SleepState.DEEP }
        assertEquals(2, SleepNight.stages(slept, lisbon).size)
    }

    /** Health Connect refuses a session whose stages overlap, and with it everything sent along. */
    @Test
    fun stagesNeverOverlapWhenTheClockChanges() {
        val states = SleepState.entries
        for (start in listOf("2027-03-27T23:00", "2026-10-24T23:00")) {  // Lisbon's clock changes at 01:00 UTC
            val stages = SleepNight.stages(minutes(start, 420) { states[it / 25 % states.size] }, lisbon)
            assertTrue(stages.all { it.start < it.end })
            stages.zipWithNext { before, after -> assertTrue(before.end <= after.start) }
        }
        // 01:00 to 02:00 didn't exist that night.
        val spring = SleepNight.stages(minutes("2027-03-28T00:00", 180) { SleepState.DEEP }, lisbon)
        assertEquals(120L, spring.sumOf { Duration.between(it.start, it.end).toMinutes() })
    }

    @Test
    fun aNightRunsFromEveningToAfternoon() {
        assertEquals(LocalDate.parse("2026-12-02"), SleepNight.morningOf(LocalDateTime.parse("2026-12-01T18:00")))
        assertEquals(LocalDate.parse("2026-12-02"), SleepNight.morningOf(LocalDateTime.parse("2026-12-02T13:45")))
        assertNull(SleepNight.morningOf(LocalDateTime.parse("2026-12-02T14:00")))
    }
}
