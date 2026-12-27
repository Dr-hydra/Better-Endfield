package dev.betterendfield.next

import android.annotation.SuppressLint
import android.app.Activity
import android.content.Intent
import android.content.SharedPreferences
import android.net.Uri
import android.os.Bundle
import android.view.ViewGroup
import android.webkit.*
import android.widget.Toast
import androidx.activity.compose.setContent
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.*
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.unit.dp
import androidx.compose.ui.viewinterop.AndroidView
import androidx.lifecycle.lifecycleScope
import dev.betterendfield.next.ui.*
import kotlinx.coroutines.*
import kotlinx.coroutines.sync.Mutex
import kotlinx.coroutines.sync.withLock
import org.json.JSONArray
import org.json.JSONObject
import java.io.File

/** An author page is bound to one installed generation for the entire activity. */
internal class BemWebActivity : ModuleActivity() {
    companion object {
        private const val REQUEST = 7421
        private const val GENERATION = "generation"

        @JvmStatic fun open(activity: Activity, generation: String) {
            activity.startActivityForResult(
                Intent(activity, BemWebActivity::class.java).putExtra(GENERATION, generation), REQUEST)
        }

        @JvmStatic fun handleResult(page: BemInstallPage, request: Int, result: Int, data: Intent?): Boolean {
            if (request != REQUEST) return false
            if (result == RESULT_OK) data?.getStringExtra(GENERATION)?.let(page::showDetails)
            return true
        }
    }

    private val generation by lazy { intent.getStringExtra(GENERATION).orEmpty() }
    private val serial = Mutex()
    private var browser: WebView? = null
    private var channel: WebMessagePort? = null
    private var timer: Job? = null
    private var previous: String? = null
    private var name by mutableStateOf("")
    private var enabled by mutableStateOf(false)
    private var loaded by mutableStateOf(false)
    private var active = false
    private var listening = false
    private lateinit var files: BemWebContent
    private lateinit var directory: File
    private lateinit var metadata: JSONObject
    private val observer = SharedPreferences.OnSharedPreferenceChangeListener { _, key ->
        if (key == BemInstaller.INDEX && listening && active) refresh()
    }

    override fun onCreate(state: Bundle?) {
        super.onCreate(state)
        lifecycleScope.launch {
            try {
                withContext(Dispatchers.IO) {
                    val entry = installed()
                    directory = BemPackageAssets.webRoot(this@BemWebActivity, entry) ?: error("Missing page")
                    metadata = BemPackageAssets.authorMetadata(this@BemWebActivity, entry)
                    files = BemWebContent(assets, directory, AppTheme.skin(this@BemWebActivity))
                }
                if (isFinishing) return@launch
                val view = WebView(this@BemWebActivity)
                browser = view
                configure(view)
                setContent { BemTheme { Panel(view) } }
                ThemeBackgrounds.attach(this@BemWebActivity)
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
    private fun Panel(view: WebView) {
        val palette = LocalBemPalette.current
        Column(Modifier.fillMaxSize().windowInsetsPadding(WindowInsets.safeDrawing)) {
            Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically) {
                Box(Modifier.weight(1f)) {
                    PageHeader(name, "‹", Runnable { finish() }, stringResource(R.string.library_standard),
                        Runnable { standard() })
                }
                SquareSwitch(enabled, {
                    requestModelToggle(this@BemWebActivity, listOf(generation), !enabled,
                        { changes -> edit(toggle = changes) }, { saveFailed() })
                }, Modifier.padding(end = 12.dp),
                    enabled = loaded, label = stringResource(R.string.bem_page_enable))
            }
            Box(Modifier.weight(1f).fillMaxWidth().padding(horizontal = 12.dp).padding(bottom = 12.dp)) {
                AndroidView(factory = { view }, modifier = Modifier.fillMaxSize())
                if (!loaded) Box(Modifier.fillMaxSize().background(palette.paper),
                    contentAlignment = Alignment.Center) {
                    Txt(stringResource(R.string.bem_page_waiting), palette.text)
                }
            }
        }
    }

    @SuppressLint("SetJavaScriptEnabled")
    private fun configure(view: WebView) {
        // With WRAP_CONTENT Chromium resolves percentage-height iframes against
        // a zero-height layout viewport even if Compose measures the view exactly.
        view.layoutParams = ViewGroup.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT)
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
                if (view !== browser || url != BemWebContent.SHELL || channel != null || isFinishing) return
                try {
                    // Only the APK-owned parent receives this port. No Java object is
                    // injected into the author frame or exposed via a URL handler.
                    val ports = view.createWebMessageChannel()
                    channel = ports[0]
                    ports[0].setWebMessageCallback(object : WebMessagePort.WebMessageCallback() {
                        override fun onMessage(port: WebMessagePort, message: WebMessage) {
                            if (channel === port && !isFinishing) receive(message.data.orEmpty())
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
                closeBrowser()
                standard(R.string.bem_page_failed)
                return true
            }
        }
    }

    private fun timeout() {
        timer?.cancel()
        timer = lifecycleScope.launch {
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
            "loaded" -> { timer?.cancel(); loaded = true }
            "sdk" -> {
                val seq = request.optLong("seq")
                if (seq < 1) return
                val args = request.optJSONObject("args")
                val method = request.optString("method")
                when {
                    !active || !loaded -> reply(seq, "Inactive panel")
                    args == null -> reply(seq, "Invalid request")
                    method == "apply" || method == "reset" -> edit(seq, method, args)
                    method in setOf("play", "pause", "stop", "speed") -> reply(seq, "Unknown driver")
                    else -> reply(seq, "Invalid request")
                }
            }
        }
    }

    private fun installed(): JSONObject {
        val entries = BemInstaller.index(this)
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
        lifecycleScope.launch {
            serial.withLock {
                if (isFinishing || browser == null) return@withLock
                if (seq != null && !active) { reply(seq, "Inactive panel"); return@withLock }
                try {
                    val snapshot = withContext(Dispatchers.IO) {
                        val entry = synchronized(BemInstaller::class.java) {
                            val current = installed()
                            if (BemPackageAssets.webRoot(this@BemWebActivity, current) != directory)
                                error("Inactive panel")
                            val changes = toggle ?: args?.let { JSONArray().put(BemWebModel.change(current, method, it)) }
                            if (changes == null) current
                            else {
                                BemInstaller.saveAll(this@BemWebActivity, changes)
                                installed()
                            }
                        }
                        BemWebModel.snapshot(entry, metadata, Text.of("外观"))
                    }
                    if (isFinishing || browser == null) return@withLock
                    val encoded = snapshot.toString()
                    if (previous != encoded) {
                        if (previous == null) timeout()
                        previous = encoded
                        name = snapshot.getJSONObject("info").getString("name")
                        enabled = snapshot.getJSONObject("state").getBoolean("enabled")
                        send(JSONObject().put("type", "state").put("snapshot", snapshot))
                    }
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

    private fun send(message: JSONObject) {
        if (isFinishing) return
        try { channel?.postMessage(WebMessage(message.put("base", files.base).toString())) }
        catch (_: RuntimeException) { standard(R.string.bem_page_failed) }
    }

    private fun reply(seq: Long, error: String? = null) =
        send(JSONObject().put("type", "reply").put("seq", seq).put("error", error))

    private fun saveFailed() = Toast.makeText(this, R.string.bem_page_save_error, Toast.LENGTH_SHORT).show()

    private fun standard(message: Int = 0) {
        if (isFinishing || isDestroyed) return
        if (message != 0) Toast.makeText(this, message, Toast.LENGTH_SHORT).show()
        setResult(RESULT_OK, Intent().putExtra(GENERATION, generation))
        finish()
    }

    override fun onResume() {
        super.onResume()
        active = true
        FrameworkSettings.open(this).registerOnSharedPreferenceChangeListener(observer)
        browser?.onResume()
        if (listening) refresh()
    }

    override fun onPause() {
        active = false
        FrameworkSettings.open(this).unregisterOnSharedPreferenceChangeListener(observer)
        browser?.onPause()
        super.onPause()
    }

    private fun closeBrowser() {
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

    override fun onDestroy() {
        closeBrowser()
        super.onDestroy()
    }
}
