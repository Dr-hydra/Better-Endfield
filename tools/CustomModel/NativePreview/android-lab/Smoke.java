package dev.betterendfield.nativepreview.lab;

import android.graphics.Bitmap;
import android.graphics.Insets;
import android.graphics.Rect;
import android.os.Build;
import android.os.Handler;
import android.os.Looper;
import android.util.AtomicFile;
import android.util.Log;
import android.view.PixelCopy;
import android.view.View;
import android.view.Window;
import android.webkit.WebView;
import org.json.JSONException;
import org.json.JSONObject;
import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.nio.charset.StandardCharsets;

/** Enabled only by the boolean smoke extra. Only diagnostic metadata goes to logcat. */
final class Smoke {
    private static final String TAG = "BEMNativeLab";
    private final WebView web;
    private final Window window;
    private final AtomicFile screenshot, report;
    private String scene;
    private int mapped;
    private long exportMs;
    private final Handler main = new Handler(Looper.getMainLooper());
    private boolean started, stopped, captured, restarted;
    private int firstClip = -1, sampledClip = -1, firstFrame = -1, target = -1;
    private JSONObject last;

    Smoke(WebView web, Window window) {
        this.web = web;
        this.window = window;
        screenshot = new AtomicFile(new File(web.getContext().getCacheDir(), "preview.png"));
        screenshot.delete();
        report = new AtomicFile(new File(web.getContext().getCacheDir(), "result.json"));
        report.delete();
    }

    void start() {
        if (started || stopped) return;
        started = true;
        web.evaluateJavascript("window.addEventListener('unhandledrejection', e => console.error(String(e.reason)))", null);
        main.postDelayed(() -> finish(false, "timeout"), 60000);
        sample();
    }

    void stop() {
        stopped = true;
        main.removeCallbacksAndMessages(null);
    }

    void capabilities(JSONObject gpu) throws JSONException {
        Log.i(TAG, new JSONObject().put("event", "capabilities").put("gpu", gpu).toString());
    }

    void exported(String id, int count, long duration) {
        main.post(() -> {
            if (stopped) return;
            scene = id;
            mapped = count;
            exportMs = duration;
            Log.i(TAG, "JNI scene=" + scene + " mapped=" + mapped + " exportMs=" + exportMs);
        });
    }

    void error(String event, String message) {
        main.post(() -> {
            if (stopped) return;
            try {
                Log.e(TAG, new JSONObject().put("event", event)
                        .put("message", message.substring(0, Math.min(message.length(), 600))).toString());
            } catch (JSONException ignored) {}
            finish(false, event);
        });
    }

    private void finish(boolean ok, String reason) {
        if (stopped) return;
        stop();
        try {
            JSONObject result = last != null ? last : new JSONObject();
            boolean switched = firstClip >= 0 && target >= 0 && firstClip != target
                    && sampledClip == target && result.optInt("clip", -1) == target;
            String switchStatus = switched ? "observed" : target >= 0 ? "failed"
                    : result.optInt("clips") < 2 ? "skipped-no-alternative" : "skipped-unavailable";
            String text = result.put("event", "result").put("ok", ok).put("reason", reason)
                    .put("device", Build.MODEL).put("sdk", Build.VERSION.SDK_INT)
                    .put("sampleBytes", scene == null ? 0 : new File(web.getContext().getFilesDir(), "sample.bem").length())
                    .put("scene", scene).put("mapped", mapped).put("exportMs", exportMs)
                    .put("switchStatus", switchStatus).put("targetClip", target)
                    .put("firstFrame", firstFrame).put("advanced", sampledClip >= 0 && result.optInt("frame") != firstFrame)
                    .put("firstClip", firstClip).put("switched", switched).put("captured", captured).toString();
            Log.i(TAG, text);
            FileOutputStream output = null;
            try {
                output = report.startWrite();
                output.write(text.getBytes(StandardCharsets.UTF_8));
                report.finishWrite(output);
            } catch (IOException failure) {
                report.failWrite(output);
                Log.e(TAG, "Cannot save the private smoke report");
            }
        } catch (JSONException ignored) {}
    }

    private void sample() {
        if (stopped) return;
        web.evaluateJavascript(SAMPLE, json -> {
            if (stopped) return;
            try {
                last = new JSONObject(json);
                Log.i(TAG, last.put("event", "sample").toString());
                if (last.has("fault")) { error("jsError", last.getString("fault")); return; }
                if (last.optInt("glError") != 0 || last.optInt("errors") != 0 || last.has("pageError")) {
                    finish(false, "render"); return;
                }
                if (last.optBoolean("ready") && last.getInt("pending") == 0 && last.optInt("pixels") > 0) {
                    int count = last.optInt("clips");
                    int clip = last.optInt("clip", -1), frame = last.optInt("frame", -1);
                    if (count == 0) {
                        if (captured) finish(true, "static");
                        else captureAfterDraw();
                        return;
                    }
                    if (clip < 0 || frame < 0 || last.optInt("skins") == 0) {
                        finish(false, "missing-skin-or-frame"); return;
                    }
                    if (firstClip < 0) firstClip = clip;
                    if (target < 0 || target == clip) {
                        if (sampledClip != clip) {
                            sampledClip = clip;
                            firstFrame = frame;
                            restarted = false;
                        }
                        boolean single = last.optBoolean("singlePose");
                        if (!single && !last.optBoolean("playing") && frame == firstFrame && !restarted) {
                            restarted = true;
                            web.evaluateJavascript("document.getElementById('playback').click()", null);
                        } else if (!captured) {
                            captureAfterDraw();
                            return;
                        } else if (frame != firstFrame || single) {
                            if (count < 2 || !last.optBoolean("canSwitch") || target == clip) {
                                finish(true, single ? "single-pose" : "played"); return;
                            }
                            target = (clip + 1) % count;
                            Log.i(TAG, new JSONObject().put("event", "switch").put("index", target).toString());
                            web.evaluateJavascript("document.getElementById('next').click()", null);
                        }
                    }
                }
                main.postDelayed(this::sample, 280);
            } catch (Exception invalid) { error("jsError", "Cannot parse preview status"); }
        });
    }

    private void captureAfterDraw() {
        web.postVisualStateCallback(1, new WebView.VisualStateCallback() {
            @Override public void onComplete(long id) {
                if (!stopped) web.postOnAnimation(Smoke.this::capture);
            }
        });
    }

    // Copy only this Activity's WebView bounds, intersected with the safe client area.
    // PixelCopy reads the app surface directly and never requests a display capture.
    private void capture() {
        if (stopped) return;
        View decor = window.getDecorView();
        if (!web.isShown() || decor.getRootWindowInsets() == null) { finish(false, "not-visible"); return; }
        Insets safe = MainActivity.safeInsets(decor.getRootWindowInsets());
        int[] location = new int[2];
        web.getLocationInWindow(location);
        Rect area = new Rect(location[0], location[1], location[0] + web.getWidth(), location[1] + web.getHeight());
        if (!area.intersect(safe.left, safe.top, decor.getWidth() - safe.right, decor.getHeight() - safe.bottom)) {
            finish(false, "empty-client"); return;
        }
        Bitmap image = Bitmap.createBitmap(area.width(), area.height(), Bitmap.Config.ARGB_8888);
        try {
            PixelCopy.request(window, area, image, result -> {
                if (stopped || result != PixelCopy.SUCCESS) {
                    image.recycle();
                    finish(false, "pixel-copy-" + result);
                    return;
                }
                new Thread(() -> save(image), "lab-png").start();
            }, main);
        } catch (IllegalArgumentException failed) {
            image.recycle();
            finish(false, "pixel-copy");
        }
    }

    private void save(Bitmap image) {
        FileOutputStream output = null;
        try {
            output = screenshot.startWrite();
            if (!image.compress(Bitmap.CompressFormat.PNG, 100, output)) throw new IOException();
            screenshot.finishWrite(output);
            Log.i(TAG, new JSONObject().put("event", "capture").put("file", "cache/preview.png")
                    .put("width", image.getWidth()).put("height", image.getHeight()).toString());
            main.post(() -> { captured = true; sample(); });
        } catch (IOException | JSONException ex) {
            screenshot.failWrite(output);
            error("captureError", "Cannot save private preview");
        } finally { image.recycle(); }
    }

    // The shared stage clears alpha to zero. Sample five scanlines of the WebGL drawing
    // buffer immediately after drawing, before the browser composites its CSS background.
    private static final String SAMPLE = """
        (() => {
          try {
            if (!window.bemNativeStatus) return {ready:false,state:document.readyState}
            const s = window.bemNativeStatus()
            s.canSwitch = s.clips > 1 && !!document.getElementById('next')
            s.theme = document.documentElement.dataset.theme
            s.width = innerWidth
            s.height = innerHeight
            const error = document.querySelector('#status[data-error]')
            if (error) s.pageError = error.textContent.slice(0, 250)
            if (typeof stage === 'undefined' || !stage || !stage.scene || s.pending) return s
            if (!s.ready) return s
            const gl = stage.gl
            s.glError = gl.getError()
            stage.render()
            if (s.clips) Object.assign(s, window.bemNativeStatus())
            if (s.clips && typeof motion !== 'undefined') {
              s.duration = motion.duration
              s.singlePose = motion.duration <= 1 / 60
              s.tracks = motion.data?.tracks
              s.unbound = motion.data?.unbound
            }
            s.partial = !!stage.scene.partial
            s.textures = stage.textureUnits?.size ?? 0
            s.sourceTextures = stage.scene.textures.length
            s.components = stage.scene.bem?.components?.length ?? 0
            s.bones = stage.scene.skeleton?.length ?? 0
            s.nativeMeshes = stage.scene.meshes.filter(m => m.native).length
            s.astcTextures = stage.scene.textures.filter(t =>
                t.family === 'astc' && t.gpuCompressed && stage.textureUnits.has(t.index)).length
            const w = gl.drawingBufferWidth, h = gl.drawingBufferHeight
            const line = new Uint8Array(w * 4)
            s.pixels = 0
            s.sampled = w * 5
            for (let part = 1; part <= 5; part++) {
              gl.readPixels(0, Math.floor(h * part / 6), w, 1, gl.RGBA, gl.UNSIGNED_BYTE, line)
              for (let i = 3; i < line.length; i += 4) if (line[i] > 8) s.pixels++
            }
            s.glError ||= gl.getError()
            return s
          } catch (e) { return { fault: String(e.stack || e).slice(0, 600) } }
        })()
        """;
}
