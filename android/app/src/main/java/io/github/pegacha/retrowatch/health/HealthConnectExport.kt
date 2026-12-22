package io.github.pegacha.retrowatch.health

import android.content.Context
import android.util.Log
import androidx.core.content.edit
import androidx.health.connect.client.HealthConnectClient
import androidx.health.connect.client.permission.HealthPermission
import androidx.health.connect.client.records.ActiveCaloriesBurnedRecord
import androidx.health.connect.client.records.BloodPressureRecord
import androidx.health.connect.client.records.DistanceRecord
import androidx.health.connect.client.records.HeartRateRecord
import androidx.health.connect.client.records.OxygenSaturationRecord
import androidx.health.connect.client.records.Record
import androidx.health.connect.client.records.SleepSessionRecord
import androidx.health.connect.client.records.StepsRecord
import androidx.health.connect.client.records.metadata.Device
import androidx.health.connect.client.records.metadata.Metadata
import androidx.health.connect.client.units.Energy
import androidx.health.connect.client.units.Length
import androidx.health.connect.client.units.Percentage
import androidx.health.connect.client.units.Pressure
import io.github.pegacha.retrowatch.history.HistoryState
import io.github.pegacha.retrowatch.history.HistoryStore
import io.github.pegacha.retrowatch.history.SleepNight
import io.github.pegacha.retrowatch.history.StoredSlot
import io.github.pegacha.retrowatch.protocol.SleepState
import java.time.Duration
import java.time.LocalDate
import java.time.LocalDateTime
import java.time.ZoneId
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.distinctUntilChanged
import kotlinx.coroutines.flow.map
import kotlinx.coroutines.flow.update
import kotlinx.coroutines.launch
import kotlinx.coroutines.sync.Mutex
import kotlinx.coroutines.sync.withLock

/** What the Health Connect card shows. */
data class HealthConnectState(
    val available: Boolean = false,
    /** At least one kind of record may be written. */
    val permitted: Boolean = false,
    /** Some kinds may not: those are left out. */
    val partly: Boolean = false,
    val lastExport: LocalDateTime? = null,
    val error: String? = null,
)

/**
 * Copies the watch's history into Health Connect after every history sync: steps,
 * distance, calories, heart rate, blood pressure, SpO2 and sleep stages.
 *
 * Each record has a fixed id per slot (or per night), and a version that grows with every
 * change, so sending the same slot again replaces the older copy instead of adding a second.
 * Only slots that changed since the last export go out, however old they are: a watch that was
 * away for days brings its history later.
 */
class HealthConnectExport(
    context: Context,
    private val store: HistoryStore,
    historyState: StateFlow<HistoryState>,
) {
    private val appContext = context.applicationContext
    private val preferences = appContext.getSharedPreferences("health_connect", Context.MODE_PRIVATE)
    private val scope = CoroutineScope(SupervisorJob() + Dispatchers.IO)
    private val exportLock = Mutex()
    private val watch = Device(type = Device.TYPE_WATCH, manufacturer = null, model = "KW18")

    private val _state = MutableStateFlow(HealthConnectState())
    val state: StateFlow<HealthConnectState> = _state.asStateFlow()

    init {
        scope.launch {
            historyState
                .map { it.lastSynced }
                .distinctUntilChanged()
                .collect { exportNew() }
        }
    }

    /** Re-reads availability and permissions; call when the app comes to the front. */
    fun refresh() {
        scope.launch { exportNew() }
    }

    private fun client(): HealthConnectClient? {
        val available = HealthConnectClient.getSdkStatus(appContext) == HealthConnectClient.SDK_AVAILABLE
        _state.update { it.copy(available = available) }
        return if (available) HealthConnectClient.getOrCreate(appContext) else null
    }

    private suspend fun exportNew() = exportLock.withLock {
        val client = client() ?: return@withLock
        val granted = client.permissionController.getGrantedPermissions().intersect(PERMISSIONS)
        _state.update { it.copy(permitted = granted.isNotEmpty(), partly = granted.size < PERMISSIONS.size) }
        if (granted.isEmpty()) return@withLock

        try {
            // A kind allowed since the last export has none of its records there yet.
            val before = preferences.getStringSet(KEY_PERMISSIONS, emptySet()).orEmpty()
            val exported = if (before.containsAll(granted)) preferences.getLong(KEY_REVISION, 0) else 0
            val revision = store.latestRevision()
            val slots = store.changedSince(exported, from = LocalDateTime.now().minusDays(OLDEST_DAYS))
            val records = (slotRecords(slots) + sleepRecords(slots))
                .filter { HealthPermission.getWritePermission(it::class) in granted }
            records.chunked(MAX_RECORDS_PER_CALL).forEach { client.insertRecords(it) }
            preferences.edit {
                putLong(KEY_REVISION, revision)
                putStringSet(KEY_PERMISSIONS, granted)
            }
            _state.update { it.copy(lastExport = LocalDateTime.now(), error = null) }
            Log.i(TAG, "Exported ${records.size} records")
        } catch (error: Exception) {
            Log.w(TAG, "Export failed", error)
            _state.update { it.copy(error = error.message ?: error.javaClass.simpleName) }
        }
    }

    private fun slotRecords(slots: List<StoredSlot>): List<Record> = slots.flatMap { slot ->
        val start = slot.start.atZone(ZoneId.systemDefault())
        val end = start.plus(SLOT_LENGTH)
        val offset = start.offset
        val id = slot.start.toString()

        buildList {
            if (slot.steps > 0) {
                add(StepsRecord(start.toInstant(), offset, end.toInstant(), offset, slot.steps.toLong(), metadata("steps-$id", slot.revision)))
            }
            if (slot.distance > 0) {
                add(DistanceRecord(start.toInstant(), offset, end.toInstant(), offset, Length.meters(slot.distance.toDouble()), metadata("distance-$id", slot.revision)))
            }
            if (slot.calories > 0) {
                add(ActiveCaloriesBurnedRecord(start.toInstant(), offset, end.toInstant(), offset, Energy.kilocalories(slot.calories.toDouble()), metadata("calories-$id", slot.revision)))
            }
            if (slot.heartRate > 0) {
                val sample = HeartRateRecord.Sample(start.toInstant(), slot.heartRate.toLong())
                add(HeartRateRecord(start.toInstant(), offset, start.toInstant().plusSeconds(1), offset, listOf(sample), metadata("heart-$id", slot.revision)))
            }
            if (slot.systolic > 0 && slot.diastolic > 0) {
                add(
                    BloodPressureRecord(
                        time = start.toInstant(),
                        zoneOffset = offset,
                        metadata = metadata("pressure-$id", slot.revision),
                        systolic = Pressure.millimetersOfMercury(slot.systolic.toDouble()),
                        diastolic = Pressure.millimetersOfMercury(slot.diastolic.toDouble()),
                        bodyPosition = BloodPressureRecord.BODY_POSITION_UNKNOWN,
                        measurementLocation = BloodPressureRecord.MEASUREMENT_LOCATION_UNKNOWN,
                    ),
                )
            }
            if (slot.bloodOxygen > 0) {
                add(OxygenSaturationRecord(start.toInstant(), offset, Percentage(slot.bloodOxygen.toDouble()), metadata("oxygen-$id", slot.revision)))
            }
        }
    }

    /** One session for each night [changed] touches, with a stage for each run of equal minutes. */
    private fun sleepRecords(changed: List<StoredSlot>): List<Record> =
        changed.groupBy { SleepNight.morningOf(it.start) }.mapNotNull { (morning, slots) ->
            morning?.let { sleepSession(it, slots.maxOf { slot -> slot.revision }) }
        }

    private fun sleepSession(morning: LocalDate, revision: Long): SleepSessionRecord? {
        val zone = ZoneId.systemDefault()
        val stages = SleepNight.stages(store.sleepMinutesOfNight(morning), zone)
        if (stages.isEmpty()) return null
        val start = stages.first().start
        val end = stages.last().end
        return SleepSessionRecord(
            startTime = start,
            startZoneOffset = zone.rules.getOffset(start),
            endTime = end,
            endZoneOffset = zone.rules.getOffset(end),
            metadata = metadata("sleep-$morning", revision),
            stages = stages.map { SleepSessionRecord.Stage(it.start, it.end, stageType(it.state)) },
        )
    }

    private fun stageType(state: SleepState): Int = when (state) {
        SleepState.AWAKE -> SleepSessionRecord.STAGE_TYPE_AWAKE
        SleepState.LIGHT -> SleepSessionRecord.STAGE_TYPE_LIGHT
        SleepState.RESTLESS -> SleepSessionRecord.STAGE_TYPE_SLEEPING // no closer match
        SleepState.DEEP -> SleepSessionRecord.STAGE_TYPE_DEEP
    }

    private fun metadata(id: String, version: Long) =
        Metadata.autoRecorded(device = watch, clientRecordId = id, clientRecordVersion = version)

    companion object {
        /** What RetroWatch asks Health Connect for: writing only, it never reads. */
        val PERMISSIONS = setOf(
            HealthPermission.getWritePermission(StepsRecord::class),
            HealthPermission.getWritePermission(DistanceRecord::class),
            HealthPermission.getWritePermission(ActiveCaloriesBurnedRecord::class),
            HealthPermission.getWritePermission(HeartRateRecord::class),
            HealthPermission.getWritePermission(BloodPressureRecord::class),
            HealthPermission.getWritePermission(OxygenSaturationRecord::class),
            HealthPermission.getWritePermission(SleepSessionRecord::class),
        )

        private const val TAG = "HealthConnect"
        private const val KEY_REVISION = "exported_revision"
        private const val KEY_PERMISSIONS = "exported_permissions"
        private const val OLDEST_DAYS = 30L
        private const val MAX_RECORDS_PER_CALL = 500
        private val SLOT_LENGTH: Duration = Duration.ofMinutes(15)
    }
}
