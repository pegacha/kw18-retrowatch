package io.github.pegacha.retrowatch.battery

import java.time.Duration
import java.time.Instant
import java.time.LocalDate
import java.time.ZoneId

/** One battery level the watch reported. */
data class BatteryReading(val time: Instant, val percent: Int, val charging: Boolean)

/** How fast the battery runs down, and when it will be empty at that pace. */
data class BatteryForecast(
    /** Percentage points used per hour while not charging. */
    val drainPerHour: Double,
    /** When the battery reaches 0 %, or null while it is charging. */
    val emptyAt: Instant?,
    /** True if the pace comes from the current discharge, false if from earlier ones. */
    val fromCurrentDischarge: Boolean,
) {
    /** How long a full charge lasts at this pace. */
    val fullChargeLasts: Duration get() = Duration.ofSeconds((100 / drainPerHour * 3600).toLong())
}

/** What one day looked like: how much was used, and whether the watch was charged. */
data class BatteryDay(val date: LocalDate, val usedPercent: Int?, val charged: Boolean)

/** Turns battery readings into a forecast and daily totals. Pure, so it can be unit-tested. */
object BatteryAnalysis {

    /** A discharge shorter than this, or with less of a drop, is too noisy to measure a pace from. */
    private const val MIN_HOURS = 1.0
    private const val MIN_DROP = 2

    /** The level the watch reports wavers by a percent or two: a smaller rise isn't charging. */
    private const val CHARGING_RISE = 3

    /**
     * For each reading, whether the watch was charging up to it. A clear rise in percent
     * counts too, because the watch doesn't always report that it is charging.
     */
    fun charging(readings: List<BatteryReading>): List<Boolean> {
        var previous = readings.firstOrNull() ?: return emptyList()
        var wasCharging = false
        var lowest = previous.percent  // since it was last charged
        return readings.map { reading ->
            val rose = reading.percent >= lowest + CHARGING_RISE || (wasCharging && reading.percent > previous.percent)
            wasCharging = reading.charging || rose
            lowest = if (wasCharging) reading.percent else minOf(lowest, reading.percent)
            previous = reading
            wasCharging
        }
    }

    /** When the watch was last seen charging, or null. */
    fun lastCharged(readings: List<BatteryReading>): Instant? {
        val latest = charging(readings).lastIndexOf(true)
        return readings.getOrNull(latest)?.time
    }

    /** Splits readings into stretches without charging, oldest first. */
    fun discharges(readings: List<BatteryReading>): List<List<BatteryReading>> {
        val stretches = mutableListOf<List<BatteryReading>>()
        var current = mutableListOf<BatteryReading>()
        for ((reading, charging) in readings.zip(charging(readings))) {
            if (charging) {
                if (current.isNotEmpty()) stretches += current
                current = mutableListOf()
            }
            if (!reading.charging) current += reading
        }
        if (current.isNotEmpty()) stretches += current
        return stretches
    }

    fun forecast(readings: List<BatteryReading>): BatteryForecast? {
        val latest = readings.lastOrNull() ?: return null
        val stretches = discharges(readings).filter(::isMeasurable)
        val current = stretches.lastOrNull()?.takeIf { it.last() == latest }

        val pace = current?.let(::fittedDrainPerHour)?.takeIf { it > 0 } ?: typicalDrainPerHour(stretches) ?: return null
        val emptyAt = if (latest.charging) null else latest.time.plusSeconds((latest.percent / pace * 3600).toLong())
        return BatteryForecast(pace, emptyAt, fromCurrentDischarge = current != null)
    }

    /** The last [days] days, newest first. A day without readings has a null [BatteryDay.usedPercent]. */
    fun days(readings: List<BatteryReading>, days: Int, zone: ZoneId, today: LocalDate): List<BatteryDay> {
        val used = mutableMapOf<LocalDate, Int>()
        val charged = mutableSetOf<LocalDate>()
        var lowest = readings.firstOrNull()?.percent ?: 0  // since it was last charged
        for ((reading, charging) in readings.zip(charging(readings))) {
            val date = reading.time.atZone(zone).toLocalDate()
            used[date] = used.getOrDefault(date, 0) + maxOf(lowest - reading.percent, 0)
            if (charging) {
                charged += date
                lowest = reading.percent
            }
            lowest = minOf(lowest, reading.percent)
        }

        return (0 until days).map { daysAgo ->
            val date = today.minusDays(daysAgo.toLong())
            BatteryDay(date, used[date], date in charged)
        }
    }

    private fun isMeasurable(stretch: List<BatteryReading>): Boolean =
        stretch.size >= 2 && hoursBetween(stretch.first(), stretch.last()) >= MIN_HOURS &&
            stretch.first().percent - stretch.last().percent >= MIN_DROP

    /** Least-squares slope of percent over time, as a positive drain. */
    private fun fittedDrainPerHour(stretch: List<BatteryReading>): Double {
        val start = stretch.first()
        val hours = stretch.map { hoursBetween(start, it) }
        val meanHours = hours.average()
        val meanPercent = stretch.map { it.percent.toDouble() }.average()
        var covariance = 0.0
        var variance = 0.0
        stretch.forEachIndexed { index, reading ->
            covariance += (hours[index] - meanHours) * (reading.percent - meanPercent)
            variance += (hours[index] - meanHours) * (hours[index] - meanHours)
        }
        return -covariance / variance
    }

    /** Total drop over total time across earlier discharges, so long ones count for more. */
    private fun typicalDrainPerHour(stretches: List<List<BatteryReading>>): Double? {
        if (stretches.isEmpty()) return null
        val drop = stretches.sumOf { it.first().percent - it.last().percent }
        val hours = stretches.sumOf { hoursBetween(it.first(), it.last()) }
        return drop / hours
    }

    private fun hoursBetween(from: BatteryReading, to: BatteryReading): Double =
        Duration.between(from.time, to.time).toMinutes() / 60.0
}
