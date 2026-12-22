package io.github.pegacha.retrowatch.face

import android.content.Context
import android.graphics.Typeface
import java.io.ByteArrayOutputStream
import java.io.File
import java.io.IOException
import java.net.HttpURLConnection
import java.net.URL
import java.net.URLEncoder
import java.util.concurrent.ConcurrentHashMap
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext

/** A family on Google Fonts. [weight] is the one nearest to bold it comes in. */
data class GoogleFont(val family: String, val category: String, val weight: Int)

/**
 * Fonts from fonts.google.com for the watch faces. The list of families comes with the app
 * (tools/google_fonts.py); the fonts are downloaded when they're shown or chosen, cut down by
 * Google to the letters asked for, and kept.
 */
class GoogleFonts(private val context: Context) {

    val list: List<GoogleFont> by lazy {
        context.assets.open(LIST_ASSET).bufferedReader().useLines { lines ->
            lines.map { it.split('\t') }.filter { it.size == 3 }.map { (family, category, weight) ->
                GoogleFont(family, category, weight.toInt())
            }.toList()
        }
    }

    private val loaded = ConcurrentHashMap<File, Typeface>()

    /** The font with its name's letters and the digits only, to show it in a list. */
    suspend fun sample(font: GoogleFont): Typeface = load(font, File(context.cacheDir, "fonts"), font.family + DIGITS)

    /** The font with every letter a face uses. Throws [IOException] if it isn't on the phone and can't be downloaded. */
    suspend fun forFace(family: String): Typeface = withContext(Dispatchers.IO) {
        val font = list.firstOrNull { it.family == family } ?: throw IOException("$family isn't on the list")
        load(font, File(context.filesDir, "fonts"), FACE_LETTERS)
    }

    private suspend fun load(font: GoogleFont, folder: File, letters: String): Typeface = withContext(Dispatchers.IO) {
        val file = File(folder, font.family.replace(' ', '_') + ".ttf")
        loaded[file]?.let { return@withContext it }
        if (!file.exists()) {
            val data = download(font, letters)
            folder.mkdirs()
            // Under its own name only once it's whole.
            val part = File.createTempFile("font", null, folder)
            part.writeBytes(data)
            if (!part.renameTo(file)) throw IOException("couldn't save ${font.family}")
        }
        val typeface = try {
            Typeface.createFromFile(file)
        } catch (e: RuntimeException) {
            file.delete()
            throw IOException("${font.family} isn't a font Android can read", e)
        }
        loaded[file] = typeface
        typeface
    }

    private fun download(font: GoogleFont, letters: String): ByteArray {
        val css = String(fetch("$CSS_URL?family=${encode(font.family)}:wght@${font.weight}&text=${encode(letters)}"))
        val url = FONT_URL.find(css)?.groupValues?.get(1) ?: throw IOException("Google Fonts sent no link for ${font.family}")
        return fetch(url)
    }

    private fun fetch(url: String): ByteArray {
        val connection = URL(url).openConnection() as HttpURLConnection
        // Google answers an unknown client with plain TrueType, which Android can read.
        connection.setRequestProperty("User-Agent", "RetroWatch")
        connection.connectTimeout = TIMEOUT_MS
        connection.readTimeout = TIMEOUT_MS
        try {
            if (connection.responseCode != HttpURLConnection.HTTP_OK) {
                throw IOException("Google Fonts answered HTTP ${connection.responseCode}")
            }
            val out = ByteArrayOutputStream()
            connection.inputStream.use { input ->
                val buffer = ByteArray(8192)
                while (true) {
                    val count = input.read(buffer)
                    if (count < 0) break
                    out.write(buffer, 0, count)
                    if (out.size() > MAX_SIZE) throw IOException("the font is bigger than expected")
                }
            }
            return out.toByteArray()
        } finally {
            connection.disconnect()
        }
    }

    private fun encode(text: String): String = URLEncoder.encode(text, "UTF-8")

    private companion object {
        const val LIST_ASSET = "google_fonts.txt"
        const val CSS_URL = "https://fonts.googleapis.com/css2"
        val FONT_URL = Regex("""url\((https://fonts\.gstatic\.com/[^)]+)\)""")
        const val DIGITS = "0123456789:"

        /** Digits, and capitals for the names of days and months in the languages written in Latin letters. */
        val FACE_LETTERS = DIGITS + ('A'..'Z').joinToString("") + ('À'..'Þ').filter { it.isLetter() }.joinToString("") + "ĀĂĄĆČĎĐĒĖĘĚĞĢĪĮİŁĻĽŃŅŇŌŐŒŘŚŞŠŢŤŪŮŰŲŸŹŻŽȘȚ"
        const val MAX_SIZE = 4 * 1024 * 1024
        const val TIMEOUT_MS = 20_000
    }
}
