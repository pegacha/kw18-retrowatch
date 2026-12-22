package io.github.pegacha.retrowatch.ui

import android.app.TimePickerDialog
import android.content.Intent
import android.net.Uri
import android.provider.Settings
import androidx.activity.compose.BackHandler
import androidx.annotation.DrawableRes
import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.selection.selectable
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Button
import androidx.compose.material3.FilterChip
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.RadioButton
import androidx.compose.material3.Slider
import androidx.compose.material3.Surface
import androidx.compose.material3.Switch
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.material3.minimumInteractiveComponentSize
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.key
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.focus.onFocusChanged
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.text.style.TextDecoration
import androidx.compose.ui.unit.dp
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import io.github.pegacha.retrowatch.R
import io.github.pegacha.retrowatch.ble.ConnectionState
import io.github.pegacha.retrowatch.protocol.Alarm
import io.github.pegacha.retrowatch.protocol.DailyReminders
import io.github.pegacha.retrowatch.protocol.MessageStyle
import io.github.pegacha.retrowatch.protocol.TimeWindow
import io.github.pegacha.retrowatch.protocol.WatchCommands
import io.github.pegacha.retrowatch.protocol.WatchLanguage
import io.github.pegacha.retrowatch.protocol.WatchScreen
import io.github.pegacha.retrowatch.settings.ScheduledSwitch
import io.github.pegacha.retrowatch.settings.WatchSettings
import io.github.pegacha.retrowatch.update.UpdateState
import java.time.DayOfWeek
import java.time.LocalTime
import java.time.format.DateTimeFormatter
import java.time.format.TextStyle
import java.util.Locale
import kotlin.math.roundToInt

/** The pages the Settings tab opens from its list. */
private enum class SettingsPage(val title: String, @DrawableRes val icon: Int, val summary: String) {
    WATCH_FACE("Watch face", R.drawable.ic_tab_watch, "The original face, or one of the templates"),
    SCREENS("Watch screens", R.drawable.ic_display, "Which screens the button steps through"),
    MESSAGES("Messages", R.drawable.ic_notifications, "The text or only the app when one comes"),
    DISPLAY("Time and display", R.drawable.ic_display, "Clock format, screen time, raise to wake"),
    ALARMS("Alarms", R.drawable.ic_alarms, "The watch's alarms, and Sleep as Android's"),
    REMINDERS("Reminders", R.drawable.ic_reminders, "Move, drink water, take a breath"),
    QUIET("Quiet and alerts", R.drawable.ic_notifications, "Do not disturb, phone out of reach"),
    HEALTH("Health", R.drawable.ic_health, "What the watch keeps track of"),
    PROFILE("You", R.drawable.ic_profile, "Age, height, weight, step goal"),
    UPDATES("App updates", R.drawable.ic_update, "The installed build, and checking for a new one"),
    ABOUT("About", R.drawable.ic_about, "What RetroWatch is, and credits"),
}

private val WATCH_PAGES = listOf(
    SettingsPage.DISPLAY,
    SettingsPage.ALARMS,
    SettingsPage.REMINDERS,
    SettingsPage.QUIET,
    SettingsPage.HEALTH,
    SettingsPage.PROFILE,
)

/**
 * A list of pages: the watch's settings, then the app's own. Watch settings stay on the phone
 * until "Save"; the bar offering it shows on every page while there is something to save.
 */
@Composable
fun SettingsTab(viewModel: MainViewModel, modifier: Modifier, onOpenAppearance: () -> Unit, onOpenFirmware: () -> Unit) {
    val saved by viewModel.watchSettings.collectAsStateWithLifecycle()
    val status by viewModel.watchStatus.collectAsStateWithLifecycle()
    val permissions by viewModel.permissions.collectAsStateWithLifecycle()
    val updates by viewModel.updates.collectAsStateWithLifecycle()
    val faceSend by viewModel.faceSend.collectAsStateWithLifecycle()
    val connected = status.connection == ConnectionState.READY
    val draft = viewModel.settingsDraft ?: saved
    var page by rememberSaveable { mutableStateOf<SettingsPage?>(null) }
    BackHandler(enabled = page != null) { page = null }

    Column(modifier) {
        // The face has its own button, on its page.
        if (draft.withFaceOf(saved) != saved) {
            SaveBar(connected, onSave = viewModel::saveSettings, onDiscard = viewModel::undoSettings)
        }
        // A new scroll position for each page.
        key(page) {
            TabContent(Modifier.weight(1f)) {
                val shown = page
                if (shown == null) {
                    SettingsList(status.hasRetroWatch, onOpen = { page = it }, onOpenAppearance, onOpenFirmware)
                } else {
                    PageHeader(shown.title, onBack = { page = null })
                    val onChange = viewModel::editSettings
                    when (shown) {
                        SettingsPage.WATCH_FACE -> WatchFaceSection(
                            draft,
                            status.batteryPercent,
                            status.activity?.steps,
                            onChange,
                            googleFonts = viewModel.googleFonts,
                            faceSend = faceSend,
                            connected = connected,
                            takesFaces = status.takesFaces,
                            customFace = status.customFace,
                            onPutOnWatch = viewModel::putFaceOnWatch,
                        )
                        SettingsPage.SCREENS -> ScreensPage(draft, onChange)
                        SettingsPage.MESSAGES -> MessagesPage(draft, onChange)
                        SettingsPage.DISPLAY -> DisplayPage(draft, status.hasRetroWatch, onChange)
                        SettingsPage.ALARMS -> AlarmsPage(draft, onChange)
                        SettingsPage.REMINDERS -> RemindersPage(draft, onChange)
                        SettingsPage.QUIET -> QuietPage(draft, onChange)
                        SettingsPage.HEALTH -> HealthPage(draft, status.hasRetroWatch, onChange)
                        SettingsPage.PROFILE -> ProfilePage(draft, onChange)
                        SettingsPage.UPDATES -> UpdatesPage(updates, permissions.installUpdates, viewModel::checkForUpdates)
                        SettingsPage.ABOUT -> AboutPage()
                    }
                }
            }
        }
    }
}

@Composable
private fun SettingsList(
    hasRetroWatch: Boolean,
    onOpen: (SettingsPage) -> Unit,
    onOpenAppearance: () -> Unit,
    onOpenFirmware: () -> Unit,
) {
    Section(title = "Watch", icon = R.drawable.ic_tab_watch) {
        // The stock firmware's faces can't change, nor its screens.
        if (hasRetroWatch) {
            PageRow(SettingsPage.WATCH_FACE, onOpen)
            PageRow(SettingsPage.SCREENS, onOpen)
            PageRow(SettingsPage.MESSAGES, onOpen)
        }
        WATCH_PAGES.forEach { PageRow(it, onOpen) }
    }
    Section(title = "This app", icon = R.drawable.ic_tab_settings) {
        NavigationRow("Appearance", R.drawable.ic_display, "Theme, colours and the moving background", onOpenAppearance)
        PageRow(SettingsPage.UPDATES, onOpen)
        NavigationRow("Watch firmware", R.drawable.ic_update, "What the watch runs, its updates and backups", onOpenFirmware)
        PageRow(SettingsPage.ABOUT, onOpen)
    }
}

@Composable
private fun PageRow(page: SettingsPage, onOpen: (SettingsPage) -> Unit) {
    NavigationRow(page.title, page.icon, page.summary) { onOpen(page) }
}

@Composable
private fun SaveBar(connected: Boolean, onSave: () -> Unit, onDiscard: () -> Unit) {
    Surface(
        modifier = Modifier.padding(horizontal = 16.dp, vertical = 4.dp),
        shape = CircleShape,
        color = MaterialTheme.colorScheme.primaryContainer,
        border = BorderStroke(1.dp, MaterialTheme.colorScheme.primary.copy(alpha = 0.6f)),
    ) {
        Row(
            modifier = Modifier
                .fillMaxWidth()
                .padding(start = 20.dp, end = 8.dp, top = 4.dp, bottom = 4.dp),
            verticalAlignment = Alignment.CenterVertically,
        ) {
            Text(
                text = if (connected) "Unsaved changes" else "Unsaved changes (sent when the watch connects)",
                modifier = Modifier.weight(1f),
                style = MaterialTheme.typography.bodyMedium,
            )
            TextButton(onClick = onDiscard) { Text("Undo") }
            Button(onClick = onSave) { Text("Save") }
        }
    }
}

/** The name the watch shows when phones look for it: printable ASCII, up to 13 characters. */
@Composable
private fun WatchNameDialog(name: String, onDone: (String) -> Unit, onDismiss: () -> Unit) {
    var typed by remember { mutableStateOf(name) }
    AlertDialog(
        onDismissRequest = onDismiss,
        title = { Text("Watch name") },
        text = {
            OutlinedTextField(
                value = typed,
                onValueChange = { typed = it.take(WatchCommands.DEVICE_NAME_MAX_LENGTH) },
                singleLine = true,
                supportingText = { Text("Letters, digits and plain punctuation, up to ${WatchCommands.DEVICE_NAME_MAX_LENGTH}") },
            )
        },
        confirmButton = { TextButton(onClick = { onDone(typed) }) { Text("OK") } },
        dismissButton = { TextButton(onClick = onDismiss) { Text("Cancel") } },
    )
}

/** Which screens the watch's button steps through; the face is always there. */
@Composable
private fun ScreensPage(settings: WatchSettings, onChange: (WatchSettings) -> Unit) {
    Section(title = "Screens", icon = R.drawable.ic_display) {
        Text(
            "A press of the watch's button goes to the next screen that's on. The face is always there, and a " +
                "message still shows itself when it comes.",
            style = MaterialTheme.typography.bodyMedium,
        )
        for (screen in WatchScreen.entries.drop(1)) {
            SwitchRow(screen.label, screen in settings.screens) { on ->
                onChange(settings.copy(screens = if (on) settings.screens + screen else settings.screens - screen))
            }
        }
        Text("Needs RetroWatch 32 or later on the watch.", style = MaterialTheme.typography.bodySmall)
    }
}

/** What the watch shows when a message comes. */
@Composable
private fun MessagesPage(settings: WatchSettings, onChange: (WatchSettings) -> Unit) {
    Section(title = "When a message comes", icon = R.drawable.ic_notifications) {
        for (style in MessageStyle.entries) {
            ChoiceRow(messageStyleName(style), messageStyleSummary(style), selected = style == settings.messageStyle) {
                onChange(settings.copy(messageStyle = style))
            }
        }
        Text("Holding the watch's button opens the whole message.", style = MaterialTheme.typography.bodyMedium)
        Text("Showing the text needs RetroWatch 34 or later on the watch.", style = MaterialTheme.typography.bodySmall)
    }
}

private fun messageStyleName(style: MessageStyle): String = when (style) {
    MessageStyle.APP_ONLY -> "Only the app's name"
    MessageStyle.CUT -> "The text, cut short"
    MessageStyle.SCROLL -> "The text, scrolling"
}

private fun messageStyleSummary(style: MessageStyle): String = when (style) {
    MessageStyle.APP_ONLY -> "Nobody else can read it over your shoulder"
    MessageStyle.CUT -> "The first three lines, then \"...\""
    MessageStyle.SCROLL -> "Line by line, lit until the end"
}

/** One of several choices, of which one is picked. */
@Composable
private fun ChoiceRow(label: String, summary: String, selected: Boolean, onPick: () -> Unit) {
    Row(
        modifier = Modifier
            .fillMaxWidth()
            .selectable(selected = selected, role = Role.RadioButton, onClick = onPick),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        RadioButton(selected = selected, onClick = null, modifier = Modifier.minimumInteractiveComponentSize())
        Column(Modifier.weight(1f)) {
            Text(label)
            Text(summary, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
        }
    }
}

/** A slider that saves when it's let go, so dragging doesn't send a packet per step. */
@Composable
private fun ScreenOnTimeRow(seconds: Int, onChange: (Int) -> Unit) {
    var dragged by remember(seconds) { mutableStateOf(seconds.toFloat()) }
    Row(modifier = Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.SpaceBetween) {
        Text("Screen stays on")
        Text("${dragged.roundToInt()} s")
    }
    Slider(
        value = dragged,
        onValueChange = { dragged = it },
        onValueChangeFinished = { onChange(dragged.roundToInt()) },
        valueRange = WatchCommands.MIN_SCREEN_ON_SECONDS.toFloat()..WatchCommands.MAX_SCREEN_ON_SECONDS.toFloat(),
        steps = WatchCommands.MAX_SCREEN_ON_SECONDS - WatchCommands.MIN_SCREEN_ON_SECONDS - 1,
    )
}

@Composable
private fun DisplayPage(settings: WatchSettings, hasRetroWatch: Boolean, onChange: (WatchSettings) -> Unit) {
    var choosingLanguage by remember { mutableStateOf(false) }
    var naming by remember { mutableStateOf(false) }

    Section(title = "Clock", icon = R.drawable.ic_display) {
        Row(
            modifier = Modifier
                .fillMaxWidth()
                .clickable { naming = true },
            horizontalArrangement = Arrangement.SpaceBetween,
        ) {
            Text("Watch name")
            Text(settings.watchName)
        }
        SwitchRow("12-hour clock", settings.twelveHourClock) { onChange(settings.copy(twelveHourClock = it)) }
        // RetroWatch's own texts are in English only.
        if (!hasRetroWatch) {
            Row(
                modifier = Modifier
                    .fillMaxWidth()
                    .clickable { choosingLanguage = true },
                horizontalArrangement = Arrangement.SpaceBetween,
            ) {
                Text("Language")
                Text(languageName(settings.language))
            }
        }
        ScreenOnTimeRow(settings.screenOnSeconds) { onChange(settings.copy(screenOnSeconds = it)) }
    }
    Section(title = "Raise to wake", icon = R.drawable.ic_try_it) {
        ScheduledSwitchRows("Light the screen when you raise your wrist", settings.raiseToWake) {
            onChange(settings.copy(raiseToWake = it))
        }
    }

    if (naming) {
        WatchNameDialog(
            name = settings.watchName,
            onDone = { name ->
                onChange(settings.copy(watchName = WatchCommands.cleanDeviceName(name)))
                naming = false
            },
            onDismiss = { naming = false },
        )
    }

    if (choosingLanguage) {
        LanguageDialog(
            onPick = { language ->
                onChange(settings.copy(language = language))
                choosingLanguage = false
            },
            onDismiss = { choosingLanguage = false },
        )
    }
}

@Composable
private fun AlarmsPage(settings: WatchSettings, onChange: (WatchSettings) -> Unit) {
    Section(title = "Alarms", icon = R.drawable.ic_alarms) {
        settings.ownAlarms.forEach { alarm ->
            AlarmEditor(alarm) { changed ->
                onChange(settings.copy(alarms = settings.alarms.map { if (it.slot == changed.slot) changed else it }))
            }
        }
    }
    Section(title = "Sleep as Android", icon = R.drawable.ic_sleep) {
        SwitchRow("Copy Sleep as Android's next alarm to the watch", settings.followSleepAsAndroid) {
            onChange(settings.copy(followSleepAsAndroid = it))
        }
        Text(
            "Uses the watch's last alarm, so the watch rings even if the phone is out of reach. " +
                "While a Sleep as Android alarm rings, the watch buzzes too, and \"find phone\" " +
                "on the watch snoozes it.",
            style = MaterialTheme.typography.bodySmall,
        )
    }
}

@Composable
private fun AlarmEditor(alarm: Alarm, onChange: (Alarm) -> Unit) {
    Column(verticalArrangement = Arrangement.spacedBy(4.dp)) {
        Row(verticalAlignment = Alignment.CenterVertically) {
            TimeButton(alarm.time) { onChange(alarm.copy(time = it)) }
            Text(
                text = if (alarm.days.isEmpty()) "once" else "repeats",
                modifier = Modifier.weight(1f),
                style = MaterialTheme.typography.bodySmall,
            )
            Switch(
                checked = alarm.enabled,
                onCheckedChange = { onChange(alarm.copy(enabled = it)) },
                modifier = Modifier.semantics { contentDescription = "Alarm at ${alarm.time.format(TIME_FORMAT)}" },
            )
        }
        if (alarm.enabled) {
            DayChips(alarm.days) { onChange(alarm.copy(days = it)) }
            OutlinedTextField(
                value = alarm.label,
                onValueChange = { onChange(alarm.copy(label = it.take(MAX_ALARM_LABEL_CHARS))) },
                label = { Text("Label (optional, $MAX_ALARM_LABEL_CHARS letters)") },
                singleLine = true,
                modifier = Modifier.fillMaxWidth(),
            )
        }
    }
}

@Composable
private fun RemindersPage(settings: WatchSettings, onChange: (WatchSettings) -> Unit) {
    val sedentary = settings.sedentaryReminder

    Section(title = "Move", icon = R.drawable.ic_steps) {
        SwitchRow("Buzz after sitting still too long", sedentary.enabled) {
            onChange(settings.copy(sedentaryReminder = sedentary.copy(enabled = it)))
        }
        if (sedentary.enabled) {
            WindowRow(sedentary.window) { onChange(settings.copy(sedentaryReminder = sedentary.copy(window = it))) }
            DayChips(sedentary.days) { onChange(settings.copy(sedentaryReminder = sedentary.copy(days = it))) }
        }
    }
    Section(title = "Drink water", icon = R.drawable.ic_reminders) {
        DailyRemindersEditor("Remind me to drink water", settings.waterReminders, WatchCommands.MAX_WATER_REMINDERS) {
            onChange(settings.copy(waterReminders = it))
        }
    }
    Section(title = "Take a breath", icon = R.drawable.ic_health) {
        DailyRemindersEditor("Remind me to take a breath", settings.breathingReminders, WatchCommands.MAX_BREATHING_REMINDERS) {
            onChange(settings.copy(breathingReminders = it))
        }
    }
}

@Composable
private fun QuietPage(settings: WatchSettings, onChange: (WatchSettings) -> Unit) {
    Section(title = "Do not disturb", icon = R.drawable.ic_notifications) {
        ScheduledSwitchRows("No buzzing for notifications", settings.doNotDisturb) { onChange(settings.copy(doNotDisturb = it)) }
    }
    Section(title = "Phone out of reach", icon = R.drawable.ic_connection) {
        SwitchRow("Buzz when the phone is out of reach", settings.disconnectAlert) {
            onChange(settings.copy(disconnectAlert = it))
        }
    }
}

@Composable
private fun HealthPage(settings: WatchSettings, hasRetroWatch: Boolean, onChange: (WatchSettings) -> Unit) {
    val heartRate = settings.heartRateAlarm

    Section(title = "Sleep", icon = R.drawable.ic_sleep) {
        ScheduledSwitchRows("Track sleep", settings.sleepTracking) { onChange(settings.copy(sleepTracking = it)) }
    }
    // RetroWatch only measures when asked.
    if (hasRetroWatch) return

    Section(title = "Heart rate", icon = R.drawable.ic_health) {
        SwitchRow("High heart rate alert", heartRate.enabled) {
            onChange(settings.copy(heartRateAlarm = heartRate.copy(enabled = it)))
        }
        if (heartRate.enabled) {
            Text("Buzz above:", style = MaterialTheme.typography.bodySmall)
            ChoiceChips(HEART_RATE_LIMITS, heartRate.limitBpm, label = { "$it bpm" }) {
                onChange(settings.copy(heartRateAlarm = heartRate.copy(limitBpm = it)))
            }
        }
    }
    Section(title = "Measurements", icon = R.drawable.ic_measure) {
        SwitchRow("Measure heart rate, blood pressure and SpO₂ every half hour", settings.autoMeasure) {
            onChange(settings.copy(autoMeasure = it))
        }
    }
}

/** A switch, then the reminder times: tap one to change it, × to remove it, + to add one. */
@OptIn(ExperimentalLayoutApi::class)
@Composable
private fun DailyRemindersEditor(label: String, reminders: DailyReminders, maxTimes: Int, onChange: (DailyReminders) -> Unit) {
    SwitchRow(label, reminders.enabled) { onChange(reminders.copy(enabled = it)) }
    if (!reminders.enabled) return

    FlowRow(verticalArrangement = Arrangement.Center) {
        reminders.times.sorted().forEach { time ->
            Row(verticalAlignment = Alignment.CenterVertically) {
                TimeButton(time) { picked -> onChange(reminders.copy(times = (reminders.times - time + picked).distinct())) }
                TextButton(
                    onClick = { onChange(reminders.copy(times = reminders.times - time)) },
                    modifier = Modifier.semantics { contentDescription = "Remove ${time.format(TIME_FORMAT)}" },
                ) { Text("×") }
            }
        }
        if (reminders.times.size < maxTimes) {
            TextButton(onClick = { onChange(reminders.copy(times = reminders.times + LocalTime.NOON)) }) { Text("+ Add") }
        }
    }
}

@OptIn(ExperimentalLayoutApi::class)
@Composable
private fun <T> ChoiceChips(choices: List<T>, selected: T, label: (T) -> String, onPick: (T) -> Unit) {
    FlowRow(horizontalArrangement = Arrangement.spacedBy(4.dp)) {
        choices.forEach { choice ->
            FilterChip(selected = choice == selected, onClick = { onPick(choice) }, label = { Text(label(choice)) })
        }
    }
}

@Composable
private fun ProfilePage(settings: WatchSettings, onChange: (WatchSettings) -> Unit) {
    val profile = settings.profile

    Section(title = "Body", icon = R.drawable.ic_profile) {
        Text(
            "The watch uses these to work out distance and calories.",
            style = MaterialTheme.typography.bodySmall,
        )
        Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
            FilterChip(selected = profile.isMale, onClick = { onChange(settings.copy(profile = profile.copy(isMale = true))) }, label = { Text("Male") })
            FilterChip(selected = !profile.isMale, onClick = { onChange(settings.copy(profile = profile.copy(isMale = false))) }, label = { Text("Female") })
        }
        NumberField("Age", profile.age, 1..120) { onChange(settings.copy(profile = profile.copy(age = it))) }
        NumberField("Height (cm)", profile.heightCm, 50..250) { onChange(settings.copy(profile = profile.copy(heightCm = it))) }
        NumberField("Weight (kg)", profile.weightKg, 20..250) { onChange(settings.copy(profile = profile.copy(weightKg = it))) }
    }
    Section(title = "Goal", icon = R.drawable.ic_steps) {
        NumberField("Daily step goal", profile.stepGoal, 100..100_000) { onChange(settings.copy(profile = profile.copy(stepGoal = it))) }
    }
}

@Composable
private fun UpdatesPage(updates: UpdateState, canInstall: Boolean, onCheckNow: () -> Unit) {
    val context = LocalContext.current
    val timeFormat = DateTimeFormatter.ofPattern("HH:mm")

    Panel {
        InfoRow("Installed", "build ${updates.installedBuild}")
        InfoRow("Last checked", updates.lastChecked?.format(timeFormat) ?: "-")
        Text(updates.message, style = MaterialTheme.typography.bodyMedium)
        if (!canInstall) {
            Text("Allow RetroWatch to install apps so it can update itself.")
            Button(onClick = {
                val intent = Intent(Settings.ACTION_MANAGE_UNKNOWN_APP_SOURCES, Uri.parse("package:${context.packageName}"))
                context.startActivity(intent)
            }) { Text("Allow updates") }
        }
        OutlinedButton(onClick = onCheckNow) { Text("Check now") }
    }
}

/** Credits, including the attribution the app icon's licence requires. */
@Composable
private fun AboutPage() {
    Panel {
        Text("RetroWatch is an unofficial app for the KW18 watch. It isn't made by or linked to the watch's maker.")
        CreditLink(APP_ICON_CREDIT, APP_ICON_CREDIT_LINK)
        CreditLink(ICONS_CREDIT, ICONS_CREDIT_LINK)
        CreditLink(WATCH_ICONS_CREDIT, WATCH_ICONS_CREDIT_LINK)
        CreditLink(LIBRARIES_CREDIT, LIBRARIES_CREDIT_LINK)
    }
}

@Composable
private fun CreditLink(text: String, url: String) {
    val context = LocalContext.current

    Text(
        text = text,
        modifier = Modifier.clickable { context.startActivity(Intent(Intent.ACTION_VIEW, Uri.parse(url))) },
        style = MaterialTheme.typography.bodySmall,
        color = MaterialTheme.colorScheme.primary,
        textDecoration = TextDecoration.Underline,
    )
}

/** Icon credits, worded as Flaticon asks. The README lists every icon used. */
private const val APP_ICON_CREDIT = "App icon: Casio icons created by juicy_fish - Flaticon"
private const val APP_ICON_CREDIT_LINK = "https://www.flaticon.com/free-icons/casio"
private const val ICONS_CREDIT = "Other icons created by juicy_fish - Flaticon"
private const val ICONS_CREDIT_LINK = "https://www.flaticon.com/authors/juicy-fish"
private const val WATCH_ICONS_CREDIT = "Watch face weather icons: Uicons by Flaticon"
private const val WATCH_ICONS_CREDIT_LINK = "https://www.flaticon.com/uicons"
private const val LIBRARIES_CREDIT = "Libraries: AndroidX and Kotlin, under the Apache License 2.0"
private const val LIBRARIES_CREDIT_LINK = "https://github.com/pegacha/kw18-retrowatch/blob/main/THIRD_PARTY.md"

@Composable
private fun ScheduledSwitchRows(label: String, value: ScheduledSwitch, onChange: (ScheduledSwitch) -> Unit) {
    SwitchRow(label, value.enabled) { onChange(value.copy(enabled = it)) }
    if (value.enabled) {
        WindowRow(value.window) { onChange(value.copy(window = it)) }
    }
}

@Composable
private fun WindowRow(window: TimeWindow, onChange: (TimeWindow) -> Unit) {
    Row(verticalAlignment = Alignment.CenterVertically) {
        Text("From")
        TimeButton(window.start) { onChange(window.copy(start = it)) }
        Text("to")
        TimeButton(window.end) { onChange(window.copy(end = it)) }
    }
}

@Composable
private fun TimeButton(time: LocalTime, onPick: (LocalTime) -> Unit) {
    val context = LocalContext.current
    TextButton(onClick = {
        TimePickerDialog(context, { _, hour, minute -> onPick(LocalTime.of(hour, minute)) }, time.hour, time.minute, true).show()
    }) {
        Text(time.format(TIME_FORMAT), style = MaterialTheme.typography.titleMedium)
    }
}

@OptIn(ExperimentalLayoutApi::class)
@Composable
private fun DayChips(days: Set<DayOfWeek>, onChange: (Set<DayOfWeek>) -> Unit) {
    FlowRow(horizontalArrangement = Arrangement.spacedBy(4.dp)) {
        DayOfWeek.entries.forEach { day ->
            FilterChip(
                selected = day in days,
                onClick = { onChange(if (day in days) days - day else days + day) },
                label = { Text(day.getDisplayName(TextStyle.SHORT, Locale.getDefault())) },
            )
        }
    }
}

/** A whole number in [range]. It can be emptied while typing; [value] only changes for one that fits. */
@Composable
private fun NumberField(label: String, value: Int, range: IntRange, onChange: (Int) -> Unit) {
    var text by rememberSaveable { mutableStateOf(value.toString()) }
    LaunchedEffect(value) {
        if (text.toIntOrNull() in range) text = value.toString()
    }
    OutlinedTextField(
        value = text,
        onValueChange = { typed ->
            text = typed.filter(Char::isDigit).take(6)
            text.toIntOrNull()?.takeIf { it in range }?.let(onChange)
        },
        label = { Text(label) },
        isError = text.toIntOrNull() !in range,
        supportingText = { if (text.toIntOrNull() !in range) Text("${range.first} to ${range.last}") },
        singleLine = true,
        keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Number),
        modifier = Modifier
            .fillMaxWidth()
            .onFocusChanged { if (!it.isFocused) text = value.toString() },
    )
}

@Composable
private fun LanguageDialog(onPick: (WatchLanguage) -> Unit, onDismiss: () -> Unit) {
    AlertDialog(
        onDismissRequest = onDismiss,
        title = { Text("Watch language") },
        text = {
            LazyColumn {
                items(WatchLanguage.entries) { language ->
                    Text(
                        text = languageName(language),
                        modifier = Modifier
                            .fillMaxWidth()
                            .clickable { onPick(language) }
                            .padding(vertical = 12.dp),
                    )
                }
            }
        },
        confirmButton = { TextButton(onClick = onDismiss) { Text("Cancel") } },
    )
}

/** The language's own name, e.g. "Português". */
private fun languageName(language: WatchLanguage): String {
    val locale = Locale.forLanguageTag(language.languageTag)
    return locale.getDisplayName(locale).replaceFirstChar { it.titlecase(locale) }
}

private val TIME_FORMAT: DateTimeFormatter = DateTimeFormatter.ofPattern("HH:mm")
private const val MAX_ALARM_LABEL_CHARS = 8
private val HEART_RATE_LIMITS = (90..180 step 10).toList() // the vendor app's choices
