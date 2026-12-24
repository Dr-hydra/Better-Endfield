package dev.betterendfield.next

import android.app.DownloadManager
import android.content.Intent
import android.net.Uri
import android.os.Bundle
import android.os.Environment
import android.view.View
import android.webkit.CookieManager
import android.webkit.RenderProcessGoneDetail
import android.webkit.URLUtil
import android.webkit.ValueCallback
import android.webkit.WebChromeClient
import android.webkit.WebResourceError
import android.webkit.WebResourceRequest
import android.webkit.WebResourceResponse
import android.webkit.WebSettings
import android.webkit.WebView
import android.webkit.WebViewClient
import android.widget.Button
import android.widget.LinearLayout
import android.widget.TextView
import android.widget.Toast
import androidx.activity.OnBackPressedCallback
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.ui.platform.ComposeView
import androidx.core.view.WindowInsetsCompat
import dev.betterendfield.next.ui.BemTheme
import dev.betterendfield.next.ui.PageHeader

/** A standalone web surface, isolated from the local BEM preview's native bridge. */
internal class WorkshopActivity : ModuleActivity() {
    private val home = Uri.parse("https://endfield.03250799.xyz/endfield/")
    private lateinit var root: LinearLayout
    private lateinit var failure: LinearLayout
    private var browser: WebView? = null
    private var pending: ValueCallback<Array<Uri>>? = null
    private val picker = registerForActivityResult(ActivityResultContracts.StartActivityForResult()) { result ->
        val callback = pending ?: return@registerForActivityResult
        pending = null
        val data = result.data
        val files = if (result.resultCode == RESULT_OK && onSite(currentUri())) {
            val clip = data?.clipData
            val selected = if (clip != null) (0 until clip.itemCount).mapNotNull { clip.getItemAt(it).uri }
                           else listOfNotNull(data?.data)
            selected.filter { it.scheme == "content" && it.authority?.startsWith("$packageName.") == false }
                .distinct().toTypedArray().takeIf { it.isNotEmpty() }
        } else null
        callback.onReceiveValue(files)
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        title = Text.of("创意工坊")
        root = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setBackgroundColor(getColor(R.color.app_background))
            setOnApplyWindowInsetsListener { v, insets ->
                val bars = WindowInsetsCompat.toWindowInsetsCompat(insets, v)
                    .getInsets(WindowInsetsCompat.Type.systemBars() or
                        WindowInsetsCompat.Type.displayCutout() or
                        WindowInsetsCompat.Type.ime())
                v.setPadding(bars.left, bars.top, bars.right, bars.bottom)
                insets
            }
        }
        setContentView(root)
        root.addView(ComposeView(this).apply {
            setContent {
                BemTheme {
                    PageHeader(Text.of("创意工坊"), "‹", Runnable { back() },
                        Text.of("用系统浏览器打开"), Runnable { openExternal(pageUri()) })
                }
            }
        }, LinearLayout.LayoutParams(-1, -2))
        failure = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            gravity = android.view.Gravity.CENTER
            visibility = View.GONE
            addView(TextView(context).apply {
                text = Text.of("工坊加载失败，请重试或用系统浏览器打开。")
                gravity = android.view.Gravity.CENTER
                setTextColor(getColor(R.color.text_primary))
            })
            addView(Button(context).apply {
                text = Text.of("重试加载")
                setOnClickListener { load(home) }
            }, LinearLayout.LayoutParams(-2, -2))
        }
        root.addView(failure, LinearLayout.LayoutParams(-1, 0, 1f))
        onBackPressedDispatcher.addCallback(this, object : OnBackPressedCallback(true) {
            override fun handleOnBackPressed() = back()
        })
        root.requestApplyInsets()
        load(home.buildUpon().encodedFragment(savedInstanceState?.getString("workshopRoute")).build())
    }

    private fun currentUri() = Uri.parse(browser?.url.orEmpty())

    private fun onSite(uri: Uri) = uri.scheme == "https" && uri.host == home.host &&
        uri.userInfo == null && uri.port in listOf(-1, 443) && uri.path.orEmpty().startsWith("/endfield/")

    // Only hand off normal workshop pages. Never forward a login callback or temporary query.
    private fun pageUri(): Uri {
        val uri = currentUri()
        return if (onSite(uri) && uri.path == home.path) home.buildUpon().encodedFragment(uri.encodedFragment).build() else home
    }

    private fun back() {
        val web = browser
        if (web != null && web.canGoBack() && web.visibility == View.VISIBLE) web.goBack() else finish()
    }

    private fun openExternal(uri: Uri) {
        if (uri.scheme !in listOf("http", "https") || uri.host.isNullOrEmpty() || uri.userInfo != null) return
        try {
            startActivity(Intent(Intent.ACTION_VIEW, uri).addCategory(Intent.CATEGORY_BROWSABLE))
        } catch (_: RuntimeException) {
            Toast.makeText(this, Text.of("无法打开创意工坊"), Toast.LENGTH_SHORT).show()
        }
    }

    private fun fail() {
        browser?.visibility = View.GONE
        failure.visibility = View.VISIBLE
    }

    private fun load(uri: Uri) {
        disposeBrowser()
        failure.visibility = View.GONE
        try {
            val web = WebView(this)
            browser = web
            web.settings.apply {
                javaScriptEnabled = true
                domStorageEnabled = true
                allowFileAccess = false
                allowContentAccess = false
                mixedContentMode = WebSettings.MIXED_CONTENT_NEVER_ALLOW
                setSupportMultipleWindows(false)
            }
            web.webViewClient = object : WebViewClient() {
                override fun shouldOverrideUrlLoading(view: WebView, request: WebResourceRequest): Boolean {
                    if (!request.isForMainFrame) return false
                    val target = request.url
                    if (onSite(target)) return false
                    // Keep GitHub sign-in and callback in the same cookie store.
                    if (target.scheme == "https" && target.host == "github.com" &&
                        target.userInfo == null && target.port in listOf(-1, 443) &&
                        (target.path.orEmpty().startsWith("/login") || currentUri().host == "github.com")) return false
                    if (request.hasGesture()) openExternal(target)
                    return true
                }

                override fun onReceivedError(view: WebView, request: WebResourceRequest, error: WebResourceError) {
                    if (request.isForMainFrame && view === browser) fail()
                }

                override fun onReceivedHttpError(view: WebView, request: WebResourceRequest, error: WebResourceResponse) {
                    if (request.isForMainFrame && view === browser) fail()
                }

                override fun onRenderProcessGone(view: WebView, detail: RenderProcessGoneDetail): Boolean {
                    if (view === browser) {
                        disposeBrowser()
                        fail()
                    }
                    return true
                }
            }
            web.webChromeClient = object : WebChromeClient() {
                override fun onShowFileChooser(view: WebView, callback: ValueCallback<Array<Uri>>,
                                                params: FileChooserParams): Boolean {
                    if (view !== browser || !onSite(currentUri()) || pending != null) return false
                    pending = callback
                    val types = params.acceptTypes.filter { it.contains('/') }
                    try {
                        picker.launch(Intent(Intent.ACTION_OPEN_DOCUMENT).apply {
                            addCategory(Intent.CATEGORY_OPENABLE)
                            type = "*/*"
                            putExtra(Intent.EXTRA_ALLOW_MULTIPLE, params.mode == FileChooserParams.MODE_OPEN_MULTIPLE)
                            if (types.isNotEmpty()) putExtra(Intent.EXTRA_MIME_TYPES, types.toTypedArray())
                        })
                    } catch (_: RuntimeException) {
                        pending = null
                        callback.onReceiveValue(null)
                        Toast.makeText(this@WorkshopActivity, Text.of("无法打开文件选择器"), Toast.LENGTH_SHORT).show()
                    }
                    return true
                }
            }
            web.setDownloadListener { url, agent, disposition, mime, _ ->
                download(Uri.parse(url), agent, disposition.orEmpty(), mime)
            }
            root.addView(web, LinearLayout.LayoutParams(-1, 0, 1f))
            web.loadUrl(uri.toString())
        } catch (_: RuntimeException) {
            fail()
        }
    }

    private fun download(uri: Uri, agent: String?, disposition: String, mime: String?) {
        if (!onSite(uri) || !uri.path.orEmpty().matches(Regex("/endfield/media/[a-f0-9-]{36}"))) {
            openExternal(uri)
            return
        }
        val url = uri.toString()
        val encoded = Regex("filename\\*=UTF-8''([^;]+)", RegexOption.IGNORE_CASE).find(disposition)
        val name = (encoded?.let { Uri.decode(it.groupValues[1]) } ?: URLUtil.guessFileName(url, disposition, mime))
            .replace(Regex("[/\\\\\\p{Cntrl}]"), "_").trim(' ', '.').ifEmpty { "download" }
        try {
            val job = DownloadManager.Request(uri).apply {
                setTitle(name)
                setDestinationInExternalPublicDir(Environment.DIRECTORY_DOWNLOADS, name)
                setNotificationVisibility(DownloadManager.Request.VISIBILITY_VISIBLE_NOTIFY_COMPLETED)
                if (!agent.isNullOrBlank()) addRequestHeader("User-Agent", agent)
                CookieManager.getInstance().getCookie(url)?.let { addRequestHeader("Cookie", it) }
            }
            getSystemService(DownloadManager::class.java).enqueue(job)
            Toast.makeText(this, Text.of("已开始下载"), Toast.LENGTH_SHORT).show()
        } catch (_: RuntimeException) {
            openExternal(uri)
        }
    }

    override fun onSaveInstanceState(outState: Bundle) {
        outState.putString("workshopRoute", pageUri().encodedFragment)
        super.onSaveInstanceState(outState)
    }

    override fun onResume() {
        super.onResume()
        browser?.onResume()
    }

    override fun onPause() {
        browser?.onPause()
        super.onPause()
    }

    private fun disposeBrowser() {
        pending?.onReceiveValue(null)
        pending = null
        browser?.let {
            root.removeView(it)
            it.destroy()
        }
        browser = null
    }

    override fun onDestroy() {
        disposeBrowser()
        super.onDestroy()
    }
}
