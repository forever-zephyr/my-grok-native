package dev.mygrok.nativeapp

import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.graphics.Matrix
import android.media.ExifInterface
import androidx.compose.foundation.Image
import androidx.compose.foundation.gestures.detectTapGestures
import androidx.compose.foundation.gestures.detectTransformGestures
import androidx.compose.foundation.layout.*
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clipToBounds
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.asImageBitmap
import androidx.compose.ui.graphics.graphicsLayer
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.window.Dialog
import androidx.compose.ui.window.DialogProperties
import java.io.ByteArrayInputStream
import kotlinx.coroutines.*
import org.json.JSONObject

internal class PictureRequest(val name: String, val pick: Pick? = null, val task: JSONObject? = null)
private class Thumbnail(val bitmap: Bitmap, val details: String)

internal fun pictureMime(name: String): String? = when (name.substringAfterLast('.', "").lowercase()) {
    "jpeg", "jpg" -> "image/jpeg"
    "png" -> "image/png"
    "webp" -> "image/webp"
    else -> null
}

// Decode one local image at a time. Recovered bytes include the JNI success marker.
private val decoder = Dispatchers.Default.limitedParallelism(1)
private suspend fun decode(vm: Client, request: PictureRequest): Thumbnail {
    val bytes = request.pick?.data ?: vm.recoveredPicture(checkNotNull(request.task))
    val start = if (request.pick == null) 1 else 0
    val length = bytes.size - start
    require(length in 1..8 * 1024 * 1024)
    val options = BitmapFactory.Options().apply { inJustDecodeBounds = true }
    BitmapFactory.decodeByteArray(bytes, start, length, options)
    val width = options.outWidth
    val height = options.outHeight
    require(options.outMimeType == checkNotNull(pictureMime(request.name)))
    options.inSampleSize = vm.previewSample(width, height)
    require(options.inSampleSize > 0)
    options.inJustDecodeBounds = false
    options.inScaled = false
    val raw = checkNotNull(BitmapFactory.decodeByteArray(bytes, start, length, options))
    require(raw.width <= 1280 && raw.height <= 1280)
    val orientation = if (options.outMimeType == "image/jpeg") try {
        ExifInterface(ByteArrayInputStream(bytes, start, length))
            .getAttributeInt(ExifInterface.TAG_ORIENTATION, 1)
    } catch (_: Exception) { 1 } else 1
    val bitmap = if (orientation !in 2..8) raw else {
        val transform = Matrix().apply {
            setRotate(when (orientation) {
                3, 4 -> 180f
                5, 6 -> 90f
                7, 8 -> -90f
                else -> 0f
            })
            if (orientation in listOf(2, 4, 5, 7)) postScale(-1f, 1f)
        }
        Bitmap.createBitmap(raw, 0, 0, raw.width, raw.height, transform, false)
    }
    return Thumbnail(bitmap, "$width × $height · ${(length + 1023) / 1024} KiB")
}

@Composable internal fun PictureDialog(vm: Client, request: PictureRequest) {
    var image by remember { mutableStateOf<Thumbnail?>(null) }
    var failed by remember { mutableStateOf(false) }
    var zoom by remember { mutableFloatStateOf(1f) }
    var pan by remember { mutableStateOf(Offset.Zero) }
    fun close() { vm.preview = null }
    LaunchedEffect(request) {
        try {
            image = withContext(decoder) { decode(vm, request) }
        } catch (e: CancellationException) {
            throw e
        } catch (_: Exception) {
            failed = true
        } catch (_: OutOfMemoryError) {
            failed = true
        }
    }
    Dialog(onDismissRequest = ::close, properties = DialogProperties(usePlatformDefaultWidth = false)) {
        Surface(Modifier.fillMaxWidth(.94f).fillMaxHeight(.88f), shape = MaterialTheme.shapes.extraLarge) {
            Column(Modifier.padding(16.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
                Text(request.name, maxLines = 2, overflow = TextOverflow.Ellipsis,
                    style = MaterialTheme.typography.titleMedium)
                val ready = image
                Box(Modifier.fillMaxWidth().weight(1f).clipToBounds(), contentAlignment = Alignment.Center) {
                    if (ready != null) {
                        Image(ready.bitmap.asImageBitmap(), "本机图片预览",
                            Modifier.fillMaxSize()
                                .pointerInput(Unit) {
                                    detectTapGestures(onDoubleTap = {
                                        zoom = if (zoom > 1f) 1f else 2f
                                        pan = Offset.Zero
                                    })
                                }
                                .pointerInput(Unit) {
                                    detectTransformGestures { _, delta, factor, _ ->
                                        zoom = (zoom * factor).coerceIn(1f, 4f)
                                        val x = size.width * (zoom - 1) / 2
                                        val y = size.height * (zoom - 1) / 2
                                        pan = Offset((pan.x + delta.x).coerceIn(-x, x),
                                            (pan.y + delta.y).coerceIn(-y, y))
                                    }
                                }.graphicsLayer {
                                    scaleX = zoom
                                    scaleY = zoom
                                    translationX = pan.x
                                    translationY = pan.y
                                })
                    } else if (failed) Text("无法预览。请检查格式和图片尺寸，最多 2400 万像素，单边最多 16384 像素。")
                    else CircularProgressIndicator()
                }
                if (ready != null) Text(ready.details + " · 双击或双指缩放", style = MaterialTheme.typography.bodySmall)
                Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically) {
                    request.pick?.let { pick ->
                        TextButton({ vm.files = vm.files - pick; close() }) {
                            Text("移除附件", color = MaterialTheme.colorScheme.error)
                        }
                    }
                    Spacer(Modifier.weight(1f))
                    FilledTonalButton(::close) { Text("关闭预览") }
                }
            }
        }
    }
}
