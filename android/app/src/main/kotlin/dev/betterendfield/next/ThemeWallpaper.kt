package dev.betterendfield.next

import android.app.ActivityManager
import android.content.Context
import android.graphics.Bitmap
import android.graphics.BitmapShader
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.ComposeShader
import android.graphics.ImageDecoder
import android.graphics.LinearGradient
import android.graphics.Matrix
import android.graphics.Paint
import android.graphics.PorterDuff
import android.graphics.RectF
import android.graphics.RenderEffect
import android.graphics.Shader
import android.os.Build
import android.view.View
import android.widget.LinearLayout
import androidx.activity.ComponentActivity
import androidx.lifecycle.DefaultLifecycleObserver
import androidx.lifecycle.LifecycleOwner
import androidx.lifecycle.lifecycleScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.delay
import kotlinx.coroutines.ensureActive
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import java.io.IOException
import java.lang.ref.WeakReference
import kotlin.math.max
import kotlin.math.roundToInt

/** A single decoded wallpaper can be shared by all open pages without retaining an Activity. */
internal object ThemeArtwork {
    @Volatile private var previous: Pair<String, WeakReference<Bitmap>>? = null

    fun cached(skin: UiSkin, id: String?) =
        previous?.takeIf { it.first == (id ?: skin.key) }?.second?.get()

    @Synchronized
    fun wallpaper(context: Context, skin: UiSkin, id: String?): Bitmap? {
        cached(skin, id)?.let { return it }
        val lowRam = context.getSystemService(ActivityManager::class.java)?.isLowRamDevice == true
        val image = read(context, id, if (lowRam) 1440 else 2048, skin) ?: return null
        previous = (id ?: skin.key) to WeakReference(image)
        return image
    }

    fun read(context: Context, id: String?, edge: Int, skin: UiSkin = UiSkin.DEFAULT): Bitmap? {
        return try {
            val source = if (id != null) {
                ImageDecoder.createSource(ThemeBackgrounds.imageFile(context, id))
            } else {
                val ext = if (skin == UiSkin.BA || skin == UiSkin.RHINE) "png" else "webp"
                ImageDecoder.createSource(context.assets, "theme/backgrounds/" + skin.key + "." + ext)
            }
            // ImageDecoder applies EXIF orientation and can downsample before allocating pixels.
            ImageDecoder.decodeBitmap(source) { decoder, info, _ ->
                decoder.allocator = ImageDecoder.ALLOCATOR_SOFTWARE
                val size = info.size
                val scale = edge.toFloat() / max(size.width, size.height)
                if (scale < 1f) decoder.setTargetSize(
                    (size.width * scale).roundToInt().coerceAtLeast(1),
                    (size.height * scale).roundToInt().coerceAtLeast(1),
                )
            }
        } catch (_: IOException) {
            null
        } catch (_: RuntimeException) {
            null
        } catch (_: OutOfMemoryError) {
            null
        }
    }
}

/** A non-interactive sibling behind the page, independent of scroll and insets. */
internal class ThemeWallpaper(private val activity: ComponentActivity) :
    View(activity), DefaultLifecycleObserver {

    private val page by lazy(LazyThreadSafetyMode.NONE) { activity.findViewById<View>(R.id.responsive_scroll) }
    private val hasRail get() = (page?.parent as? LinearLayout)?.orientation == LinearLayout.HORIZONTAL
    private val imagePaint = Paint(Paint.FILTER_BITMAP_FLAG)
    private var gridPaper = false
    private val bounds = RectF()
    private var paper = 0
    private var artwork: Bitmap? = null
    private var builtin: UiSkin? = null
    private var loadJob: Job? = null
    private var blurJob: Job? = null
    private var request: Pair<UiSkin, String?>? = null
    private var clarity = 100
    private var softened: Bitmap? = null

    init {
        importantForAccessibility = IMPORTANT_FOR_ACCESSIBILITY_NO
    }

    override fun onAttachedToWindow() {
        super.onAttachedToWindow()
        activity.lifecycle.addObserver(this)
        refresh()
    }

    override fun onDetachedFromWindow() {
        activity.lifecycle.removeObserver(this)
        loadJob?.cancel()
        blurJob?.cancel()
        artwork = null
        softened = null
        imagePaint.shader = null
        request = null
        super.onDetachedFromWindow()
    }

    override fun onResume(owner: LifecycleOwner) = refresh()

    fun refresh() {
        if (!isAttachedToWindow) return
        val skin = AppTheme.skin(activity)
        val state = ThemeBackgrounds.state(activity, skin)
        val color = AppTheme.color(activity, R.color.app_background)
        val grid = skin == UiSkin.BA && (state.plain || state.selected == null)
        if (paper != color || grid != gridPaper) {
            paper = color
            gridPaper = grid
            if (grid) background = baGridPaper(context) else setBackgroundColor(color)
        }
        imagePaint.alpha = (state.opacity * 2.55f).roundToInt()
        val target = if (state.plain) null else skin to state.selected
        val sharpness = if (state.plain) 100 else state.clarity
        if (sharpness != clarity) {
            clarity = sharpness
            applyBlur()
        }
        invalidate()
        if (target == request) return
        request = target
        loadJob?.cancel()
        if (target == null) {
            imagePaint.shader = null
            artwork = null
            softened = null
            return
        }

        // Keep the old pixels visible until the new image has decoded. Never draw
        // another random item on resume, configuration changes or slider drags.
        val selection = state.selected
        ThemeArtwork.cached(skin, selection)?.let {
            show(skin, selection, it)
            return
        }
        val candidates = if (selection == null) emptyList() else listOf(selection) +
            state.pictures.filter { skin in it.skins && it.id != selection }.map { it.id }
        loadJob = activity.lifecycleScope.launch {
            val (id, image) = withContext(Dispatchers.IO) {
                for (candidate in candidates) {
                    ensureActive()
                    val picture = ThemeArtwork.wallpaper(activity, skin, candidate)
                    if (picture != null) return@withContext candidate to picture
                }
                ensureActive()
                null to ThemeArtwork.wallpaper(activity, skin, null)
            }
            if (request != target || !isAttachedToWindow || AppTheme.skin(activity) != skin) return@launch
            val latest = ThemeBackgrounds.state(activity, skin)
            if (latest.plain || latest.selected != selection ||
                (id != null && latest.pictures.none { it.id == id && skin in it.skins })) {
                request = null
                refresh()
                return@launch
            }
            show(skin, id, image)
        }
    }

    private fun show(skin: UiSkin, id: String?, image: Bitmap?) {
        val wasCustom = request?.second != null
        request = skin to id
        if (wasCustom && image != null) ThemeBackgrounds.displayed(activity, skin, id)
        builtin = if (id == null) skin else null
        artwork = image
        softened = null
        applyBlur()
        invalidate()
    }

    private fun applyBlur() {
        blurJob?.cancel()
        imagePaint.shader = null
        val radius = (100 - clarity) * .3f
        if (Build.VERSION.SDK_INT >= 31 && isHardwareAccelerated) {
            setRenderEffect(if (radius > 0f) RenderEffect.createBlurEffect(radius, radius, Shader.TileMode.CLAMP) else null)
            return
        }
        val image = artwork ?: return
        if (radius < .5f) {
            softened = null
            return
        }
        // Android 10/11: progressively downsample on a worker and let the
        // filtered draw interpolate back to screen size. Coalesce slider events.
        blurJob = activity.lifecycleScope.launch {
            delay(50)
            softened = withContext(Dispatchers.Default) {
                val scale = 1f / (1f + radius * 1.6f)
                val w = (image.width * scale).roundToInt().coerceAtLeast(1)
                val h = (image.height * scale).roundToInt().coerceAtLeast(1)
                var result = image
                try {
                    while (result.width > w || result.height > h) {
                        ensureActive()
                        val prev = result
                        result = Bitmap.createScaledBitmap(prev, max(w, prev.width / 2), max(h, prev.height / 2), true)
                        if (prev !== image && prev !== result) prev.recycle()
                    }
                    result
                } catch (_: OutOfMemoryError) { null }
            }
            imagePaint.shader = null
            invalidate()
        }
    }

    override fun onSizeChanged(w: Int, h: Int, oldw: Int, oldh: Int) {
        imagePaint.shader = null
    }

    override fun onDraw(canvas: Canvas) {
        val image = softened ?: artwork ?: return
        val w = width.toFloat()
        val h = height.toFloat()
        val portrait = h > w
        if (builtin == UiSkin.BA && (portrait || page != null)) {
            drawArchive(canvas, image, w, h * .55f)
        } else {
            position(image, w, h, portrait)
            // Only the text-free bundled original has its subject beneath the rail.
            val mirror = builtin == UiSkin.DEFAULT && hasRail
            if (mirror) {
                canvas.save()
                canvas.scale(-1f, 1f, w / 2, 0f)
            }
            canvas.drawBitmap(image, null, bounds, imagePaint)
            if (mirror) canvas.restore()
        }
    }

    // The open part of the header is measured relative to the scroll column,
    // excluding the wide navigation rail and any inset padding.
    private fun columnX(w: Float, fraction: Float): Float {
        val column = page
        return if (column != null && column.width > 0) column.left + column.width * fraction else w * fraction
    }

    private fun drawArchive(canvas: Canvas, image: Bitmap, w: Float, artHeight: Float) {
        if (imagePaint.shader == null) {
            val focus = columnX(w, .28f)
            val scale = artHeight / (image.height * .98f)
            val sw = image.width * scale
            val x = focus - sw * .255f
            val bitmap = BitmapShader(image, Shader.TileMode.CLAMP, Shader.TileMode.CLAMP)
            bitmap.setLocalMatrix(Matrix().apply {
                setScale(scale, scale)
                postTranslate(x, -artHeight * .006f)
            })
            // Feather the illustration into the tiled paper on wide screens.
            val hem = LinearGradient(0f, artHeight * .69f, 0f, artHeight,
                Color.BLACK, Color.TRANSPARENT, Shader.TileMode.CLAMP)
            val sides = LinearGradient(x, 0f, x + sw, 0f,
                intArrayOf(Color.TRANSPARENT, Color.BLACK, Color.BLACK, Color.TRANSPARENT),
                floatArrayOf(0f, .1f, .9f, 1f), Shader.TileMode.CLAMP)
            val mask = ComposeShader(hem, sides, PorterDuff.Mode.DST_IN)
            imagePaint.shader = ComposeShader(bitmap, mask, PorterDuff.Mode.DST_IN)
        }
        canvas.drawRect(0f, 0f, w, artHeight, imagePaint)
    }

    /** WPF landscape viewboxes; portraits align faces to the open area above the cards. */
    private fun position(image: Bitmap, w: Float, h: Float, portrait: Boolean) {
        var left = 0f
        var top = 0f
        var right = 1f
        var bottom = 1f
        var focus = .5f
        var anchor = .5f
        var alignTop = false
        when (builtin) {
            UiSkin.BA -> {
                top = .006f
                bottom = .986f
            }
            UiSkin.DEFAULT -> if (portrait || hasRail) {
                focus = .235f
                anchor = if (hasRail) 1f - columnX(w, .68f) / w else .65f
            }
            UiSkin.ENDFIELD -> {
                // Include the terrain on the left under the rail. The full
                // artwork reveals more of the hand and keeps the face clear.
                left = if (hasRail) 0f else .15f
                top = .005f
                bottom = .995f
                alignTop = true
                if (portrait || hasRail) {
                    focus = .67f
                    anchor = columnX(w, .68f) / w
                } else focus = .575f
            }
            UiSkin.RHINE -> {
                left = .036f
                right = .964f
                alignTop = true
                if (portrait) {
                    top = .205f
                    bottom = .996f
                    focus = .66f
                    anchor = columnX(w, .71f) / w
                } else {
                    top = .109f
                    bottom = if (page != null) .996f else .709f
                    if (page != null) {
                        focus = .66f
                        anchor = columnX(w, .67f) / w
                    }
                }
            }
            null -> Unit // User pictures use center crop.
        }
        val scale = max(w / (image.width * (right - left)), h / (image.height * (bottom - top)))
        val sw = image.width * scale
        val sh = image.height * scale
        val x = (anchor * w - focus * sw).coerceAtLeast(w - right * sw).coerceAtMost(-left * sw)
        val y = when {
            builtin == UiSkin.DEFAULT && hasRail ->
                (.22f * h - .245f * sh).coerceAtLeast(h - sh).coerceAtMost(0f)
            builtin == UiSkin.RHINE && !portrait && page != null ->
                (.22f * h - .366f * sh).coerceAtLeast(h - bottom * sh).coerceAtMost(-top * sh)
            alignTop -> -top * sh
            else -> (h - (top + bottom) * sh) / 2f
        }
        bounds.set(x, y, x + sw, y + sh)
    }
}
