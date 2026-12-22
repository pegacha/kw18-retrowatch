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
 * Draws a face's text with Android's own fonts, or [downloaded] in their place: smoothly, then cut to 1 bit where a pixel is at
 * least half covered (less for very thin fonts), as the watch shows it.
 */
class AndroidGlyphs(private val downloaded: Typeface? = null) : GlyphRenderer {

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
            typeface = downloaded ?: typeface(font)
            textSize = sizePx.toFloat()
        }
        // Some fonts' strokes reach past the letter's own width and height.
        val metrics = paint.fontMetricsInt
        val overhang = sizePx / 4
        val width = (ceil(paint.measureText(text)).toInt() + 2 * overhang).coerceIn(1, 255)
        val height = (metrics.bottom - metrics.top).coerceIn(1, 255)
        val bitmap = Bitmap.createBitmap(width, height, Bitmap.Config.ALPHA_8)
        Canvas(bitmap).drawText(text, overhang.toFloat(), -metrics.top.toFloat(), paint)
        // Rows may be padded: read them by the bitmap's own stride.
        val stride = bitmap.rowBytes
        val alpha = ByteArray(stride * height)
        bitmap.copyPixelsToBuffer(ByteBuffer.wrap(alpha))
        bitmap.recycle()
        fun coverage(x: Int, y: Int) = alpha[y * stride + x].toInt() and 0xFF

        // Strokes thinner than a pixel never cover half of one: there, whatever covers as
        // much as this text's average counts.
        val inked = alpha.map { it.toInt() and 0xFF }.filter { it > 0 }
        val threshold = if (inked.isEmpty()) HALF else inked.average().toInt().coerceIn(1, HALF)
        val mask = Mask(width, height)
        for (y in 0 until height) for (x in 0 until width) {
            mask[x, y] = coverage(x, y) >= threshold
        }
        return mask
    }

    private companion object {
        const val HALF = 128
    }
}
