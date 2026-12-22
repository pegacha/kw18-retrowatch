package io.github.pegacha.retrowatch.ui

import android.content.Context
import android.graphics.Bitmap
import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.aspectRatio
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.Button
import androidx.compose.material3.DropdownMenu
import androidx.compose.material3.DropdownMenuItem
import androidx.compose.material3.FilterChip
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.key
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.produceState
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.FilterQuality
import androidx.compose.ui.graphics.asImageBitmap
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.unit.dp
import io.github.pegacha.retrowatch.R
import io.github.pegacha.retrowatch.face.AndroidGlyphs
import io.github.pegacha.retrowatch.face.GoogleFonts
import io.github.pegacha.retrowatch.protocol.FaceCommands
import io.github.pegacha.retrowatch.protocol.FaceDesign
import io.github.pegacha.retrowatch.protocol.FaceFile
import io.github.pegacha.retrowatch.protocol.FaceFont
import io.github.pegacha.retrowatch.protocol.FaceInfo
import io.github.pegacha.retrowatch.protocol.FaceTemplate
import io.github.pegacha.retrowatch.protocol.FaceTemplates
import io.github.pegacha.retrowatch.protocol.FaceTransfer
import io.github.pegacha.retrowatch.protocol.FaceValues
import io.github.pegacha.retrowatch.protocol.TextEffect
import io.github.pegacha.retrowatch.settings.WatchSettings
import java.io.IOException
import java.time.LocalDateTime
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext

/** The face's colours the picker changes: the original's two, or a template's four. */
private enum class FaceColour(val label: String) {
    DIGITS("Digits"),
    MAIN("Main"),
    ACCENT("Accent"),
    BACKGROUND("Background"),
    EFFECT("Effect"),
}

/**
 * The watch face, one panel: a choice of face (the watch's original, or a template), that face's
 * options, a preview drawn as the watch will draw it, and one button that puts it on the watch.
 * Only shown while the watch runs RetroWatch; faces other than the original need RetroWatch 31.
 */
@Composable
fun WatchFaceSection(
    settings: WatchSettings,
    batteryPercent: Int?,
    steps: Int?,
    onChange: (WatchSettings) -> Unit,
    googleFonts: GoogleFonts,
    faceSend: FaceSendState,
    connected: Boolean,
    takesFaces: Boolean,
    customFace: Boolean?,
    onPutOnWatch: () -> Unit,
) {
    val context = LocalContext.current
    val original = remember { loadBuiltInFace(context) }
    val values = previewValues(batteryPercent, steps)
    val design = settings.faceDesign
    val preview by produceState<FacePreview?>(
        null, settings.originalFace, design, settings.faceColour, settings.faceBackground, values,
    ) {
        value = withContext(Dispatchers.Default) {
            if (settings.originalFace) {
                original?.let {
                    val colours = mapOf(FaceCommands.MAIN_COLOUR to settings.faceColour, FaceCommands.BACKGROUND to settings.faceBackground)
                    FacePreview(bitmap(it.render(values, colours)))
                }
            } else {
                val downloaded = try {
                    design.googleFont?.let { googleFonts.forFace(it) }
                } catch (e: IOException) {
                    null
                }
                val built = FaceTemplates(AndroidGlyphs(downloaded), context.resources.configuration.locales[0]).build(design)
                FacePreview(
                    bitmap(FaceFile.parse(built.bytes).render(values)),
                    built.leftOut,
                    missingFont = design.googleFont.takeIf { downloaded == null },
                )
            }
        }
    }

    Section(title = "Watch face", icon = R.drawable.ic_tab_watch) {
        FaceChooser(settings, takesFaces, onChange)
        preview?.let { (bitmap, leftOut, missingFont) ->
            Image(
                bitmap = bitmap.asImageBitmap(),
                contentDescription = "Preview of the watch face",
                filterQuality = FilterQuality.None,
                modifier = Modifier
                    .fillMaxWidth()
                    .aspectRatio(FaceFile.WIDTH.toFloat() / FaceFile.HEIGHT)
                    .clip(RoundedCornerShape(8.dp)),
            )
            if (leftOut.isNotEmpty()) {
                PreviewProblem("No room for: " + leftOut.joinToString { it.label.lowercase() } + ".")
            }
            if (missingFont != null) {
                PreviewProblem("Couldn't download $missingFont: drawn in ${design.font.label} here.")
            }
        }
        if (settings.originalFace) {
            OriginalOptions(settings, onChange)
        } else {
            TemplateOptions(design, googleFonts) { onChange(settings.copy(faceDesign = it)) }
        }

        if (faceSend.sending) {
            Text("Sending… ${faceSend.percent}%")
        } else {
            Button(onClick = onPutOnWatch, enabled = connected && (settings.originalFace || takesFaces)) {
                Text("Put on the watch")
            }
        }
        faceSend.message?.let { Text(it, style = MaterialTheme.typography.bodyMedium) }
        customFace?.let { custom ->
            Text(
                if (custom) "The watch shows a face sent from the app." else "The watch shows its original face.",
                style = MaterialTheme.typography.bodySmall,
            )
        }
        if (!takesFaces) {
            Text(
                "Faces other than the original need RetroWatch ${FaceTransfer.FIRST_VERSION} or later on the watch.",
                style = MaterialTheme.typography.bodySmall,
            )
        }
    }
}

/** A face as the watch will draw it, and what couldn't be done as asked. */
private data class FacePreview(val bitmap: Bitmap, val leftOut: Set<FaceInfo> = emptySet(), val missingFont: String? = null)

@Composable
private fun PreviewProblem(text: String) {
    Text(text, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.error)
}

/** The face to put on the watch, from a drop-down list: the original, or one of the templates. */
@Composable
private fun FaceChooser(settings: WatchSettings, takesFaces: Boolean, onChange: (WatchSettings) -> Unit) {
    var open by remember { mutableStateOf(false) }
    val chosen = if (settings.originalFace) ORIGINAL_LABEL else settings.faceDesign.template.label
    Box {
        OutlinedTextField(
            value = chosen,
            onValueChange = {},
            readOnly = true,
            label = { Text("Face") },
            trailingIcon = { Text(if (open) "▴" else "▾") },
            modifier = Modifier.fillMaxWidth(),
        )
        // The field only shows the choice; a tap anywhere on it opens the list.
        Box(
            modifier = Modifier
                .matchParentSize()
                .clickable(onClickLabel = "Choose a face") { open = true },
        )
        DropdownMenu(expanded = open, onDismissRequest = { open = false }) {
            DropdownMenuItem(
                text = { Text(ORIGINAL_LABEL) },
                onClick = {
                    onChange(settings.copy(originalFace = true))
                    open = false
                },
            )
            for (template in FaceTemplate.entries) {
                DropdownMenuItem(
                    text = { Text(template.label) },
                    enabled = takesFaces,
                    onClick = {
                        onChange(settings.copy(originalFace = false, faceDesign = settings.faceDesign.copy(template = template)))
                        open = false
                    },
                )
            }
        }
    }
}

/** The original face: its digits' colour and its background. */
@Composable
private fun OriginalOptions(settings: WatchSettings, onChange: (WatchSettings) -> Unit) {
    var part by rememberSaveable { mutableStateOf(FaceColour.DIGITS) }
    val parts = listOf(FaceColour.DIGITS, FaceColour.BACKGROUND)
    val shown = if (part in parts) part else FaceColour.DIGITS
    val rgbOf = { p: FaceColour -> if (p == FaceColour.DIGITS) settings.faceColour else settings.faceBackground }
    ColourChoice(parts, shown, rgbOf, onPart = { part = it }) { rgb ->
        onChange(if (shown == FaceColour.DIGITS) settings.copy(faceColour = rgb) else settings.copy(faceBackground = rgb))
    }
    TextButton(onClick = {
        onChange(settings.copy(faceColour = FaceCommands.DEFAULT_MAIN_COLOUR, faceBackground = FaceCommands.DEFAULT_BACKGROUND))
    }) {
        Text("Back to the stock colours")
    }
}

/** A template's options: font, one text effect, what it shows, and its colours. */
@OptIn(ExperimentalLayoutApi::class)
@Composable
private fun TemplateOptions(design: FaceDesign, googleFonts: GoogleFonts, onChange: (FaceDesign) -> Unit) {
    FontChoice(design, googleFonts, onChange)
    ChoiceRow("Text effect", TextEffect.entries, design.effect, { it.label }) { onChange(design.copy(effect = it)) }

    Text("Show", style = MaterialTheme.typography.labelLarge)
    FlowRow(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
        FilterChip(selected = design.seconds, onClick = { onChange(design.copy(seconds = !design.seconds)) }, label = { Text("Seconds") })
        for (info in FaceInfo.entries) {
            val shown = info in design.info
            FilterChip(
                selected = shown,
                onClick = { onChange(design.copy(info = if (shown) design.info - info else design.info + info)) },
                label = { Text(info.label) },
            )
        }
    }

    var part by rememberSaveable { mutableStateOf(FaceColour.MAIN) }
    val parts = listOfNotNull(FaceColour.MAIN, FaceColour.ACCENT, FaceColour.BACKGROUND, FaceColour.EFFECT.takeIf { design.effect != TextEffect.NONE })
    val shown = if (part in parts) part else FaceColour.MAIN
    ColourChoice(parts, shown, { design.colourOf(it) }, onPart = { part = it }) { onChange(design.withColour(shown, it)) }
}

/** The phone's own fonts, and one from Google Fonts. */
@OptIn(ExperimentalLayoutApi::class)
@Composable
private fun FontChoice(design: FaceDesign, googleFonts: GoogleFonts, onChange: (FaceDesign) -> Unit) {
    var picking by rememberSaveable { mutableStateOf(false) }
    Text("Font", style = MaterialTheme.typography.labelLarge)
    FlowRow(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
        for (font in FaceFont.entries) {
            FilterChip(
                selected = design.googleFont == null && font == design.font,
                onClick = { onChange(design.copy(font = font, googleFont = null)) },
                label = { Text(font.label) },
            )
        }
        FilterChip(
            selected = design.googleFont != null,
            onClick = { picking = true },
            label = { Text(design.googleFont?.let { "$it…" } ?: "Google Fonts…") },
        )
    }
    if (picking) {
        GoogleFontPicker(
            fonts = googleFonts,
            chosen = design.googleFont,
            onPick = {
                onChange(design.copy(googleFont = it))
                picking = false
            },
            onClose = { picking = false },
        )
    }
}

@OptIn(ExperimentalLayoutApi::class)
@Composable
private fun ColourChoice(
    parts: List<FaceColour>,
    shown: FaceColour,
    rgbOf: (FaceColour) -> Int,
    onPart: (FaceColour) -> Unit,
    onPick: (Int) -> Unit,
) {
    Text("Colours", style = MaterialTheme.typography.labelLarge)
    FlowRow(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
        for (option in parts) {
            FilterChip(
                selected = option == shown,
                onClick = { onPart(option) },
                label = { Text(option.label) },
                leadingIcon = { ColourDot(rgbOf(option)) },
            )
        }
    }
    // A picker of its own for each part, so each starts from its own colour.
    key(shown) { ColourPicker(rgb = rgbOf(shown), onPick = onPick) }
}

@OptIn(ExperimentalLayoutApi::class)
@Composable
private fun <T> ChoiceRow(title: String, options: List<T>, chosen: T, label: (T) -> String, onPick: (T) -> Unit) {
    Text(title, style = MaterialTheme.typography.labelLarge)
    FlowRow(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
        for (option in options) {
            FilterChip(selected = option == chosen, onClick = { onPick(option) }, label = { Text(label(option)) })
        }
    }
}

private fun FaceDesign.colourOf(part: FaceColour) = when (part) {
    FaceColour.ACCENT -> accent
    FaceColour.BACKGROUND -> background
    FaceColour.EFFECT -> effectColour
    else -> main
}

private fun FaceDesign.withColour(part: FaceColour, rgb: Int) = when (part) {
    FaceColour.ACCENT -> copy(accent = rgb)
    FaceColour.BACKGROUND -> copy(background = rgb)
    FaceColour.EFFECT -> copy(effectColour = rgb)
    else -> copy(main = rgb)
}

@Composable
private fun ColourDot(rgb: Int) {
    Box(
        modifier = Modifier
            .size(18.dp)
            .clip(CircleShape)
            .background(Color(0xFF000000.toInt() or rgb))
            .border(1.dp, MaterialTheme.colorScheme.outline, CircleShape),
    )
}

private const val ORIGINAL_LABEL = "Original"

private fun loadBuiltInFace(context: Context): FaceFile? = runCatching {
    FaceFile.parse(context.assets.open("faces/digital.rwf").use { it.readBytes() })
}.getOrNull()

private fun bitmap(pixels: IntArray): Bitmap = Bitmap.createBitmap(pixels, FaceFile.WIDTH, FaceFile.HEIGHT, Bitmap.Config.ARGB_8888)

/** The time now (to the minute, so a preview isn't redrawn every second), today's steps, the battery. */
private fun previewValues(batteryPercent: Int?, steps: Int?): FaceValues {
    val now = LocalDateTime.now().withSecond(0).withNano(0)
    return FaceValues(
        hour = now.hour,
        minute = now.minute,
        second = 0,
        month = now.monthValue,
        day = now.dayOfMonth,
        steps = steps ?: 0,
        batteryPercent = batteryPercent ?: 100,
        bluetooth = true,
        charging = false,
        weatherCode = 1,
        celsius = 21,
        fahrenheit = false,
        hour24 = now.hour,
        weekday = now.dayOfWeek.value % 7,
        year = now.year,
        heartRate = 72,
    )
}
