package io.github.pegacha.retrowatch.face

import android.graphics.Bitmap
import android.graphics.Canvas
import android.graphics.Paint
import android.graphics.Typeface
import io.github.pegacha.retrowatch.protocol.FaceFont
import io.github.pegacha.retrowatch.protocol.GlyphRenderer
import io.github.pegacha.retrowatch.protocol.Mask
import java.nio.ByteBuffer
import kotlin.math.ceil

/**
 * Draws a face's text with Android's own fonts: smoothly, then cut to 1 bit where a pixel is at
 * least half covered, as the watch shows it.
 */
object AndroidGlyphs : GlyphRenderer {

    private fun typeface(font: FaceFont): Typeface = when (font) {
        FaceFont.SANS -> Typeface.create("sans-serif", Typeface.BOLD)
        FaceFont.CONDENSED -> Typeface.create("sans-serif-condensed", Typeface.BOLD)
        FaceFont.BLACK -> Typeface.create("sans-serif-black", Typeface.NORMAL)
        FaceFont.SERIF -> Typeface.create("serif", Typeface.BOLD)
        FaceFont.MONO -> Typeface.create("monospace", Typeface.BOLD)
        FaceFont.TYPEWRITER -> Typeface.create("serif-monospace", Typeface.BOLD)
        FaceFont.CASUAL -> Typeface.create("casual", Typeface.BOLD)
        FaceFont.CURSIVE -> Typeface.create("cursive", Typeface.BOLD)
    }

    override fun render(text: String, font: FaceFont, sizePx: Int): Mask {
        val paint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            typeface = typeface(font)
            textSize = sizePx.toFloat()
        }
        val metrics = paint.fontMetricsInt
        val width = ceil(paint.measureText(text)).toInt().coerceIn(1, 255)
        val height = (metrics.descent - metrics.ascent).coerceIn(1, 255)
        val bitmap = Bitmap.createBitmap(width, height, Bitmap.Config.ALPHA_8)
        Canvas(bitmap).drawText(text, 0f, -metrics.ascent.toFloat(), paint)
        // Rows may be padded: read them by the bitmap's own stride.
        val stride = bitmap.rowBytes
        val alpha = ByteArray(stride * height)
        bitmap.copyPixelsToBuffer(ByteBuffer.wrap(alpha))
        bitmap.recycle()
        val mask = Mask(width, height)
        for (y in 0 until height) for (x in 0 until width) {
            mask[x, y] = (alpha[y * stride + x].toInt() and 0xFF) >= HALF
        }
        return mask
    }

    private const val HALF = 128
}
