package io.github.pegacha.retrowatch.battery

import java.time.Instant
import java.time.LocalDate
import java.time.ZoneOffset
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class BatteryAnalysisTest {

    private val start = Instant.parse("2026-12-01T00:00:00Z")

    private fun reading(hours: Long, percent: Int, charging: Boolean = false) =
        BatteryReading(start.plusSeconds(hours * 3600), percent, charging)

    @Test
    fun forecastsFromTheCurrentDischarge() {
        // 1 % an hour, now at 80 %.
        val readings = (0..20L).map { reading(it, 100 - it.toInt()) }
        val forecast = BatteryAnalysis.forecast(readings)!!

        assertEquals(1.0, forecast.drainPerHour, 0.001)
        assertEquals(start.plusSeconds(100 * 3600), forecast.emptyAt)
        assertTrue(forecast.fromCurrentDischarge)
        assertEquals(100L, forecast.fullChargeLasts.toHours())
    }

    @Test
    fun usesEarlierDischargesRightAfterCharging() {
        val earlier = listOf(reading(0, 90), reading(10, 70)) // 2 % an hour
        val charging = listOf(reading(11, 80, charging = true), reading(12, 100, charging = true))
        val justOff = listOf(reading(13, 100))
        val forecast = BatteryAnalysis.forecast(earlier + charging + justOff)!!

        assertEquals(2.0, forecast.drainPerHour, 0.001)
        assertFalse(forecast.fromCurrentDischarge)
        assertEquals(start.plusSeconds(63 * 3600), forecast.emptyAt)
    }

    @Test
    fun noEmptyTimeWhileCharging() {
        val readings = listOf(reading(0, 90), reading(10, 70), reading(11, 75, charging = true))
        assertNull(BatteryAnalysis.forecast(readings)!!.emptyAt)
    }

    @Test
    fun noForecastWithoutEnoughData() {
        assertNull(BatteryAnalysis.forecast(listOf(reading(0, 90), reading(0, 89))))
        assertNull(BatteryAnalysis.forecast(emptyList()))
    }

    @Test
    fun aRiseCountsAsCharging() {
        val readings = listOf(reading(0, 50), reading(5, 45), reading(6, 90), reading(10, 85))
        assertEquals(2, BatteryAnalysis.discharges(readings).size)
    }

    @Test
    fun aWaveringLevelIsNotCharging() {
        val readings = (0..20L).map { reading(it, 80 - it.toInt() + if (it % 2 == 0L) 2 else 0) }
        assertEquals(1, BatteryAnalysis.discharges(readings).size)
        assertNull(BatteryAnalysis.lastCharged(readings))
        val day = BatteryAnalysis.days(readings, days = 1, ZoneOffset.UTC, LocalDate.parse("2026-12-01")).single()
        assertFalse(day.charged)
        assertEquals(21, day.usedPercent)  // from 82 down to 61
    }

    @Test
    fun aSlowRiseIsChargingUntilItStops() {
        val readings = listOf(50, 52, 53, 54, 55, 55, 54).mapIndexed { hour, percent -> reading(hour.toLong(), percent) }
        assertEquals(listOf(false, false, true, true, true, false, false), BatteryAnalysis.charging(readings))
        assertEquals(start.plusSeconds(4 * 3600), BatteryAnalysis.lastCharged(readings))
    }

    @Test
    fun sumsUseAndChargingPerDay() {
        val readings = listOf(reading(1, 100), reading(12, 94), reading(25, 90), reading(26, 100), reading(30, 97))
        val days = BatteryAnalysis.days(readings, days = 3, ZoneOffset.UTC, LocalDate.parse("2026-12-02"))

        assertEquals(LocalDate.parse("2026-12-02"), days[0].date)
        assertEquals(7, days[0].usedPercent) // 94→90 and 100→97
        assertTrue(days[0].charged)
        assertEquals(6, days[1].usedPercent)
        assertFalse(days[1].charged)
        assertNull(days[2].usedPercent)
    }
}
