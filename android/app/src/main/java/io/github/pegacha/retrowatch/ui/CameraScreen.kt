package io.github.pegacha.retrowatch.ui

import android.Manifest
import android.content.ContentValues
import android.content.pm.PackageManager
import android.os.Build
import android.provider.MediaStore
import androidx.activity.compose.BackHandler
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.camera.core.CameraSelector
import androidx.camera.core.ImageCapture
import androidx.camera.core.ImageCaptureException
import androidx.camera.core.Preview
import androidx.camera.lifecycle.ProcessCameraProvider
import androidx.camera.view.PreviewView
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.aspectRatio
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.material3.Button
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Scaffold
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.unit.dp
import androidx.compose.ui.viewinterop.AndroidView
import androidx.core.content.ContextCompat
import androidx.lifecycle.compose.LocalLifecycleOwner
import io.github.pegacha.retrowatch.protocol.WatchReply
import java.time.LocalDateTime
import java.time.format.DateTimeFormatter

/**
 * The watch's camera remote: while this screen is open the watch shows its camera screen, and
 * a press on the watch takes a photo here, saved to Pictures/RetroWatch. A hold on the watch,
 * or leaving this screen, closes both.
 */
@Composable
fun CameraScreen(viewModel: MainViewModel, onBack: () -> Unit) {
    val context = LocalContext.current
    val lifecycleOwner = LocalLifecycleOwner.current
    var granted by remember {
        mutableStateOf(ContextCompat.checkSelfPermission(context, Manifest.permission.CAMERA) == PackageManager.PERMISSION_GRANTED)
    }
    val askForCamera = rememberLauncherForActivityResult(ActivityResultContracts.RequestPermission()) { granted = it }
    val imageCapture = remember { ImageCapture.Builder().build() }
    var saved by remember { mutableStateOf(0) }
    var problem by remember { mutableStateOf<String?>(null) }

    fun takePhoto() {
        val name = "RetroWatch_" + LocalDateTime.now().format(DateTimeFormatter.ofPattern("yyyyMMdd_HHmmss"))
        val values = ContentValues().apply {
            put(MediaStore.Images.Media.DISPLAY_NAME, name)
            put(MediaStore.Images.Media.MIME_TYPE, "image/jpeg")
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q) {
                put(MediaStore.Images.Media.RELATIVE_PATH, "Pictures/RetroWatch")
            }
        }
        val output = ImageCapture.OutputFileOptions
            .Builder(context.contentResolver, MediaStore.Images.Media.EXTERNAL_CONTENT_URI, values)
            .build()
        imageCapture.takePicture(
            output,
            ContextCompat.getMainExecutor(context),
            object : ImageCapture.OnImageSavedCallback {
                override fun onImageSaved(result: ImageCapture.OutputFileResults) {
                    saved++
                    problem = null
                }

                override fun onError(exception: ImageCaptureException) {
                    problem = "Couldn't save the photo: ${exception.message}"
                }
            },
        )
    }

    BackHandler(onBack = onBack)
    LaunchedEffect(Unit) {
        if (!granted) askForCamera.launch(Manifest.permission.CAMERA)
    }
    // The watch shows its camera screen for as long as this one is open.
    DisposableEffect(Unit) {
        viewModel.setWatchCameraMode(true)
        onDispose { viewModel.setWatchCameraMode(false) }
    }
    LaunchedEffect(granted) {
        if (!granted) return@LaunchedEffect
        viewModel.cameraKeys.collect { key ->
            when {
                key is WatchReply.CameraShutter -> takePhoto()
                key is WatchReply.CameraMode && !key.open -> onBack()
            }
        }
    }

    Scaffold(
        containerColor = Color.Transparent,
        topBar = {
            ScreenHeader("Camera remote") {
                TextButton(onClick = onBack) { Text("Back") }
            }
        },
    ) { padding ->
        TabContent(Modifier.padding(padding)) {
            if (!granted) {
                Text("The camera remote needs the camera.")
                Button(onClick = { askForCamera.launch(Manifest.permission.CAMERA) }) { Text("Allow the camera") }
                return@TabContent
            }
            AndroidView(
                factory = { viewContext ->
                    PreviewView(viewContext).also { view ->
                        val providerFuture = ProcessCameraProvider.getInstance(viewContext)
                        providerFuture.addListener({
                            val provider = providerFuture.get()
                            val preview = Preview.Builder().build().also { it.surfaceProvider = view.surfaceProvider }
                            provider.unbindAll()
                            provider.bindToLifecycle(lifecycleOwner, CameraSelector.DEFAULT_BACK_CAMERA, preview, imageCapture)
                        }, ContextCompat.getMainExecutor(viewContext))
                    }
                },
                modifier = Modifier.fillMaxWidth().aspectRatio(3f / 4f),
            )
            Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
                Text("Press the watch's button to take a photo; hold it 3 s to close.")
                Button(onClick = ::takePhoto) { Text("Take a photo") }
                if (saved > 0) Text("Saved $saved to Pictures/RetroWatch", style = MaterialTheme.typography.bodyMedium)
                problem?.let { Text(it, color = MaterialTheme.colorScheme.error) }
            }
        }
    }
}
