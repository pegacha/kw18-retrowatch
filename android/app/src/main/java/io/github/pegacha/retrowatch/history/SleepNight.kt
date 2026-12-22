package io.github.pegacha.retrowatch.history

import io.github.pegacha.retrowatch.protocol.SleepState
import java.time.Instant
import java.time.LocalDate
import java.time.LocalDateTime
import java.time.LocalTime
import java.time.ZoneId

/** A run of minutes in the same sleep state. */
data class SleepStage(val start: Instant, val end: Instant, val state: SleepState)

/** Nights, from 18:00 to 14:00, out of the watch's minutes. Pure, so it can be unit-tested. */
object SleepNight {
    private val EVENING: LocalTime = LocalTime.of(18, 0)
    private val AFTERNOON: LocalTime = LocalTime.of(14, 0)
    private const val MINUTE_SECONDS = 60L

    /** The morning of the night [time] belongs to, or null in the afternoon. */
    fun morningOf(time: LocalDateTime): LocalDate? = when {
        time.toLocalTime() >= EVENING -> time.toLocalDate().plusDays(1)
        time.toLocalTime() < AFTERNOON -> time.toLocalDate()
        else -> null
    }

    /**
     * The stages of one night, in order and never overlapping. The watch keeps local time: on the
     * night summer time starts, an hour of its minutes may be ones that never were, and those are
     * left out; when it ends, an hour comes twice and the watch keeps only one of them.
     */
    fun stages(minutes: List<Pair<LocalDateTime, SleepState>>, zone: ZoneId): List<SleepStage> {
        val stages = mutableListOf<SleepStage>()
        for ((time, state) in minutes) {
            if (zone.rules.getValidOffsets(time).isEmpty()) continue
            val start = time.atZone(zone).toInstant()
            val end = start.plusSeconds(MINUTE_SECONDS)
            val last = stages.lastOrNull()
            when {
                last == null || start > last.end || (start == last.end && state != last.state) -> stages += SleepStage(start, end, state)
                start == last.end -> stages[stages.lastIndex] = last.copy(end = end)
                else -> Unit  // a minute seen twice
            }
        }
        return stages
    }
}
