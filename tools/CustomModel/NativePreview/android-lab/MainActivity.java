package dev.betterendfield.nativepreview.lab;

import android.app.Activity;
import android.content.Intent;
import android.graphics.Insets;
import android.net.Uri;
import android.os.Bundle;
import android.view.WindowInsets;
import android.webkit.*;
import android.widget.FrameLayout;
import android.widget.TextView;
import dev.betterendfield.next.BemPreviewActivity;
import org.json.JSONObject;

import java.io.*;
import java.nio.file.Files;
import java.util.Collections;
import java.util.HashMap;
import java.util.HashSet;
import java.util.Map;
import java.util.Set;
import java.util.UUID;
import java.util.concurrent.ConcurrentHashMap;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import java.util.concurrent.RejectedExecutionException;
import java.util.concurrent.atomic.AtomicBoolean;
import java.util.regex.Matcher;

/** Developer-only host for the production BEM exporter and renderer. No installation or game process. */
public final class MainActivity extends Activity {
    private static final String HOST = "bem-preview.local";
    private static final AtomicBoolean FIRST_WINDOW = new AtomicBoolean(true);
    private final ExecutorService worker = Executors.newSingleThreadExecutor();
    private final AtomicBoolean loading = new AtomicBoolean();
    private final Map<String, BemPreviewActivity> scenes = new ConcurrentHashMap<>();
    private final Set<String> pages = new HashSet<>();
    private volatile boolean closed;
    private String current;
    private WebView web;
    private Smoke smoke;
    private File root, cancel;

    private static String uuid() { return UUID.randomUUID().toString().replace("-", ""); }

    @Override public void onCreate(Bundle state) {
        super.onCreate(state);
        try {
            File sessions = new File(getCacheDir().getCanonicalFile(), "bem-preview-lab");
            root = new File(sessions, uuid());
            if (!root.mkdirs() || !root.equals(root.getCanonicalFile())) throw new IOException();
            cancel = new File(root, "cancel");
            // A force-stop can leave stale cache files. Never clean the private inputs.
            if (FIRST_WINDOW.getAndSet(false)) {
                File[] old = sessions.listFiles();
                worker.execute(() -> {
                    if (old != null) for (File dir : old)
                        if (!dir.equals(root) && dir.getName().matches("[0-9a-f]{32}")) remove(dir);
                });
            }
            String[] names = getAssets().list("bem-preview");
            if (names != null) for (String name : names)
                if ("index.html".equals(name) || name.endsWith(".css") || name.endsWith(".js")) pages.add(name);
        } catch (IOException unavailable) {
            showError("无法创建私有预览缓存。");
            return;
        }
        String theme = getIntent().getStringExtra("theme");
        if (theme == null || !theme.matches("wpf|dark|ba|endfield|rhine")) theme = "ba";
        String page = "https://" + HOST + "/index.html?theme=" + theme + "&lang=zh";
        web = new WebView(this);
        WebView.setWebContentsDebuggingEnabled(false);
        if (getIntent().getBooleanExtra("smoke", false)) smoke = new Smoke(web, getWindow());
        web.setForceDarkAllowed(false);
        web.setBackgroundColor(0xffe6f3fc);
        FrameLayout content = new FrameLayout(this);
        content.addView(web, new FrameLayout.LayoutParams(-1, -1));
        content.setOnApplyWindowInsetsListener((v, insets) -> {
            Insets safe = safeInsets(insets);
            v.setPadding(safe.left, safe.top, safe.right, safe.bottom);
            return insets;
        });
        WebSettings settings = web.getSettings();
        settings.setJavaScriptEnabled(true);
        settings.setAllowFileAccess(false);
        settings.setAllowContentAccess(false);
        settings.setBlockNetworkLoads(true);
        settings.setMixedContentMode(WebSettings.MIXED_CONTENT_NEVER_ALLOW);
        settings.setCacheMode(WebSettings.LOAD_NO_CACHE);
        web.setWebChromeClient(new WebChromeClient() {
            @Override public void onPermissionRequest(PermissionRequest request) { request.deny(); }
            @Override public boolean onConsoleMessage(ConsoleMessage message) {
                if (smoke != null && message.messageLevel() == ConsoleMessage.MessageLevel.ERROR)
                    smoke.error("jsError", message.lineNumber() + " " + message.message());
                return true;
            }
        });
        web.setWebViewClient(new WebViewClient() {
            @Override public boolean shouldOverrideUrlLoading(WebView view, WebResourceRequest request) {
                return true;
            }
            @Override public WebResourceResponse shouldInterceptRequest(WebView view, WebResourceRequest request) {
                try { return local(request); }
                catch (IOException | SecurityException invalid) { return denied(); }
            }
            @Override public void onReceivedError(WebView view, WebResourceRequest req, WebResourceError err) {
                if (smoke != null) smoke.error("pageLoad", req.getUrl().getPath() + " " + err.getErrorCode());
            }
            @Override public void onReceivedHttpError(WebView view, WebResourceRequest req, WebResourceResponse resp) {
                if (smoke != null) smoke.error("httpError", req.getUrl().getPath() + " " + resp.getStatusCode());
            }
            @Override public void onPageFinished(WebView view, String url) {
                if (smoke != null && page.equals(url)) smoke.start();
            }
            @Override public boolean onRenderProcessGone(WebView view, RenderProcessGoneDetail detail) {
                if (smoke != null) smoke.error("rendererExit", "WebView renderer stopped");
                content.removeView(view);
                web = null;
                view.destroy();
                showError("预览进程已退出，请重新打开。");
                return true;
            }
        });
        web.addJavascriptInterface(new Bridge(), "BemHost");
        setContentView(content);
        web.loadUrl(page);
    }

    @Override protected void onNewIntent(Intent intent) {
        super.onNewIntent(intent);
        setIntent(intent);
        recreate();
    }

    static Insets safeInsets(WindowInsets insets) {
        if (android.os.Build.VERSION.SDK_INT >= 30)
            return insets.getInsetsIgnoringVisibility(WindowInsets.Type.systemBars() | WindowInsets.Type.displayCutout());
        return Insets.max(insets.getStableInsets(), insets.getSystemWindowInsets());
    }

    private void showError(String message) {
        TextView error = new TextView(this);
        error.setText(message);
        setContentView(error);
    }

    private static WebResourceResponse denied() {
        return new WebResourceResponse("text/plain", "UTF-8", 404, "Not Found",
                Collections.emptyMap(), new ByteArrayInputStream(new byte[0]));
    }

    private WebResourceResponse local(WebResourceRequest request) throws IOException {
        Uri uri = request.getUrl();
        if (closed || !"GET".equals(request.getMethod()) || !"https".equals(uri.getScheme())
                || !HOST.equals(uri.getEncodedAuthority())) return denied();
        String path = uri.getEncodedPath();
        if (path == null || !path.startsWith("/")) return denied();
        String name = path.substring(1);
        InputStream input;
        String mime;
        if (pages.contains(name)) {
            if (request.isForMainFrame() != name.equals("index.html")) return denied();
            input = getAssets().open("bem-preview/" + name);
            mime = name.endsWith(".html") ? "text/html" : name.endsWith(".css") ? "text/css" : "text/javascript";
        } else {
            Matcher match = BemPreviewActivity.REQUEST.matcher(name);
            if (request.isForMainFrame() || !match.matches()) return denied();
            BemPreviewActivity scene = scenes.get(match.group(1));
            if (scene == null) return denied();
            input = scene.open(match.group(2));
            mime = name.endsWith(".json") ? "application/json" : "application/octet-stream";
        }
        Map<String, String> headers = new HashMap<>();
        headers.put("Cache-Control", "no-store");
        headers.put("X-Content-Type-Options", "nosniff");
        headers.put("Content-Security-Policy", "frame-src 'none'; object-src 'none'; base-uri 'none'; form-action 'none'");
        return new WebResourceResponse(mime, path.endsWith(".bin") ? null : "UTF-8", 200, "OK", headers, input);
    }

    private void script(String code) {
        runOnUiThread(() -> { if (!closed && web != null) web.evaluateJavascript(code, null); });
    }

    public final class Bridge {
        @JavascriptInterface public void request(String raw) {
            if (closed || raw == null || raw.length() > 131072) return;
            try {
                JSONObject message = new JSONObject(raw);
                if ("save".equals(message.optString("type"))) {
                    script("window.bemPreviewSaveError('独立测试只读，不保存安装设置。')");
                    return;
                }
                if (!"load".equals(message.optString("type")) || !loading.compareAndSet(false, true)) return;
                worker.execute(() -> load(message));
            } catch (RejectedExecutionException closing) {
                loading.set(false);
            } catch (org.json.JSONException invalid) {
                script("window.bemPreviewError('预览请求无效。')");
            }
        }
    }

    private void load(JSONObject message) {
        String id = uuid();
        File output = new File(root, id);
        try {
            if (closed) return;
            if (smoke != null) smoke.capabilities(message.optJSONObject("gpu"));
            long start = android.os.SystemClock.elapsedRealtime();
            BemPreviewActivity exported = new BemPreviewActivity(getFilesDir(), output, cancel, message);
            if (closed) return;
            scenes.put(id, exported);
            String previous = current;
            current = id;
            for (String key : scenes.keySet()) {
                if (!id.equals(key) && !key.equals(previous)) {
                    scenes.remove(key);
                    remove(new File(root, key));
                }
            }
            if (smoke != null) smoke.exported(id, exported.mapped,
                    android.os.SystemClock.elapsedRealtime() - start);
            loading.set(false);
            script("window.bemPreviewLoad(" + JSONObject.quote(id) + ")");
        } catch (Exception | LinkageError invalid) {
            loading.set(false);
            remove(output);
            String error = invalid.getMessage() == null ? invalid.getClass().getSimpleName() : invalid.getMessage();
            script("window.bemPreviewError(" + JSONObject.quote(error) + ")");
            if (smoke != null) smoke.error("hostError", error);
        }
    }

    // Only called for directories created in the lab's private cache.
    private static void remove(File file) {
        if (!Files.isSymbolicLink(file.toPath()) && file.isDirectory()) {
            File[] children = file.listFiles();
            if (children != null) for (File child : children) remove(child);
        }
        file.delete();
    }

    @Override protected void onPause() {
        if (web != null) { script("window.bemPreviewPause?.(true)"); web.onPause(); }
        super.onPause();
    }
    @Override protected void onResume() {
        super.onResume();
        if (web != null) { web.onResume(); script("window.bemPreviewPause?.(false)"); }
    }
    @Override protected void onDestroy() {
        closed = true;
        if (smoke != null) smoke.stop();
        if (web != null) {
            web.removeJavascriptInterface("BemHost");
            ((android.view.ViewGroup) web.getParent()).removeView(web);
            web.destroy();
            web = null;
        }
        if (cancel != null) {
            try { cancel.createNewFile(); } catch (IOException ignored) {}
            worker.execute(() -> { scenes.clear(); remove(root); });
        }
        worker.shutdown();
        super.onDestroy();
    }
}
