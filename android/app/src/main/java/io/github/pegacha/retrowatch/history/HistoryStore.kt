package io.github.pegacha.retrowatch.history

import android.content.ContentValues
import android.content.Context
import android.database.Cursor
import android.database.sqlite.SQLiteDatabase
import android.database.sqlite.SQLiteOpenHelper
import io.github.pegacha.retrowatch.protocol.SleepState
import io.github.pegacha.retrowatch.protocol.WatchReply
import java.time.LocalDate
import java.time.LocalDateTime

data class DayTotals(val date: LocalDate, val steps: Int, val distance: Int, val calories: Int)

data class HealthReading(
    val time: LocalDateTime,
    val heartRate: Int,
    val systolic: Int,
    val diastolic: Int,
    val bloodOxygen: Int,
)

/** One stored 15-minute slot, as the watch reported it. */
data class StoredSlot(
    val start: LocalDateTime,
    val steps: Int,
    val distance: Int,
    val calories: Int,
    val heartRate: Int,
    val systolic: Int,
    val diastolic: Int,
    val bloodOxygen: Int,
    /** Goes up when the slot changes; see [HistoryStore.changedSince]. */
    val revision: Long,
)

data class SleepSummary(
    val start: LocalDateTime,
    val end: LocalDateTime,
    val deepMinutes: Int,
    val lightMinutes: Int,
    val restlessMinutes: Int,
    val awakeMinutes: Int,
) {
    val asleepMinutes: Int get() = deepMinutes + lightMinutes + restlessMinutes
}

/**
 * The watch's history, one row per 15-minute slot, kept on the phone because the watch
 * only holds a few weeks. Sleep is stored as one digit per minute (SleepState ordinal).
 */
class HistoryStore(context: Context) : SQLiteOpenHelper(context, "history.db", null, SCHEMA_VERSION) {

    override fun onCreate(db: SQLiteDatabase) {
        db.execSQL(
            """
            CREATE TABLE slots (
                slot_start TEXT PRIMARY KEY,
                steps INTEGER NOT NULL,
                distance INTEGER NOT NULL,
                calories INTEGER NOT NULL,
                sleep TEXT NOT NULL,
                heart_rate INTEGER NOT NULL,
                systolic INTEGER NOT NULL,
                diastolic INTEGER NOT NULL,
                blood_oxygen INTEGER NOT NULL,
                revision INTEGER NOT NULL DEFAULT 1
            )
            """.trimIndent(),
        )
        createDays(db)
    }

    /** The days read from the watch after they had ended. */
    private fun createDays(db: SQLiteDatabase) = db.execSQL("CREATE TABLE days (date TEXT PRIMARY KEY)")

    /** From 1: no days are marked, so the ones the watch still holds are read again, whole this time. */
    override fun onUpgrade(db: SQLiteDatabase, oldVersion: Int, newVersion: Int) {
        db.execSQL("ALTER TABLE slots ADD COLUMN revision INTEGER NOT NULL DEFAULT 1")
        createDays(db)
    }

    /** Keeps [record], unless it says nothing new: the watch sends the same slots again and again. */
    @Synchronized
    fun save(record: WatchReply.HistoryRecord) {
        val stored = find(record.slotStart)
        val sleep = record.sleepByMinute.joinToString("") { it.ordinal.toString() }
        if (stored != null) {
            val (slot, storedSleep) = stored
            val same = slot.steps == record.steps && slot.distance == record.distance && slot.calories == record.calories &&
                slot.heartRate == record.heartRate && slot.systolic == record.systolic &&
                slot.diastolic == record.diastolic && slot.bloodOxygen == record.bloodOxygen && storedSleep == sleep
            // The watch ends every day with a 23:45 slot, blank if it has none.
            val blank = record.steps == 0 && record.distance == 0 && record.calories == 0 && record.heartRate == 0 &&
                record.systolic == 0 && record.bloodOxygen == 0 && sleep.isEmpty()
            if (same || blank) return
        }
        val values = ContentValues().apply {
            put("slot_start", record.slotStart.toString())
            put("steps", record.steps)
            put("distance", record.distance)
            put("calories", record.calories)
            put("sleep", sleep)
            put("heart_rate", record.heartRate)
            put("systolic", record.systolic)
            put("diastolic", record.diastolic)
            put("blood_oxygen", record.bloodOxygen)
            put("revision", nextRevision())
        }
        writableDatabase.insertWithOnConflict("slots", null, values, SQLiteDatabase.CONFLICT_REPLACE)
    }

    /** The time in milliseconds, so it also passes any version Health Connect was given before; always going up. */
    private fun nextRevision(): Long = maxOf(System.currentTimeMillis(), latestRevision() + 1)

    fun latestRevision(): Long =
        readableDatabase.rawQuery("SELECT MAX(revision) FROM slots", null).use { if (it.moveToFirst()) it.getLong(0) else 0 }

    /** The slot at [start] and its sleep digits, or null. */
    private fun find(start: LocalDateTime): Pair<StoredSlot, String>? = readableDatabase.rawQuery(
        "SELECT $SLOT_COLUMNS, sleep FROM slots WHERE slot_start = ?",
        arrayOf(start.toString()),
    ).use { if (it.moveToFirst()) it.toSlot() to it.getString(SLEEP_COLUMN) else null }

    /** True once all of [date] is here: it was read after it had ended. */
    fun hasCompleteDay(date: LocalDate): Boolean =
        readableDatabase.rawQuery("SELECT 1 FROM days WHERE date = ?", arrayOf(date.toString())).use { it.moveToFirst() }

    fun markComplete(date: LocalDate) {
        val values = ContentValues().apply { put("date", date.toString()) }
        writableDatabase.insertWithOnConflict("days", null, values, SQLiteDatabase.CONFLICT_IGNORE)
    }

    /** Totals for each of the last [days] days, oldest first; days without data show zeros. */
    fun dailyTotals(days: Int, today: LocalDate = LocalDate.now()): List<DayTotals> {
        val first = today.minusDays(days - 1L)
        val totals = readableDatabase.rawQuery(
            """
            SELECT substr(slot_start, 1, 10), SUM(steps), SUM(distance), SUM(calories)
            FROM slots WHERE slot_start >= ? GROUP BY 1
            """.trimIndent(),
            arrayOf(first.toString()),
        ).use { cursor ->
            buildMap {
                while (cursor.moveToNext()) {
                    put(LocalDate.parse(cursor.getString(0)), DayTotals(LocalDate.parse(cursor.getString(0)), cursor.getInt(1), cursor.getInt(2), cursor.getInt(3)))
                }
            }
        }
        return (0 until days).map { offset ->
            val date = first.plusDays(offset.toLong())
            totals[date] ?: DayTotals(date, 0, 0, 0)
        }
    }

    fun latestHealthReading(): HealthReading? = readableDatabase.rawQuery(
        """
        SELECT slot_start, heart_rate, systolic, diastolic, blood_oxygen FROM slots
        WHERE heart_rate > 0 OR blood_oxygen > 0 ORDER BY slot_start DESC LIMIT 1
        """.trimIndent(),
        null,
    ).use { cursor ->
        if (!cursor.moveToFirst()) return null
        HealthReading(LocalDateTime.parse(cursor.getString(0)), cursor.getInt(1), cursor.getInt(2), cursor.getInt(3), cursor.getInt(4))
    }

    /** Slots starting at or after [from], oldest first. */
    fun slotsSince(from: LocalDateTime): List<StoredSlot> =
        slots("slot_start >= ?", from.toString())

    /** Slots from [from] on that changed after [revision], oldest first. */
    fun changedSince(revision: Long, from: LocalDateTime): List<StoredSlot> =
        slots("revision > ? AND slot_start >= ?", revision.toString(), from.toString())

    private fun slots(condition: String, vararg values: String): List<StoredSlot> = readableDatabase.rawQuery(
        "SELECT $SLOT_COLUMNS FROM slots WHERE $condition ORDER BY slot_start",
        values,
    ).use { cursor ->
        buildList {
            while (cursor.moveToNext()) add(cursor.toSlot())
        }
    }

    private fun Cursor.toSlot() = StoredSlot(
        start = LocalDateTime.parse(getString(0)),
        steps = getInt(1),
        distance = getInt(2),
        calories = getInt(3),
        heartRate = getInt(4),
        systolic = getInt(5),
        diastolic = getInt(6),
        bloodOxygen = getInt(7),
        revision = getLong(8),
    )

    /** Sleep recorded during the night before [morning] (18:00 the day before to 14:00), minute by minute. */
    fun sleepMinutesOfNight(morning: LocalDate): List<Pair<LocalDateTime, SleepState>> {
        val windowStart = morning.minusDays(1).atTime(18, 0)
        val windowEnd = morning.atTime(14, 0)
        return readableDatabase.rawQuery(
            "SELECT slot_start, sleep FROM slots WHERE slot_start >= ? AND slot_start < ? AND sleep != '' ORDER BY slot_start",
            arrayOf(windowStart.toString(), windowEnd.toString()),
        ).use { cursor ->
            buildList {
                while (cursor.moveToNext()) {
                    val slotStart = LocalDateTime.parse(cursor.getString(0))
                    cursor.getString(1).forEachIndexed { minute, digit ->
                        add(slotStart.plusMinutes(minute.toLong()) to SleepState.entries[digit - '0'])
                    }
                }
            }
        }
    }

    /** The night that ended on the morning of [morning]. */
    fun sleepEndingOn(morning: LocalDate): SleepSummary? {
        val minutes = sleepMinutesOfNight(morning)
        if (minutes.isEmpty()) return null

        val counts = minutes.groupingBy { it.second }.eachCount()
        return SleepSummary(
            start = minutes.first().first,
            end = minutes.last().first.plusMinutes(1),
            deepMinutes = counts[SleepState.DEEP] ?: 0,
            lightMinutes = counts[SleepState.LIGHT] ?: 0,
            restlessMinutes = counts[SleepState.RESTLESS] ?: 0,
            awakeMinutes = counts[SleepState.AWAKE] ?: 0,
        )
    }

    private companion object {
        const val SCHEMA_VERSION = 2
        const val SLOT_COLUMNS = "slot_start, steps, distance, calories, heart_rate, systolic, diastolic, blood_oxygen, revision"
        const val SLEEP_COLUMN = 9
    }
}
