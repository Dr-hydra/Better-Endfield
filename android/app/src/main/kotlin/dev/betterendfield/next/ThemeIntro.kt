package dev.betterendfield.next

import android.animation.ValueAnimator
import android.app.ActivityManager
import android.content.Context
import android.graphics.Bitmap
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.ImageDecoder
import android.graphics.Paint
import android.graphics.Path
import android.graphics.PathMeasure
import android.graphics.RadialGradient
import android.graphics.Shader
import android.graphics.Typeface
import android.graphics.drawable.Animatable2
import android.graphics.drawable.AnimatedImageDrawable
import android.graphics.drawable.BitmapDrawable
import android.graphics.drawable.Drawable
import android.media.AudioAttributes
import android.media.SoundPool
import android.os.SystemClock
import android.view.View
import android.view.ViewGroup
import android.view.animation.AnimationUtils
import android.view.animation.PathInterpolator
import android.widget.ImageView
import androidx.activity.ComponentActivity
import androidx.core.view.OneShotPreDrawListener
import androidx.core.view.WindowInsetsCompat
import androidx.lifecycle.DefaultLifecycleObserver
import androidx.lifecycle.LifecycleOwner
import androidx.lifecycle.lifecycleScope
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import kotlin.math.PI
import kotlin.math.cos
import kotlin.math.max
import kotlin.math.min
import kotlin.math.roundToInt
import kotlin.math.sin
import kotlin.random.Random

/** One transient layer over the already-built page, also used for previews. */
class ThemeIntro(private val activity: ComponentActivity) : DefaultLifecycleObserver {
    private var layer: View? = null
    private var restore: (() -> Unit)? = null
    private var loading: Job? = null
    private var sound: SoundPool? = null
    private val finish = Runnable { stop() }
    private val clearGrid = Runnable { (layer as? BoxScene)?.background = null }

    fun play(skin: UiSkin, variant: String, preview: Boolean) {
        stop()
        if (activity.isFinishing || activity.isDestroyed) return
        if (!preview && !ValueAnimator.areAnimatorsEnabled()) return
        val root = activity.findViewById<ViewGroup>(android.R.id.content) ?: return
        val scene = when (skin) {
            UiSkin.DEFAULT -> View(activity)
            UiSkin.BA -> BoxScene(activity)
            UiSkin.ENDFIELD -> EndfieldScene(activity)
            UiSkin.RHINE -> RhineScene(activity)
        }
        layer = scene
        activity.lifecycle.addObserver(this)
        scene.contentDescription = Text.of("关闭")
        scene.setOnClickListener { skip() }
        root.addView(scene, ViewGroup.LayoutParams(-1, -1))

        // Start only after the first layout. A slow first composition should not
        // consume half of a short intro or interrupt the first audio cue.
        OneShotPreDrawListener.add(scene) {
            if (layer !== scene) return@add
            when (scene) {
                is BoxScene -> playBox(scene, variant)
                is DrawnScene -> animate(scene, scene.duration) { scene.render(it) }
                else -> slidePage(root, scene)
            }
        }
    }

    fun skip(): Boolean {
        if (layer == null) return false
        stop()
        return true
    }

    override fun onStop(owner: LifecycleOwner) = stop()
    override fun onDestroy(owner: LifecycleOwner) = stop()

    fun stop() {
        val scene = layer ?: return
        layer = null
        activity.lifecycle.removeObserver(this)
        scene.removeCallbacks(finish)
        scene.removeCallbacks(clearGrid)
        loading?.cancel()
        loading = null
        sound?.release()
        sound = null
        if (scene is BoxScene) {
            (scene.drawable as? AnimatedImageDrawable)?.apply {
                clearAnimationCallbacks()
                stop()
            }
            scene.setImageDrawable(null)
        }
        restore?.invoke()
        restore = null
        (scene.parent as? ViewGroup)?.removeView(scene)
    }

    private fun animate(scene: View, duration: Int, update: (Float) -> Unit) {
        val start = AnimationUtils.currentAnimationTimeMillis()
        val frame = object : Runnable {
            override fun run() {
                if (layer !== scene) return
                val elapsed = AnimationUtils.currentAnimationTimeMillis() - start
                if (elapsed >= duration) {
                    stop()
                    return
                }
                update(elapsed.toFloat())
                scene.postOnAnimation(this)
            }
        }
        frame.run()
    }

    private fun slidePage(root: ViewGroup, scene: View) {
        // The wallpaper can be a separate sibling with its own opacity.
        class Page(val view: View) {
            val opacity = view.alpha
            val rotation = view.rotation
            val translation = view.translationY
        }
        val pages = (0 until root.childCount).map { root.getChildAt(it) }
            .filter { it !== scene }.map { Page(it) }
        val distance = min(scene.height * .1f, 60f * scene.resources.displayMetrics.density)
        val easing = PathInterpolator(.22f, .86f, .34f, 1.1f)
        fun move(t: Float) {
            val y = distance * (1 - easing.getInterpolation(t.phase(100, 600)))
            val angle = -4 * (1 - easing.getInterpolation(t.phase(100, 500)))
            val opacity = t.phase(100, 250)
            for (page in pages) {
                page.view.rotation = page.rotation + angle
                page.view.translationY = page.translation + y
                page.view.alpha = page.opacity * opacity
            }
        }
        restore = { move(700f) }
        animate(scene, 700, ::move)
    }

    private fun playBox(scene: BoxScene, variant: String) {
        val name = when (variant) {
            "arona" -> "Arona"
            "plana" -> "Plana"
            else -> if (Random.nextBoolean()) "Arona" else "Plana"
        }
        val path = "theme/startup/$name"
        val cue = prepareSound(scene, path)
        // Defensive timeout for a failed platform decoder / missing end callback.
        scene.postDelayed(finish, 4500)
        loading = activity.lifecycleScope.launch {
            val clip = try {
                withContext(Dispatchers.IO) {
                    val source = ImageDecoder.createSource(activity.assets, "$path.webp")
                    val lowRam = activity.getSystemService(ActivityManager::class.java)?.isLowRamDevice == true
                    ImageDecoder.decodeDrawable(source) { decoder, _, _ ->
                        if (lowRam) decoder.setTargetSampleSize(2)
                    } as? AnimatedImageDrawable
                }
            } catch (e: CancellationException) {
                throw e
            } catch (_: Exception) { null }
            catch (_: OutOfMemoryError) { null }
            if (layer !== scene) return@launch
            if (clip == null) {
                stop()
                return@launch
            }
            clip.repeatCount = 0
            clip.registerAnimationCallback(object : Animatable2.AnimationCallback() {
                override fun onAnimationEnd(drawable: Drawable) {
                    if (layer === scene) stop()
                }
            })
            scene.setImageDrawable(clip)
            clip.start()
            cue()
            // Both clips fully cover the screen from 734 through 1633 ms.
            // Clear the opening grid while it is hidden so the transparent
            // outro reveals the actual page rather than a second backdrop.
            scene.postDelayed(clearGrid, 1050)
        }
    }

    private fun prepareSound(scene: View, path: String): () -> Unit {
        // Audio is optional. Never play a late sample over the next screen.
        return try {
            val pool = SoundPool.Builder().setMaxStreams(1).setAudioAttributes(
                AudioAttributes.Builder().setUsage(AudioAttributes.USAGE_ASSISTANCE_SONIFICATION)
                    .setContentType(AudioAttributes.CONTENT_TYPE_SONIFICATION).build()
            ).build()
            sound = pool
            var sample = 0
            var started = 0L
            fun playReady() {
                if (layer === scene && sample != 0 && started != 0L &&
                    SystemClock.uptimeMillis() - started < 150) {
                    pool.play(sample, 1f, 1f, 0, 0, 1f)
                }
            }
            pool.setOnLoadCompleteListener { _, id, status ->
                if (status == 0) {
                    sample = id
                    playReady()
                }
            }
            activity.assets.openFd("$path.wav").use { pool.load(it, 1) }
            val cue: () -> Unit = {
                started = SystemClock.uptimeMillis()
                playReady()
            }
            cue
        } catch (_: Exception) { {} }
    }
}

private fun Float.phase(start: Int, length: Int) = ((this - start) / length).coerceIn(0f, 1f)
private fun Float.easeOut(): Float = 1 - (1 - this) * (1 - this) * (1 - this)

/** Shared by the opening transition and the BA wallpaper. Only the small tile is rasterized. */
internal fun baGridPaper(context: Context): Drawable {
    val metrics = context.resources.displayMetrics
    val side = (96 * metrics.density).roundToInt().coerceAtLeast(1)
    val tile = Bitmap.createBitmap(metrics, side, side, Bitmap.Config.ARGB_8888)
    val canvas = Canvas(tile)
    canvas.scale(side / 144f, side / 144f)
    canvas.drawColor(0xffe9f5fe.toInt())
    val paint = Paint(Paint.ANTI_ALIAS_FLAG)
    paint.color = 0x58ffffff
    canvas.drawPath(Path().apply {
        moveTo(0f, 0f)
        lineTo(38f, 0f)
        lineTo(0f, 38f)
        close()
        moveTo(144f, 0f)
        lineTo(144f, 38f)
        lineTo(38f, 144f)
        lineTo(0f, 144f)
        close()
    }, paint)
    paint.color = 0x113584af
    canvas.drawRect(0f, 0f, 144f, 1f, paint)
    canvas.drawRect(0f, 0f, 1f, 144f, paint)
    canvas.drawRect(72f, 0f, 73f, 144f, paint)
    canvas.drawRect(0f, 72f, 144f, 73f, paint)
    paint.color = 0x366896ba
    canvas.drawRect(68f, 72f, 77f, 73f, paint)
    canvas.drawRect(72f, 68f, 73f, 77f, paint)
    return BitmapDrawable(context.resources, tile).apply {
        setTileModeXY(Shader.TileMode.REPEAT, Shader.TileMode.REPEAT)
    }
}

private class BoxScene(context: Context) : ImageView(context) {
    init {
        scaleType = ScaleType.MATRIX
        background = baGridPaper(context)
    }

    override fun onDraw(canvas: Canvas) {
        val w = width.toFloat()
        val h = height.toFloat()
        val image = drawable ?: return
        val iw = image.intrinsicWidth.toFloat()
        val ih = image.intrinsicHeight.toFloat()
        if (w == 0f || h == 0f || iw <= 0f || ih <= 0f) return
        // The original 16:9 film has a circular mark in the central 60%.
        // On tall phones extend the sky above and below it without cropping
        // or distorting that mark. All three bands share one animated decoder.
        val filmHeight = max(w * ih / iw, min(h, w * 1.55f))
        val filmWidth = filmHeight * iw / ih
        val offset = (h - filmHeight) / 2
        fun band(top: Float, bottom: Float, start: Float, end: Float) {
            val save = canvas.save()
            canvas.clipRect(0f, top, w, bottom)
            canvas.translate((w - filmWidth) / 2, top)
            canvas.scale(filmWidth / iw, (bottom - top) / (end - start) / ih)
            canvas.translate(0f, -start * ih)
            super.onDraw(canvas)
            canvas.restoreToCount(save)
        }
        if (offset <= 0f) {
            band(offset, h - offset, 0f, 1f)
        } else {
            val edge = offset + filmHeight * .2f
            band(0f, edge, 0f, .2f)
            band(edge, h - edge, .2f, .8f)
            band(h - edge, h, .8f, 1f)
        }
    }
}

private abstract class DrawnScene(context: Context, val duration: Int, private val fadeOut: Int) : View(context) {
    protected val ink = Paint(Paint.ANTI_ALIAS_FLAG)
    protected var time = 0f
    fun render(elapsed: Float) {
        time = elapsed
        alpha = 1 - elapsed.phase(fadeOut, duration - fadeOut)
        invalidate()
    }
}

private class EndfieldScene(context: Context) : DrawnScene(context, 860, 660) {
    private val stripe = PathInterpolator(.7f, 0f, .2f, 1f)
    private val top = contours(90)
    private val bottom = contours(270)

    init {
        ink.typeface = runCatching { Typeface.createFromAsset(context.assets, "theme/saira.ttf") }
            .getOrDefault(Typeface.DEFAULT_BOLD)
        ink.textSize = 44f
        ink.textAlign = Paint.Align.CENTER
    }

    // Same elevation function as ThemeArt.DrawTerrain. Only build the two
    // visible quadrants, once per intro, not per frame.
    private fun contours(first: Int) = Path().apply {
        for (level in 0..38) {
            for (i in first..first + 90 step 2) {
                val a = i * PI / 180
                val r = (95 + level * 10) * (1 + .11 * sin(4 * a + level / 22.0) + .045 * cos(9 * a))
                val x = (1.23 * r * cos(a)).toFloat()
                val y = (r * sin(a)).toFloat()
                if (i == first) moveTo(x, y) else lineTo(x, y)
            }
        }
    }

    override fun onDraw(canvas: Canvas) {
        canvas.drawColor(0xfff4f4f2.toInt())
        val terrainScale = min(width / 780f, height / 760f)
        ink.style = Paint.Style.STROKE
        ink.strokeWidth = 1.2f
        ink.color = 0x30161616
        canvas.save()
        canvas.scale(terrainScale, terrainScale)
        canvas.translate(width / terrainScale + 10, -65f)
        canvas.drawPath(top, ink)
        canvas.translate(-width / terrainScale - 85, height / terrainScale + 130)
        canvas.drawPath(bottom, ink)
        canvas.restore()

        val title = "BETTER ENDFIELD"
        val half = ink.measureText(title) / 2
        val scale = min(width / (half * 2.65f), height / 620f)
        canvas.translate(width / 2f, height / 2f)
        canvas.scale(scale, scale)
        val fade = 1 - time.phase(570, 180)
        ink.style = Paint.Style.FILL
        ink.color = 0xff161616.toInt()
        ink.alpha = (255 * fade * time.phase(0, 240)).toInt()
        canvas.drawText(title, -96 * (1 - time.phase(0, 350).easeOut()), 10f, ink)
        ink.alpha = (82 * fade).toInt()
        ink.strokeWidth = 1.4f
        canvas.clipRect(-half, 27f, half, 36f)
        var x = -half - 9
        while (x < half) {
            canvas.drawLine(x, 36f, x + 9f, 27f, ink)
            x += 7
        }
        ink.alpha = (255 * fade).toInt()
        val progress = stripe.getInterpolation(time.phase(0, 380))
        canvas.drawRect(-half, 27f, half * (2 * progress - 1), 36f, ink)
    }
}

private class RhineScene(context: Context) : DrawnScene(context, 1790, 1480) {
    private val contract = PathInterpolator(.2f, .9f, .2f, 1f)
    private val expand = PathInterpolator(.6f, 0f, .9f, 1f)
    private val symbol = PathMeasure(Path().apply {
        moveTo(83f, 12f)
        lineTo(51f, 44f)
        arcTo(10f, 3f, 58f, 51f, 45f, 270f, false)
        lineTo(85f, 44f)
        arcTo(78f, 3f, 126f, 51f, 135f, -270f, false)
    }, false)
    private val trace = Path()
    private val helix = Path().apply {
        moveTo(850f, -90f)
        cubicTo(1080f, 60f, 720f, 120f, 850f, 238f)
        cubicTo(980f, 356f, 1040f, 390f, 860f, 510f)
        cubicTo(680f, 630f, 840f, 660f, 958f, 820f)
        moveTo(960f, -90f)
        cubicTo(730f, 60f, 1090f, 120f, 960f, 238f)
        cubicTo(830f, 356f, 770f, 390f, 950f, 510f)
        cubicTo(1130f, 630f, 970f, 660f, 852f, 820f)
    }
    private val ribbon = Path().apply {
        moveTo(-90f, 670f)
        cubicTo(410f, 580f, -40f, 160f, 322f, -20f)
        moveTo(164f, 790f)
        cubicTo(-140f, 480f, 415f, 355f, 38f, -24f)
    }
    private val paper = Paint().apply {
        shader = RadialGradient(605f, 216f, 820f, 0xfffcfaf5.toInt(), 0xffdcd7d1.toInt(), Shader.TileMode.CLAMP)
    }

    init {
        setOnApplyWindowInsetsListener { view, insets ->
            val edge = WindowInsetsCompat.toWindowInsetsCompat(insets, view).getInsets(
                WindowInsetsCompat.Type.systemBars() or WindowInsetsCompat.Type.displayCutout()
            )
            setPadding(edge.left, edge.top, edge.right, edge.bottom)
            insets
        }
    }

    override fun onDraw(canvas: Canvas) {
        canvas.save()
        canvas.scale(width / 1080f, height / 720f)
        canvas.drawRect(0f, 0f, 1080f, 720f, paper)
        ink.style = Paint.Style.STROKE
        ink.strokeWidth = 12f
        ink.color = 0x77ffffff
        canvas.drawPath(helix, ink)
        ink.strokeWidth = 20f
        ink.color = 0x67ffffff
        canvas.drawPath(ribbon, ink)
        canvas.restore()

        val scale = min(width / 540f, height / 660f)
        canvas.save()
        canvas.translate(paddingLeft.toFloat(), paddingTop.toFloat())
        canvas.scale(scale, scale)
        ink.style = Paint.Style.FILL
        ink.textAlign = Paint.Align.LEFT
        ink.color = 0xff121411.toInt()
        ink.typeface = Typeface.DEFAULT_BOLD
        ink.textSize = 23f
        canvas.drawText("RHINE LAB", 32f, 53f, ink)
        ink.typeface = Typeface.DEFAULT
        ink.textSize = 12f
        canvas.drawText("A N A L Y S I S   O S", 32f, 70f, ink)
        ink.color = 0xffbfe14b.toInt()
        val right = (width - paddingRight - paddingLeft) / scale - 32
        val base = (height - paddingBottom - paddingTop) / scale - 32
        canvas.drawRect(right - 36, base - 5, right, base, ink)
        canvas.restore()

        canvas.translate(width / 2f, height / 2f)
        canvas.scale(scale, scale)
        drawOrbit(canvas)
        drawInsignia(canvas)
    }

    private fun drawOrbit(canvas: Canvas) {
        val zoom = when {
            time < 640 -> 2.8f - 1.8f * contract.getInterpolation(time.phase(0, 640))
            time < 1250 -> 1f + .05f * time.phase(640, 610)
            else -> 1.05f + 1.75f * expand.getInterpolation(time.phase(1250, 440))
        }
        canvas.save()
        canvas.scale(zoom, zoom)
        canvas.rotate(-150 + 220 * time.phase(0, 1550).easeOut())
        ink.style = Paint.Style.STROKE
        ink.strokeWidth = .8f
        ink.color = 0x40161815
        canvas.drawCircle(0f, 0f, 182f, ink)
        repeat(2) {
            ink.style = Paint.Style.STROKE
            ink.color = Color.WHITE
            ink.strokeWidth = 4f
            canvas.drawArc(-180f, -180f, 180f, 180f, 180f, 90f, false, ink)
            ink.color = 0xff161815.toInt()
            ink.strokeWidth = 1.4f
            canvas.drawArc(-167f, -167f, 167f, 167f, 270f, 90f, false, ink)
            ink.style = Paint.Style.FILL
            ink.color = 0xffff7612.toInt()
            canvas.drawCircle(0f, -167f, 4.5f, ink)
            canvas.rotate(180f)
        }
        canvas.restore()
    }

    private fun drawInsignia(canvas: Canvas) {
        val fade = time.phase(0, 240) * (1 - time.phase(1300, 210))
        if (fade == 0f) return
        canvas.save()
        canvas.translate(-68f, -57f)
        ink.style = Paint.Style.STROKE
        ink.strokeWidth = 10f
        ink.color = 0xff10120f.toInt()
        ink.alpha = (255 * fade).toInt()
        trace.rewind()
        symbol.getSegment(0f, symbol.length * time.phase(0, 650), trace, true)
        canvas.drawPath(trace, ink)
        val plus = 10f * time.phase(230, 130)
        val minus = 10f * time.phase(440, 130)
        canvas.drawLine(34 - plus, 27f, 34 + plus, 27f, ink)
        canvas.drawLine(34f, 27 - plus, 34f, 27 + plus, ink)
        canvas.drawLine(102 - minus, 27f, 102 + minus, 27f, ink)
        canvas.restore()

        canvas.translate(0f, 20 * (1 - time.phase(520, 280).easeOut()))
        ink.alpha = (255 * fade * time.phase(520, 210)).toInt()
        ink.style = Paint.Style.FILL
        ink.typeface = Typeface.DEFAULT_BOLD
        ink.textAlign = Paint.Align.CENTER
        ink.textSize = 13f
        canvas.drawText("R H I N E   L A B", 0f, 27f, ink)
        ink.textSize = 18f
        val title = "BETTER ENDFIELD"
        val half = ink.measureText(title) / 2 + 7
        canvas.drawRect(-half, 34f, half, 59f, ink)
        ink.color = Color.argb(ink.alpha, 255, 255, 255)
        canvas.drawText(title, 0f, 53f, ink)
    }
}
