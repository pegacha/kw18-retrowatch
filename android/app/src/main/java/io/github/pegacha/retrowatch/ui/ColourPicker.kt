package io.github.pegacha.retrowatch.ui

import androidx.compose.foundation.Canvas
import androidx.compose.foundation.gestures.awaitEachGesture
import androidx.compose.foundation.gestures.awaitFirstDown
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clipToBounds
import androidx.compose.ui.geometry.CornerRadius
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.drawscope.DrawScope
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.input.pointer.PointerInputChange
import androidx.compose.ui.input.pointer.PointerInputScope
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.input.pointer.positionChange
import androidx.compose.ui.text.input.KeyboardCapitalization
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.unit.IntSize
import androidx.compose.ui.unit.dp

/**
 * A colour picker: a square for saturation (across) and brightness (down), a hue bar,
 * and a hex field. [rgb] is RGB888; [onPick] gets each new colour while dragging.
 */
@Composable
fun ColourPicker(rgb: Int, onPick: (Int) -> Unit, modifier: Modifier = Modifier) {
    // Hue is kept apart from the colour, so it survives dragging to white or black.
    var hue by remember { mutableFloatStateOf(hsvOf(rgb)[0]) }
    var lastPicked by remember { mutableStateOf(rgb) }
    if (rgb != lastPicked) {
        // Changed from outside (the hex field or a reset): follow it.
        val hsv = hsvOf(rgb)
        if (hsv[1] > 0f && hsv[2] > 0f) hue = hsv[0]
        lastPicked = rgb
    }
    val hsv = hsvOf(rgb)
    val pick = { newRgb: Int ->
        lastPicked = newRgb
        onPick(newRgb)
    }

    Column(modifier = modifier, verticalArrangement = Arrangement.spacedBy(12.dp)) {
        SaturationValueSquare(hue, hsv[1], hsv[2]) { saturation, value ->
            pick(rgbOf(hue, saturation, value))
        }
        HueBar(hue) { newHue ->
            hue = newHue
            pick(rgbOf(newHue, hsv[1], hsv[2]))
        }
        HexField(rgb, pick)
    }
}

@Composable
private fun SaturationValueSquare(hue: Float, saturation: Float, value: Float, onPick: (Float, Float) -> Unit) {
    // The touch handler outlives recompositions: it must call the latest onPick.
    val currentOnPick by rememberUpdatedState(onPick)
    Canvas(
        modifier = Modifier
            .fillMaxWidth()
            .height(160.dp)
            .semantics { contentDescription = "Saturation and brightness" }
            .clipToBounds()
            .pointerInput(Unit) {
                trackTouch { position, size ->
                    currentOnPick(fraction(position.x, size.width), 1f - fraction(position.y, size.height))
                }
            },
    ) {
        val corner = CornerRadius(8.dp.toPx())
        drawRoundRect(Brush.horizontalGradient(listOf(Color.White, hueColour(hue))), cornerRadius = corner)
        drawRoundRect(Brush.verticalGradient(listOf(Color.Transparent, Color.Black)), cornerRadius = corner)
        drawThumb(Offset(saturation * size.width, (1f - value) * size.height))
    }
}

@Composable
private fun HueBar(hue: Float, onPick: (Float) -> Unit) {
    val currentOnPick by rememberUpdatedState(onPick)
    Canvas(
        modifier = Modifier
            .fillMaxWidth()
            .height(28.dp)
            .semantics { contentDescription = "Hue" }
            .pointerInput(Unit) {
                trackTouch { position, size -> currentOnPick(fraction(position.x, size.width) * 360f) }
            },
    ) {
        val hues = (0..6).map { hueColour(it * 60f) }
        drawRoundRect(Brush.horizontalGradient(hues), cornerRadius = CornerRadius(size.height / 2))
        drawThumb(Offset(hue / 360f * size.width, size.height / 2))
    }
}

@Composable
private fun HexField(rgb: Int, onPick: (Int) -> Unit) {
    var text by remember(rgb) { mutableStateOf(hexOf(rgb)) }
    OutlinedTextField(
        value = text,
        onValueChange = { typed ->
            text = typed.uppercase().filter { it in "#0123456789ABCDEF" }.take(7)
            parseHex(text)?.let(onPick)
        },
        label = { Text("Hex") },
        singleLine = true,
        isError = parseHex(text) == null,
        keyboardOptions = KeyboardOptions(
            capitalization = KeyboardCapitalization.Characters,
            keyboardType = KeyboardType.Ascii,
        ),
        modifier = Modifier.fillMaxWidth(),
    )
}

/** Calls [onTouch] on the first touch and while it moves, and keeps the drag from scrolling the page. */
private suspend fun PointerInputScope.trackTouch(onTouch: (Offset, IntSize) -> Unit) {
    awaitEachGesture {
        val down = awaitFirstDown()
        onTouch(down.position, size)
        down.consume()
        while (true) {
            val event = awaitPointerEvent()
            val change: PointerInputChange = event.changes.firstOrNull { it.id == down.id } ?: break
            if (!change.pressed) break
            if (change.positionChange() != Offset.Zero) {
                onTouch(change.position, size)
                change.consume()
            }
        }
    }
}

private fun DrawScope.drawThumb(centre: Offset) {
    val radius = 9.dp.toPx()
    drawCircle(Color.Black, radius + 1.dp.toPx(), centre, style = Stroke(1.dp.toPx()))
    drawCircle(Color.White, radius, centre, style = Stroke(3.dp.toPx()))
}

private fun fraction(position: Float, length: Int): Float = (position / length).coerceIn(0f, 1f)

private fun hueColour(hue: Float): Color = Color.hsv(hue.coerceIn(0f, 360f), 1f, 1f)

private fun hsvOf(rgb: Int): FloatArray {
    val hsv = FloatArray(3)
    android.graphics.Color.colorToHSV(0xFF000000.toInt() or rgb, hsv)
    return hsv
}

private fun rgbOf(hue: Float, saturation: Float, value: Float): Int =
    android.graphics.Color.HSVToColor(floatArrayOf(hue.coerceIn(0f, 359.99f), saturation, value)) and 0xFFFFFF

private fun hexOf(rgb: Int): String = "#%06X".format(rgb and 0xFFFFFF)

/** `#RRGGBB` or `RRGGBB` to RGB888, or null. */
internal fun parseHex(text: String): Int? {
    val digits = text.removePrefix("#")
    if (digits.length != 6) return null
    return digits.toIntOrNull(16)
}
