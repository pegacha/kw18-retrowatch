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
import androidx.compose.material3.FilterChip
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.key
import androidx.compose.runtime.mutableStateOf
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
import io.github.pegacha.retrowatch.protocol.FaceCommands
import io.github.pegacha.retrowatch.protocol.FaceFile
import io.github.pegacha.retrowatch.protocol.FaceValues
import io.github.pegacha.retrowatch.settings.WatchSettings
import java.time.LocalDateTime

/** The first RetroWatch version that draws picture pixels of 0 in the background colour. */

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
            "Sent when you save, and again each time the watch connects. The watch keeps them until it restarts.",
            style = MaterialTheme.typography.bodySmall,
        )
    }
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
    val now = LocalDateTime.now()
    val values = FaceValues(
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
    )
    val pixels = face.render(values, mapOf(FaceCommands.MAIN_COLOUR to colour, FaceCommands.BACKGROUND to background))
    return Bitmap.createBitmap(pixels, FaceFile.WIDTH, FaceFile.HEIGHT, Bitmap.Config.ARGB_8888)
}
