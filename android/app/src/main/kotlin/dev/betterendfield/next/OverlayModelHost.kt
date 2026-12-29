package dev.betterendfield.next

import android.annotation.TargetApi
import android.content.Context
import android.hardware.display.DisplayManager
import android.os.*
import android.view.ContextThemeWrapper
import android.view.SurfaceControlViewHost
import android.window.InputTransferToken
import androidx.compose.ui.platform.ComposeView
import androidx.lifecycle.Lifecycle
import androidx.lifecycle.LifecycleRegistry
import androidx.lifecycle.setViewTreeLifecycleOwner
import androidx.savedstate.SavedStateRegistryController
import androidx.savedstate.SavedStateRegistryOwner
import androidx.savedstate.setViewTreeSavedStateRegistryOwner
import dev.betterendfield.next.ui.BemTheme

/** One manager-owned windowless view tree per authorized game panel. */
@TargetApi(30)
internal class OverlayModelHost private constructor(
    private val app: Context,
    private val caller: Int,
) : SavedStateRegistryOwner, IBinder.DeathRecipient {
    companion object {
        @JvmStatic fun create(app: Context, caller: Int): IBinder =
            OverlayModelHost(app, caller).endpoint.binder
    }

    private val main = Handler(Looper.getMainLooper(), ::receive)
    private val endpoint = Messenger(main)
    private var client: Messenger? = null
    private var window: SurfaceControlViewHost? = null
    private var view: ComposeView? = null
    private var drivers: OverlayDrivers? = null
    private var closed = false
    override val lifecycle = LifecycleRegistry(this)
    private val registry = SavedStateRegistryController.create(this)
    override val savedStateRegistry get() = registry.savedStateRegistry

    override fun binderDied() { main.post(::close) }

    private fun receive(message: Message): Boolean {
        if (closed || message.sendingUid != caller) return true
        try {
            when (message.what) {
                OverlayModelSurface.OPEN -> {
                    if (client != null) return true
                    client = message.replyTo ?: return true
                    client!!.binder.linkToDeath(this, 0)
                    open(message.data, message.arg1, message.arg2)
                }
                OverlayModelSurface.RESIZE -> if (message.arg1 > 0 && message.arg2 > 0) {
                    window?.relayout(message.arg1, message.arg2)
                }
                OverlayModelSurface.DRIVERS -> drivers?.receive(message)
                OverlayModelSurface.CLOSE -> close()
            }
        } catch (error: Exception) {
            fail(error)
        } catch (error: LinkageError) {
            fail(error)
        }
        return true
    }

    @Suppress("DEPRECATION")
    private fun open(data: Bundle, width: Int, height: Int) {
        val display = checkNotNull(app.getSystemService(DisplayManager::class.java).getDisplay(data.getInt("display")))
        val base = AppTheme.wrap(AppLanguage.wrap(app.createDisplayContext(display)))
        val context = ContextThemeWrapper(base, AppTheme.skin(base).style)
        val host = if (Build.VERSION.SDK_INT >= 35) {
            SurfaceControlViewHost(context, display, data.getParcelable("input", InputTransferToken::class.java))
        } else SurfaceControlViewHost(context, display, data.getBinder("token"))
        window = host
        registry.performAttach()
        registry.performRestore(null)
        lifecycle.currentState = Lifecycle.State.RESUMED
        val content = ComposeView(context)
        view = content
        content.setViewTreeLifecycleOwner(this)
        content.setViewTreeSavedStateRegistryOwner(this)
        val preview = data.getBoolean("preview")
        val playback = if (preview) null else OverlayDrivers(checkNotNull(client), data.getBoolean("sceneProbe"))
        drivers = playback
        content.setContent {
            BemTheme(dark = AppTheme.isDark(context)) {
                OverlayLibrary(preview, playback, ::fail)
            }
        }
        host.setView(content, width, height)
        val surface = checkNotNull(host.surfacePackage)
        try {
            client!!.send(Message.obtain(null, OverlayModelSurface.READY).apply {
                this.data = Bundle().apply { putParcelable("surface", surface) }
            })
        } finally {
            // A local Messenger (the settings preview) hands over the same object. A
            // remote Messenger sends a parcelled copy, so release our copy immediately.
            if (client!!.binder !is Binder) surface.release()
        }
    }

    private fun fail(error: Throwable) {
        if (closed) return
        android.util.Log.w("BetterEndfieldNext.Overlay", "Embedded model panel unavailable", error)
        runCatching { client?.send(Message.obtain(null, OverlayModelSurface.FAILED)) }
        close()
    }

    private fun close() {
        if (closed) return
        closed = true
        runCatching { client?.binder?.unlinkToDeath(this, 0) }
        client = null
        drivers = null
        if (lifecycle.currentState.isAtLeast(Lifecycle.State.CREATED)) {
            lifecycle.currentState = Lifecycle.State.DESTROYED
        }
        view?.disposeComposition()
        view = null
        window?.release()
        window = null
    }
}
