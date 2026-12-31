package dev.betterendfield.next;

import android.app.Activity;
import android.content.Context;
import android.content.ContentProviderClient;
import android.content.Intent;
import android.content.SharedPreferences;
import android.net.Uri;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.os.SystemClock;
import java.util.HashMap;
import java.util.Map;
import java.util.concurrent.Executors;
import java.util.function.Consumer;
import java.util.function.Supplier;

/** Binder and disk operations never run on the game UI/render thread. */
final class OverlaySettingsClient {
    private static volatile Supplier<SharedPreferences> frameworkPreferences;
    // Only the single settings worker accesses these objects.
    private static final Map<String, String> lastOutcome = new HashMap<>();
    private static final OverlayReconnectPolicy reconnect = new OverlayReconnectPolicy();
    /** Installed exclusively by the scoped libxposed entry; never open preferences with the game Context. */
    static void initialize(SharedPreferences initial, Supplier<SharedPreferences> preferences) {
        frameworkPreferences = preferences;
        AppLanguage.read(initial);
    }

    static boolean publishCommandStatus(Context app, String status) {
        Bundle request = new Bundle();
        authorize(request);
        request.putString("status", status);
        Bundle reply = app.getContentResolver().call(Uri.parse("content://" + OverlaySettingsProvider.AUTHORITY),
                "command_status", null, request);
        return reply != null && reply.getBoolean("ok");
    }
    static GameResourceStore.VersionedInput openCustomVoiceCatalog(Context app, String revision) throws java.io.IOException {
        Bundle reply = readResource(app, "read_custom_voice_catalog", null);
        android.os.ParcelFileDescriptor file = reply.getParcelable("file");
        if (file == null) return null;
        if (!revision.equals(reply.getString("revision")) || file.getStatSize() != reply.getLong("length", -1)) {
            file.close();
            throw new java.io.IOException("Custom voice catalog changed");
        }
        return new GameResourceStore.VersionedInput(
                new android.os.ParcelFileDescriptor.AutoCloseInputStream(file), revision, reply.getLong("length"));
    }

    static java.io.InputStream openCore(Context app,String path) throws java.io.IOException {
        Bundle reply = readResource(app, "read_resource", path);
        android.os.ParcelFileDescriptor file = reply.getParcelable("file");
        if (file == null) throw new java.io.IOException("Missing resource descriptor");
        if (file.getStatSize() != reply.getLong("length", -1)) {
            file.close();
            throw new java.io.IOException("Resource changed");
        }
        return new GameResourceStore.VersionedInput(
                new android.os.ParcelFileDescriptor.AutoCloseInputStream(file),
                reply.getString("version", ""), reply.getLong("length"));
    }

    private static Bundle readResource(Context app, String method, String path) throws java.io.IOException {
        Bundle request=new Bundle();
        Supplier<SharedPreferences> source=frameworkPreferences;
        if(source==null)throw new java.io.IOException("Resource bridge is not initialized");
        if (path != null) request.putString("path",path);
        try {
            authorize(request);
            Bundle reply=app.getContentResolver().call(Uri.parse("content://"+OverlaySettingsProvider.AUTHORITY),method,null,request);
            if(reply==null || !reply.getBoolean("success"))throw new java.io.IOException(reply==null?"Resource bridge unavailable":reply.getString("error"));
            return reply;
        }catch(RuntimeException error){throw new java.io.IOException("Resource bridge failed",error);}
    }
    private static final java.util.concurrent.ExecutorService WORKER = Executors.newSingleThreadExecutor(r -> {
        Thread thread = new Thread(r, "BetterEndfieldNext-OverlaySettings"); thread.setDaemon(true); return thread;
    });
    private record Exchange(Bundle reply, String authorizationState) {}

    static void call(Context context, String method, String revision, String patch, Consumer<Bundle> callback) {
        Context app = context.getApplicationContext();
        Activity activity = context instanceof Activity ? (Activity) context : null;
        WORKER.execute(() -> {
            Exchange exchange = invoke(app, method, revision, patch);
            recordOutcome(app, method, exchange);
            if (!exchange.reply().getBoolean("ok") && frameworkPreferences != null
                    && !RuntimeBootstrap.MODULE_PACKAGE.equals(app.getPackageName())
                    && reconnect.begin(method, exchange.reply().getString("error_code"),
                            foreground(activity), SystemClock.elapsedRealtime()) && bootstrap(app, activity)) {
                for (int retry = 0; retry < OverlayReconnectPolicy.READ_RETRIES && usable(activity); ++retry) {
                    try { Thread.sleep(OverlayReconnectPolicy.RETRY_DELAY_MS); }
                    catch (InterruptedException stopped) { Thread.currentThread().interrupt(); break; }
                    exchange = invoke(app, method, null, null);
                    recordOutcome(app, method, exchange);
                    if (exchange.reply().getBoolean("ok")) break;
                }
            }
            Bundle result = exchange.reply();
            new Handler(Looper.getMainLooper()).post(() -> callback.accept(result));
        });
    }

    // An unstable reference keeps the manager important while the panel is visible.
    // Unlike a stable provider dependency it does not take the game down on owner death.
    static void openPanel(Context context, java.util.function.BiConsumer<ContentProviderClient, android.os.IBinder> ready) {
        Context app = context.getApplicationContext();
        WORKER.execute(() -> {
            ContentProviderClient client = null;
            android.os.IBinder panel = null;
            try {
                Bundle request = new Bundle();
                authorize(request);
                client = app.getContentResolver().acquireUnstableContentProviderClient(OverlaySettingsProvider.AUTHORITY);
                Bundle reply = client == null ? null : client.call("model_panel", null, request);
                if (reply != null) panel = reply.getBinder("panel");
            } catch (RuntimeException | android.os.RemoteException unavailable) {
                OverlaySettingsDiagnostics.record(app, "panel=unavailable type=" + unavailable.getClass().getSimpleName());
            }
            ContentProviderClient connection = client;
            android.os.IBinder endpoint = panel;
            new Handler(Looper.getMainLooper()).post(() -> ready.accept(connection, endpoint));
        });
    }

    // The native driver registry is locked by the render thread during model changes.
    static void readDrivers(Bundle request, java.util.function.BooleanSupplier active, Consumer<String> callback) {
        WORKER.execute(() -> {
            if (!active.getAsBoolean()) return;
            String data = null;
            try {
                if (RuntimeBootstrap.loaded()) {
                    data = NativeCommandBridge.modelDrivers(request.getString("generation"), request.getString("id"),
                            request.getInt("state", -1), request.getInt("speed"));
                }
            } catch (RuntimeException | LinkageError ignored) { }
            String result = data;
            new Handler(Looper.getMainLooper()).post(() -> callback.accept(result));
        });
    }

    private static boolean usable(Activity activity) {
        return activity != null && !activity.isFinishing() && !activity.isDestroyed();
    }
    private static boolean foreground(Activity activity) { return usable(activity) && activity.hasWindowFocus(); }

    private static boolean bootstrap(Context app, Activity activity) {
        if (!foreground(activity)) return false;
        try {
            Intent intent = new Intent().setClassName(RuntimeBootstrap.MODULE_PACKAGE,
                    RuntimeBootstrap.MODULE_PACKAGE + ".FrameworkBootstrapActivity")
                    .addFlags(Intent.FLAG_ACTIVITY_NEW_TASK | Intent.FLAG_ACTIVITY_NO_ANIMATION);
            app.startActivity(intent);
            OverlaySettingsDiagnostics.record(app, "bootstrap=requested");
            return true;
        } catch (RuntimeException unavailable) {
            OverlaySettingsDiagnostics.record(app, "bootstrap=failed type=" + unavailable.getClass().getSimpleName());
            return false;
        }
    }

    private static String authorize(Bundle request) {
        Supplier<SharedPreferences> source = frameworkPreferences;
        if (source == null) return "unavailable";
        String authorization = source.get().getString(OverlayWriteAuthorization.PREFERENCE, "");
        if (!OverlayWritePolicy.validToken(authorization)) return "missing_or_invalid";
        request.putString(OverlayWriteAuthorization.REQUEST, authorization);
        return "valid";
    }

    private static Exchange invoke(Context app, String method, String revision, String patch) {
        String authorizationState = "unavailable";
        Bundle reply;
        try {
            Bundle request = new Bundle();
            authorizationState = authorize(request);
            if (revision != null) request.putString("expected", revision);
            if (patch != null) request.putString("patch", patch);
            reply = app.getContentResolver().call(Uri.parse("content://" + OverlaySettingsProvider.AUTHORITY), method, null, request);
            if (reply == null) throw new IllegalStateException(Text.of("设置桥不可用"));
        } catch (RuntimeException error) {
            reply = new Bundle(); reply.putBoolean("ok", false);
            reply.putString("error", error instanceof SecurityException ? Text.of("设置桥授权检查未通过，请重试") : Text.of("设置桥不可用"));
            reply.putString("error_code", error instanceof SecurityException ? "caller_rejected" : "transport_" + error.getClass().getSimpleName());
        }
        return new Exchange(reply, authorizationState);
    }

    private static void recordOutcome(Context app, String method, Exchange exchange) {
        Bundle reply = exchange.reply();
        String outcome = reply.getBoolean("ok") ? "ok revision_present=" + !reply.getString("revision", "").isEmpty()
                : "failed category=" + reply.getString("error_code", "provider_failed") + " authorization=" + exchange.authorizationState();
        String previous = lastOutcome.put(method, outcome);
        if (outcome.equals(previous)) return;
        String status = "operation=" + method + " result=" + outcome;
        if (reply.getBoolean("ok") && previous != null && previous.startsWith("failed")) status += " recovered_from=" + previous;
        // Never log request bodies, tokens, revisions, preference contents or provider error messages.
        OverlaySettingsDiagnostics.record(app, status);
        if (reply.getBoolean("ok")) AppLog.i("BetterEndfieldNext.Overlay", status);
        else AppLog.e("BetterEndfieldNext.Overlay", status);
    }
}
