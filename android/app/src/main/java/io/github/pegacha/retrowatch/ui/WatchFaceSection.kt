package io.github.pegacha.retrowatch.ui

import android.content.Context
import android.graphics.Bitmap
import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.border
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
import androidx.compose.material3.FilterChip
import androidx.compose.material3.MaterialTheme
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
import io.github.pegacha.retrowatch.protocol.BuiltFace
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
import java.time.LocalDateTime
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext

/** Which of the face's colours the picker changes. */
private enum class FacePart(val label: String) { DIGITS("Digits"), BACKGROUND("Background") }

/**
 * The RetroWatch face: a preview drawn from the same face file the watch has, and its colours.
 * Only shown while the watch runs RetroWatch; the stock firmware's faces can't change colour.
 */
@OptIn(ExperimentalLayoutApi::class)
@Composable
fun WatchFaceSection(
    settings: WatchSettings,
    batteryPercent: Int?,
    steps: Int?,
    onChange: (WatchSettings) -> Unit,
    faceSend: FaceSendState,
    canSendFaces: Boolean,
    onSendFace: (FaceDesign) -> Unit,
    onUseBuiltInFace: () -> Unit,
) {
    val context = LocalContext.current
    val face = remember { loadBuiltInFace(context) }
    var part by rememberSaveable { mutableStateOf(FacePart.DIGITS) }

    if (face != null) {
        Section(title = "Preview", icon = R.drawable.ic_tab_watch) {
            val preview = remember(settings.faceColour, settings.faceBackground, batteryPercent, steps) {
                previewBitmap(face, settings.faceColour, settings.faceBackground, batteryPercent, steps)
            }
            Image(
                bitmap = preview.asImageBitmap(),
                contentDescription = "Preview of the watch face",
                filterQuality = FilterQuality.None,
                modifier = Modifier
                    .fillMaxWidth()
                    .aspectRatio(FaceFile.WIDTH.toFloat() / FaceFile.HEIGHT)
                    .clip(RoundedCornerShape(8.dp)),
            )
        }
    }
    Section(title = "Colours", icon = R.drawable.ic_display) {
        FlowRow(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
            for (option in FacePart.entries) {
                val rgb = if (option == FacePart.DIGITS) settings.faceColour else settings.faceBackground
                FilterChip(
                    selected = option == part,
                    onClick = { part = option },
                    label = { Text(option.label) },
                    leadingIcon = { ColourDot(rgb) },
                )
            }
        }
        // A picker of its own for each part, so each starts from its own colour.
        key(part) {
            ColourPicker(
                rgb = if (part == FacePart.DIGITS) settings.faceColour else settings.faceBackground,
                onPick = { rgb ->
                    onChange(
                        if (part == FacePart.DIGITS) settings.copy(faceColour = rgb) else settings.copy(faceBackground = rgb),
                    )
                },
            )
        }
        TextButton(onClick = {
            onChange(
                settings.copy(
                    faceColour = FaceCommands.DEFAULT_MAIN_COLOUR,
                    faceBackground = FaceCommands.DEFAULT_BACKGROUND,
                ),
            )
        }) {
            Text("Back to the stock colours")
        }
        Text(
            "For the built-in face. Sent when you save, and again each time the watch connects.",
            style = MaterialTheme.typography.bodySmall,
        )
    }
    OwnFaceSection(
        design = settings.faceDesign,
        onChange = { onChange(settings.copy(faceDesign = it)) },
        values = previewValues(batteryPercent, steps),
        faceSend = faceSend,
        canSend = canSendFaces,
        onSend = onSendFace,
        onUseBuiltIn = onUseBuiltInFace,
    )
}

/** Which of a made face's colours the picker changes. */
private enum class DesignColour(val label: String) { MAIN("Main"), ACCENT("Accent"), BACKGROUND("Background"), EFFECT("Effect") }

/**
 * A face made from a template: its options, a preview drawn as the watch will draw it, and the
 * buttons that send it (RetroWatch 31 and later) or go back to the built-in face.
 */
@OptIn(ExperimentalLayoutApi::class)
@Composable
private fun OwnFaceSection(
    design: FaceDesign,
    onChange: (FaceDesign) -> Unit,
    values: FaceValues,
    faceSend: FaceSendState,
    canSend: Boolean,
    onSend: (FaceDesign) -> Unit,
    onUseBuiltIn: () -> Unit,
) {
    val context = LocalContext.current
    val built by produceState<Pair<Bitmap, BuiltFace>?>(null, design, values) {
        value = withContext(Dispatchers.Default) {
            val face = FaceTemplates(AndroidGlyphs, context.resources.configuration.locales[0]).build(design)
            val pixels = FaceFile.parse(face.bytes).render(values)
            Bitmap.createBitmap(pixels, FaceFile.WIDTH, FaceFile.HEIGHT, Bitmap.Config.ARGB_8888) to face
        }
    }
    var colourPart by rememberSaveable { mutableStateOf(DesignColour.MAIN) }

    Section(title = "Your own face", icon = R.drawable.ic_tab_watch) {
        built?.let { (bitmap, face) ->
            Image(
                bitmap = bitmap.asImageBitmap(),
                contentDescription = "Preview of your face",
                filterQuality = FilterQuality.None,
                modifier = Modifier
                    .fillMaxWidth()
                    .aspectRatio(FaceFile.WIDTH.toFloat() / FaceFile.HEIGHT)
                    .clip(RoundedCornerShape(8.dp)),
            )
            if (face.leftOut.isNotEmpty()) {
                Text(
                    "No room for: " + face.leftOut.joinToString { it.label.lowercase() } + ".",
                    style = MaterialTheme.typography.bodySmall,
                    color = MaterialTheme.colorScheme.error,
                )
            }
        }
        ChoiceRow("Style", FaceTemplate.entries, design.template, { it.label }) { onChange(design.copy(template = it)) }
        ChoiceRow("Font", FaceFont.entries, design.font, { it.label }) { onChange(design.copy(font = it)) }
        ChoiceRow("Text effect", TextEffect.entries, design.effect, { it.label }) { onChange(design.copy(effect = it)) }

        Text("Show", style = MaterialTheme.typography.labelLarge)
        FlowRow(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
            FilterChip(
                selected = design.seconds,
                onClick = { onChange(design.copy(seconds = !design.seconds)) },
                label = { Text("Seconds") },
            )
            for (info in FaceInfo.entries) {
                val shown = info in design.info
                FilterChip(
                    selected = shown,
                    onClick = { onChange(design.copy(info = if (shown) design.info - info else design.info + info)) },
                    label = { Text(info.label) },
                )
            }
        }

        Text("Colours", style = MaterialTheme.typography.labelLarge)
        val parts = DesignColour.entries.filter { it != DesignColour.EFFECT || design.effect != TextEffect.NONE }
        val part = if (colourPart in parts) colourPart else DesignColour.MAIN
        FlowRow(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
            for (option in parts) {
                FilterChip(
                    selected = option == part,
                    onClick = { colourPart = option },
                    label = { Text(option.label) },
                    leadingIcon = { ColourDot(design.colourOf(option)) },
                )
            }
        }
        key(part) {
            ColourPicker(rgb = design.colourOf(part), onPick = { onChange(design.withColour(part, it)) })
        }

        if (faceSend.sending) {
            Text("Sending… ${faceSend.percent}%")
        } else {
            FlowRow(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                Button(onClick = { onSend(design) }, enabled = canSend) { Text("Send to the watch") }
                TextButton(onClick = onUseBuiltIn, enabled = canSend) { Text("Back to the built-in face") }
            }
        }
        faceSend.message?.let { Text(it, style = MaterialTheme.typography.bodyMedium) }
        if (!canSend) {
            Text(
                "Sending a face needs RetroWatch ${FaceTransfer.FIRST_VERSION} or later on the watch.",
                style = MaterialTheme.typography.bodySmall,
            )
        }
    }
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

private fun FaceDesign.colourOf(part: DesignColour) = when (part) {
    DesignColour.MAIN -> main
    DesignColour.ACCENT -> accent
    DesignColour.BACKGROUND -> background
    DesignColour.EFFECT -> effectColour
}

private fun FaceDesign.withColour(part: DesignColour, rgb: Int) = when (part) {
    DesignColour.MAIN -> copy(main = rgb)
    DesignColour.ACCENT -> copy(accent = rgb)
    DesignColour.BACKGROUND -> copy(background = rgb)
    DesignColour.EFFECT -> copy(effectColour = rgb)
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

private fun loadBuiltInFace(context: Context): FaceFile? = runCatching {
    FaceFile.parse(context.assets.open("faces/digital.rwf").use { it.readBytes() })
}.getOrNull()

/** The face with the time now, today's steps and the battery if the watch has said them. */
private fun previewBitmap(
    face: FaceFile,
    colour: Int,
    background: Int,
    batteryPercent: Int?,
    steps: Int?,
): Bitmap {
    val values = previewValues(batteryPercent, steps)
    val pixels = face.render(values, mapOf(FaceCommands.MAIN_COLOUR to colour, FaceCommands.BACKGROUND to background))
    return Bitmap.createBitmap(pixels, FaceFile.WIDTH, FaceFile.HEIGHT, Bitmap.Config.ARGB_8888)
}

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
