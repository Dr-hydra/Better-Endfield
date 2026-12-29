package dev.betterendfield.next

import android.annotation.SuppressLint
import android.content.Context
import android.content.SharedPreferences
import android.net.Uri
import android.view.ViewGroup
import android.webkit.*
import android.widget.Toast
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.*
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clipToBounds
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.platform.LocalView
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.viewinterop.AndroidView
import androidx.lifecycle.DefaultLifecycleObserver
import androidx.lifecycle.LifecycleOwner
import androidx.lifecycle.findViewTreeLifecycleOwner
import dev.betterendfield.next.ui.*
import kotlinx.coroutines.*
import kotlinx.coroutines.sync.Mutex
import kotlinx.coroutines.sync.withLock
import org.json.JSONArray
import org.json.JSONObject
import java.io.File

/** Both the activity and the embedded manager use this same isolated author document. */
@Composable
internal fun rememberBemWebPanel(
    generation: String, readOnly: Boolean, playback: ModelPlayback? = null, onStandard: (Int) -> Unit,
): BemWebPanel {
    val context = LocalContext.current
    val owner = checkNotNull(LocalView.current.findViewTreeLifecycleOwner())
    val scope = rememberCoroutineScope()
    val fallback by rememberUpdatedState(onStandard)
    val page = remember(context, generation, readOnly, playback) {
        BemWebPanel(context, scope, generation, readOnly, playback) { fallback(it) }
    }
    LaunchedEffect(page, playback?.json) { page.driversChanged() }
    DisposableEffect(owner, page) {
        owner.lifecycle.addObserver(page)
        page.open()
        onDispose {
            owner.lifecycle.removeObserver(page)
            page.close()
        }
    }
    return page
}

internal class BemWebPanel(
    private val context: Context,
    private val scope: CoroutineScope,
    private val generation: String,
    private val readOnly: Boolean,
    private val playback: ModelPlayback?,
    private val onStandard: (Int) -> Unit,
) : DefaultLifecycleObserver {
    private var closed = false
    private val serial = Mutex()
    private var browser by mutableStateOf<WebView?>(null)
    private var channel: WebMessagePort? = null
    private var timer: Job? = null
    private var previous: String? = null
    private var snapshot: JSONObject? = null
    private var ready = false
    var name by mutableStateOf("")
        private set
    var enabled by mutableStateOf(false)
        private set
    var loaded by mutableStateOf(false)
        private set
    private var active = false
    private var listening = false
    private lateinit var files: BemWebContent
    private lateinit var directory: File
    private lateinit var metadata: JSONObject
    private val observer = SharedPreferences.OnSharedPreferenceChangeListener { _, key ->
        if (key == BemInstaller.INDEX && listening && active) refresh()
    }

    fun open() {
        scope.launch {
            try {
                withContext(Dispatchers.IO) {
                    val entry = installed()
                    directory = BemPackageAssets.webRoot(context, entry) ?: error("Missing page")
                    metadata = BemPackageAssets.authorMetadata(context, entry)
                    files = BemWebContent(context.assets, directory, AppTheme.skin(context))
                }
                if (closed) return@launch
                val view = WebView(context)
                browser = view
                configure(view)
                if (!active) view.onPause()
                timeout()
                view.loadUrl(BemWebContent.SHELL)
            } catch (e: CancellationException) {
                throw e
            } catch (_: Exception) {
                standard(R.string.bem_page_failed)
            }
        }
    }

    @Composable
    fun Content(modifier: Modifier) {
        val palette = LocalBemPalette.current
        Box(modifier.clipToBounds().background(if (loaded) Color.White else palette.bg)) {
            browser?.let { view -> AndroidView(factory = { view }, modifier = Modifier.fillMaxSize().clipToBounds()) }
            if (!loaded) Box(Modifier.fillMaxSize().background(palette.paper),
                contentAlignment = Alignment.Center) {
                Txt(stringResource(R.string.bem_page_waiting), palette.text)
            }
        }
    }

    fun toggle(changes: JSONArray) {
        if (active && !closed && !readOnly) edit(toggle = changes)
    }

    @SuppressLint("SetJavaScriptEnabled")
    private fun configure(view: WebView) {
        // With WRAP_CONTENT Chromium resolves percentage-height iframes against
        // a zero-height layout viewport even if Compose measures the view exactly.
        view.layoutParams = ViewGroup.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT)
        // Do not let a newly attached Chromium surface clear the host toolbar white.
        view.setBackgroundColor(android.graphics.Color.TRANSPARENT)
        view.settings.apply {
            javaScriptEnabled = true
            allowFileAccess = false
            allowContentAccess = false
            blockNetworkLoads = true
            domStorageEnabled = false
            mixedContentMode = WebSettings.MIXED_CONTENT_NEVER_ALLOW
            cacheMode = WebSettings.LOAD_NO_CACHE
            setGeolocationEnabled(false)
            setSupportMultipleWindows(true)
            javaScriptCanOpenWindowsAutomatically = false
        }
        CookieManager.getInstance().setAcceptThirdPartyCookies(view, false)
        view.setDownloadListener { _, _, _, _, _ -> }
        view.webChromeClient = object : WebChromeClient() {
            override fun onPermissionRequest(request: PermissionRequest) = request.deny()
            override fun onJsAlert(view: WebView, url: String?, message: String?, result: JsResult) = cancel(result)
            override fun onJsConfirm(view: WebView, url: String?, message: String?, result: JsResult) = cancel(result)
            override fun onJsPrompt(view: WebView, url: String?, message: String?, defaultValue: String?,
                                    result: JsPromptResult) = cancel(result)
            private fun cancel(result: JsResult): Boolean { result.cancel(); return true }
        }
        view.webViewClient = object : WebViewClient() {
            override fun shouldInterceptRequest(view: WebView, request: WebResourceRequest) = files.serve(request)

            override fun shouldOverrideUrlLoading(view: WebView, request: WebResourceRequest): Boolean =
                request.isForMainFrame || request.url.toString() != files.base + "index.html"

            override fun onPageFinished(view: WebView, url: String) {
                if (view !== browser || url != BemWebContent.SHELL || channel != null || closed) return
                try {
                    // Only the APK-owned parent receives this port. No Java object is
                    // injected into the author frame or exposed via a URL handler.
                    val ports = view.createWebMessageChannel()
                    channel = ports[0]
                    ports[0].setWebMessageCallback(object : WebMessagePort.WebMessageCallback() {
                        override fun onMessage(port: WebMessagePort, message: WebMessage) {
                            if (channel === port && !closed) receive(message.data.orEmpty())
                        }
                    })
                    view.postWebMessage(WebMessage("bem:connect", arrayOf(ports[1])),
                        Uri.parse(BemWebContent.SHELL))
                } catch (_: RuntimeException) { standard(R.string.bem_page_failed) }
            }

            override fun onReceivedError(view: WebView, request: WebResourceRequest, error: WebResourceError) {
                if (request.isForMainFrame || request.url.toString() == files.base + "index.html")
                    standard(R.string.bem_page_failed)
            }

            override fun onRenderProcessGone(view: WebView, detail: RenderProcessGoneDetail): Boolean {
                standard(R.string.bem_page_failed)
                return true
            }
        }
    }

    private fun timeout() {
        timer?.cancel()
        timer = scope.launch {
            delay(5500)
            if (!loaded) standard(R.string.bem_page_failed)
        }
    }

    private fun receive(message: String) {
        if (message.length > 65536) return
        val request = try { JSONObject(message) } catch (_: Exception) { return }
        val command = request.optString("cmd")
        if (command == "ready" && !listening) {
            listening = true
            refresh()
            return
        }
        if (!listening || request.optString("base") != files.base) return
        when (command) {
            "standard" -> standard(R.string.bem_page_failed)
            "loaded" -> {
                ready = true
                val view = browser ?: return
                view.postVisualStateCallback(0, object : WebView.VisualStateCallback() {
                    override fun onComplete(requestId: Long) {
                        if (view === browser && !closed) { timer?.cancel(); loaded = true }
                    }
                })
            }
            "sdk" -> {
                val seq = request.optLong("seq")
                if (seq < 1) return
                val args = request.optJSONObject("args")
                val method = request.optString("method")
                when {
                    !active || !ready || readOnly -> reply(seq, "Inactive panel")
                    args == null -> reply(seq, "Invalid request")
                    method == "apply" || method == "reset" -> edit(seq, method, args)
                    method in setOf("play", "pause", "stop", "speed") -> {
                        if (playback == null) reply(seq, "Unknown driver")
                        else scope.launch {
                            serial.withLock {
                                if (closed || !active) return@withLock
                                val error = playback.command(method, args)
                                driversChanged()
                                reply(seq, error)
                            }
                        }
                    }
                    else -> reply(seq, "Invalid request")
                }
            }
        }
    }

    private fun installed(): JSONObject {
        val entries = BemInstaller.index(context)
        for (i in 0 until entries.length()) {
            val entry = entries.getJSONObject(i)
            if (entry.getString("generation") == generation) return entry
        }
        error("Inactive panel")
    }

    private fun refresh() = edit()

    /** Serialize SDK edits, native controls and external index notifications.
     * Re-read inside the same lock as the installer so a patch cannot undo a later save. */
    private fun edit(seq: Long? = null, method: String = "", args: JSONObject? = null, toggle: JSONArray? = null) {
        scope.launch {
            serial.withLock {
                if (closed || browser == null) return@withLock
                if (seq != null && !active) { reply(seq, "Inactive panel"); return@withLock }
                try {
                    val snapshot = withContext(Dispatchers.IO) {
                        val entry = synchronized(BemInstaller::class.java) {
                            val current = installed()
                            if (BemPackageAssets.webRoot(context, current) != directory)
                                error("Inactive panel")
                            val changes = toggle ?: args?.let { JSONArray().put(BemWebModel.change(current, method, it)) }
                            if (changes == null) current
                            else {
                                BemInstaller.saveAll(context, changes)
                                installed()
                            }
                        }
                        BemWebModel.snapshot(entry, metadata, Text.of("外观"))
                    }
                    if (closed || browser == null) return@withLock
                    this@BemWebPanel.snapshot = snapshot
                    driversChanged()
                    if (seq != null) reply(seq)
                } catch (e: CancellationException) {
                    throw e
                } catch (_: Exception) {
                    when {
                        seq != null -> reply(seq, "Invalid selection or save failed")
                        toggle != null -> saveFailed()
                        else -> standard(R.string.bem_page_failed)
                    }
                }
            }
        }
    }

    fun driversChanged() {
        val current = snapshot ?: return
        if (closed || !active) return
        val state = current.getJSONObject("state")
        if (playback != null) {
            current.getJSONObject("info").getJSONObject("hostCapabilities").put("liveDrivers", true)
            state.put("drivers", JSONArray(playback.json))
        }
        val encoded = current.toString()
        if (previous == encoded) return
        if (previous == null) timeout()
        previous = encoded
        name = current.getJSONObject("info").getString("name")
        enabled = state.getBoolean("enabled")
        send(JSONObject().put("type", "state").put("snapshot", current))
    }

    private fun send(message: JSONObject) {
        if (closed) return
        try { channel?.postMessage(WebMessage(message.put("base", files.base).toString())) }
        catch (_: RuntimeException) { standard(R.string.bem_page_failed) }
    }

    private fun reply(seq: Long, error: String? = null) =
        send(JSONObject().put("type", "reply").put("seq", seq).put("error", error))

    fun saveFailed() = Toast.makeText(context, R.string.bem_page_save_error, Toast.LENGTH_SHORT).show()

    private fun standard(message: Int) {
        if (closed) return
        close()
        onStandard(message)
    }

    override fun onResume(owner: LifecycleOwner) {
        if (closed) return
        active = true
        FrameworkSettings.open(context).registerOnSharedPreferenceChangeListener(observer)
        browser?.onResume()
        if (listening) refresh()
    }

    override fun onPause(owner: LifecycleOwner) = pause()

    private fun pause() {
        if (!active) return
        active = false
        FrameworkSettings.open(context).unregisterOnSharedPreferenceChangeListener(observer)
        browser?.onPause()
    }

    fun close() {
        if (closed) return
        closed = true
        pause()
        timer?.cancel()
        listening = false
        runCatching { channel?.close() }
        channel = null
        browser?.let {
            (it.parent as? ViewGroup)?.removeView(it)
            it.destroy()
        }
        browser = null
    }
}
