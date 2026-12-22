package io.github.pegacha.retrowatch.ui

import androidx.compose.foundation.Canvas
import androidx.compose.foundation.gestures.detectHorizontalDragGestures
import androidx.compose.foundation.gestures.detectTapGestures
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.material3.MaterialTheme
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.CornerRadius
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.Path
import androidx.compose.ui.graphics.PathEffect
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.graphics.StrokeJoin
import androidx.compose.ui.graphics.drawscope.DrawScope
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.graphics.drawscope.clipRect
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.drawText
import androidx.compose.ui.text.rememberTextMeasurer
import androidx.compose.ui.unit.dp
import io.github.pegacha.retrowatch.battery.BatteryAnalysis
import io.github.pegacha.retrowatch.battery.BatteryForecast
import io.github.pegacha.retrowatch.battery.BatteryReading
import kotlin.math.abs
import java.time.Duration
import java.time.Instant
import java.time.ZoneId
import java.time.format.DateTimeFormatter

/** How much of the past the chart shows. */
enum class ChartRange(val label: String, val span: Duration, val tickFormat: String) {
    DAY("Day", Duration.ofDays(1), "HH:mm"),
    WEEK("Week", Duration.ofDays(7), "EEE"),
    MONTH("Month", Duration.ofDays(30), "d MMM"),
}

/**
 * Battery level over [range], with the forecast as a dashed line to the right of "now" and
 * charging times shaded. Tap or drag across it to read a value.
 */
@Composable
fun BatteryChart(readings: List<BatteryReading>, forecast: BatteryForecast?, range: ChartRange, modifier: Modifier = Modifier) {
    val colors = MaterialTheme.colorScheme
    val labelStyle = MaterialTheme.typography.labelSmall.copy(color = colors.onSurfaceVariant)
    val tooltipStyle = MaterialTheme.typography.labelMedium.copy(color = colors.onSurface)
    val textMeasurer = rememberTextMeasurer()
    val now = remember(readings, range) { Instant.now() }
    val start = now.minus(range.span)
    val end = now.plus(range.span.dividedBy(4)) // room for the forecast
    val tickFormat = remember(range) { DateTimeFormatter.ofPattern(range.tickFormat).withZone(ZoneId.systemDefault()) }
    val tooltipFormat = remember { DateTimeFormatter.ofPattern("EEE HH:mm").withZone(ZoneId.systemDefault()) }
    // The reading just before the window too, so the line enters from the left edge.
    val shown = remember(readings, start) {
        val firstInside = readings.indexOfFirst { it.time >= start }
        if (firstInside < 0) readings.takeLast(1) else readings.drop(maxOf(firstInside - 1, 0))
    }
    var touchX by remember { mutableStateOf<Float?>(null) }

    Canvas(
        modifier = modifier
            .fillMaxWidth()
            .height(190.dp)
            .pointerInput(Unit) { detectTapGestures { touchX = if (touchX == null) it.x else null } }
            .pointerInput(Unit) { detectHorizontalDragGestures { change, _ -> touchX = change.position.x } }
            .semantics { contentDescription = describe(shown, forecast) },
    ) {
        val plot = PlotArea(
            left = 36.dp.toPx(),
            top = 8.dp.toPx(),
            right = size.width - 4.dp.toPx(),
            bottom = size.height - 22.dp.toPx(),
            start = start,
            end = end,
        )

        // Recessive grid: 0, 50 and 100 %.
        for (percent in listOf(0, 50, 100)) {
            val y = plot.y(percent.toDouble())
            drawLine(colors.outlineVariant, Offset(plot.left, y), Offset(plot.right, y), strokeWidth = 1.dp.toPx())
            val label = textMeasurer.measure("$percent%", labelStyle)
            drawText(label, topLeft = Offset(0f, y - label.size.height / 2))
        }

        // Time labels along the bottom, and a hairline at "now".
        for (step in 0..3) {
            val time = start.plus(range.span.multipliedBy(step.toLong()).dividedBy(3))
            val label = textMeasurer.measure(if (step == 3) "now" else tickFormat.format(time), labelStyle)
            val x = (plot.x(time) - label.size.width / 2).coerceIn(plot.left, maxOf(plot.left, size.width - label.size.width))
            drawText(label, topLeft = Offset(x, plot.bottom + 4.dp.toPx()))
        }
        val nowX = plot.x(now)
        drawLine(colors.outline, Offset(nowX, plot.top), Offset(nowX, plot.bottom), strokeWidth = 1.dp.toPx())

        clipRect(plot.left, plot.top, plot.right, plot.bottom) {
            drawCharging(shown, plot, colors.onSurface.copy(alpha = 0.08f))
            drawLevel(shown, plot, colors.primary)
            drawForecast(shown.lastOrNull(), forecast, now, plot, colors.primary.copy(alpha = 0.7f))
        }

        touchX?.let { x ->
            val nearest = shown.filter { it.time >= start }.minByOrNull { abs(plot.x(it.time) - x) } ?: return@let
            val point = Offset(plot.x(nearest.time), plot.y(nearest.percent.toDouble()))
            drawLine(colors.onSurfaceVariant, Offset(point.x, plot.top), Offset(point.x, plot.bottom), strokeWidth = 1.dp.toPx())
            drawCircle(colors.surface, radius = 6.dp.toPx(), center = point)
            drawCircle(colors.primary, radius = 4.dp.toPx(), center = point)

            val text = "${tooltipFormat.format(nearest.time)} · ${nearest.percent}%" + if (nearest.charging) " · charging" else ""
            val label = textMeasurer.measure(text, tooltipStyle)
            val padding = 6.dp.toPx()
            val boxSize = Size(label.size.width + padding * 2, label.size.height + padding * 2)
            val boxLeft = (point.x - boxSize.width / 2).coerceIn(plot.left, maxOf(plot.left, plot.right - boxSize.width))
            val boxTop = if (point.y - boxSize.height - 8.dp.toPx() > plot.top) point.y - boxSize.height - 8.dp.toPx() else point.y + 8.dp.toPx()
            drawRoundRect(colors.surfaceContainerHighest, Offset(boxLeft, boxTop), boxSize, CornerRadius(padding))
            drawText(label, topLeft = Offset(boxLeft + padding, boxTop + padding))
        }
    }
}

/** Maps times and percentages to pixels. */
private class PlotArea(val left: Float, val top: Float, val right: Float, val bottom: Float, val start: Instant, val end: Instant) {
    private val spanMillis = (end.toEpochMilli() - start.toEpochMilli()).toFloat()

    fun x(time: Instant): Float = left + (right - left) * ((time.toEpochMilli() - start.toEpochMilli()) / spanMillis)

    fun y(percent: Double): Float = bottom - (bottom - top) * (percent / 100.0).toFloat()
}

private fun DrawScope.drawLevel(readings: List<BatteryReading>, plot: PlotArea, color: Color) {
    if (readings.isEmpty()) return
    if (readings.size == 1) {
        drawCircle(color, radius = 4.dp.toPx(), center = Offset(plot.x(readings[0].time), plot.y(readings[0].percent.toDouble())))
        return
    }
    val path = Path()
    readings.forEachIndexed { index, reading ->
        val x = plot.x(reading.time)
        val y = plot.y(reading.percent.toDouble())
        if (index == 0) path.moveTo(x, y) else path.lineTo(x, y)
    }
    drawPath(path, color, style = Stroke(width = 2.dp.toPx(), cap = StrokeCap.Round, join = StrokeJoin.Round))
}

/** Shades from the reading before each charging one to it. */
private fun DrawScope.drawCharging(readings: List<BatteryReading>, plot: PlotArea, color: Color) {
    val charging = BatteryAnalysis.charging(readings)
    readings.zipWithNext().forEachIndexed { index, (before, after) ->
        if (charging[index + 1]) {
            val left = plot.x(before.time)
            drawRect(color, topLeft = Offset(left, plot.top), size = Size(plot.x(after.time) - left, plot.bottom - plot.top))
        }
    }
}

/** A dashed line from the latest reading down to 0 % at the forecast pace. */
private fun DrawScope.drawForecast(
    latest: BatteryReading?,
    forecast: BatteryForecast?,
    now: Instant,
    plot: PlotArea,
    color: Color,
) {
    val emptyAt = forecast?.emptyAt ?: return
    if (latest == null || emptyAt <= now) return
    // From "now", at the level the pace says it has fallen to since the latest reading.
    val hoursSince = Duration.between(latest.time, now).toMinutes() / 60.0
    val levelNow = (latest.percent - forecast.drainPerHour * hoursSince).coerceAtLeast(0.0)
    drawLine(
        color,
        start = Offset(plot.x(now), plot.y(levelNow)),
        end = Offset(plot.x(emptyAt), plot.y(0.0)),
        strokeWidth = 2.dp.toPx(),
        cap = StrokeCap.Round,
        pathEffect = PathEffect.dashPathEffect(floatArrayOf(6.dp.toPx(), 6.dp.toPx())),
    )
}

private fun describe(readings: List<BatteryReading>, forecast: BatteryForecast?): String {
    val latest = readings.lastOrNull() ?: return "Battery chart, no readings yet"
    val low = readings.minOf { it.percent }
    val high = readings.maxOf { it.percent }
    val pace = forecast?.let { ", using about %.0f%% a day".format(it.drainPerHour * 24) }.orEmpty()
    return "Battery chart: now ${latest.percent}%, between $low% and $high% in this range$pace"
}
