package io.github.pegacha.retrowatch.ui

import android.graphics.Typeface
import androidx.compose.foundation.clickable
import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.rememberScrollState
import androidx.compose.material3.FilterChip
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.produceState
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.compose.ui.window.Dialog
import androidx.compose.ui.window.DialogProperties
import io.github.pegacha.retrowatch.face.GoogleFont
import io.github.pegacha.retrowatch.face.GoogleFonts
import java.io.IOException
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch

/**
 * Google's fonts, the most used first, each shown in itself. A tap downloads the whole font and
 * hands its family to [onPick].
 */
@Composable
fun GoogleFontPicker(fonts: GoogleFonts, chosen: String?, onPick: (String) -> Unit, onClose: () -> Unit) {
    var search by rememberSaveable { mutableStateOf("") }
    var category by rememberSaveable { mutableStateOf<String?>(null) }
    var message by remember { mutableStateOf<String?>(null) }
    val categories = remember { fonts.list.map { it.category }.distinct() }
    val shown = remember(search, category) {
        fonts.list.filter { (category == null || it.category == category) && it.family.contains(search.trim(), ignoreCase = true) }
    }
    val scope = rememberCoroutineScope()

    fun pick(font: GoogleFont) {
        message = "Downloading ${font.family}…"
        scope.launch {
            try {
                fonts.forFace(font.family)
                onPick(font.family)
            } catch (e: IOException) {
                message = "Couldn't download ${font.family}. Is the phone online?"
            }
        }
    }

    Dialog(onDismissRequest = onClose, properties = DialogProperties(usePlatformDefaultWidth = false)) {
        Surface(Modifier.fillMaxSize()) {
            Column(Modifier.padding(horizontal = 16.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
                Row(Modifier.fillMaxWidth().padding(top = 16.dp), verticalAlignment = Alignment.CenterVertically) {
                    Text("Google Fonts", style = MaterialTheme.typography.headlineSmall, modifier = Modifier.weight(1f))
                    TextButton(onClick = onClose) { Text("Close") }
                }
                OutlinedTextField(
                    value = search,
                    onValueChange = { search = it },
                    label = { Text("Search ${fonts.list.size} fonts") },
                    singleLine = true,
                    modifier = Modifier.fillMaxWidth(),
                )
                Row(Modifier.horizontalScroll(rememberScrollState()), horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                    FilterChip(selected = category == null, onClick = { category = null }, label = { Text("All") })
                    for (option in categories) {
                        FilterChip(selected = category == option, onClick = { category = option }, label = { Text(option) })
                    }
                }
                message?.let { Text(it, style = MaterialTheme.typography.bodyMedium) }
                if (shown.isEmpty()) Text("No font by that name.")
                LazyColumn(Modifier.weight(1f)) {
                    items(shown, key = { it.family }) { font ->
                        FontRow(font, fonts, selected = font.family == chosen, onClick = { pick(font) })
                        HorizontalDivider()
                    }
                }
            }
        }
    }
}

@Composable
private fun FontRow(font: GoogleFont, fonts: GoogleFonts, selected: Boolean, onClick: () -> Unit) {
    val typeface by produceState<Typeface?>(null, font) {
        delay(SCROLL_PAST_MS)
        value = try {
            fonts.sample(font)
        } catch (e: IOException) {
            null  // the name in the app's own font will do
        }
    }
    val family = typeface?.let { FontFamily(it) }
    val color = if (selected) MaterialTheme.colorScheme.primary else MaterialTheme.colorScheme.onSurface

    Column(Modifier.fillMaxWidth().clickable(onClick = onClick).padding(vertical = 12.dp)) {
        Text(font.family, style = MaterialTheme.typography.labelMedium, color = MaterialTheme.colorScheme.onSurfaceVariant)
        Row(horizontalArrangement = Arrangement.spacedBy(16.dp), verticalAlignment = Alignment.CenterVertically) {
            Text("12:34", fontSize = 28.sp, fontFamily = family, color = color, maxLines = 1)
            Text(
                font.family,
                fontSize = 20.sp,
                fontFamily = family,
                color = color,
                maxLines = 1,
                overflow = TextOverflow.Ellipsis,
            )
        }
    }
}

/** Rows scrolled past quicker than this don't download their font. */
private const val SCROLL_PAST_MS = 200L
