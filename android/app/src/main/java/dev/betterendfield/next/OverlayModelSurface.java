package dev.betterendfield.next;

import android.annotation.TargetApi;
import android.content.ContentProviderClient;
import android.content.Context;
import android.os.Build;
import android.os.Bundle;
import android.os.Handler;
import android.os.IBinder;
import android.os.Looper;
import android.os.Message;
import android.os.Messenger;
import android.os.RemoteException;
import android.view.SurfaceControlViewHost;
import android.view.SurfaceView;

/** Game-side endpoint. This class deliberately depends only on platform views, never Compose or WebView. */
@TargetApi(30)
final class OverlayModelSurface extends SurfaceView implements AutoCloseable {
    static final int OPEN = 1, RESIZE = 2, CLOSE = 3, READY = 4, FAILED = 5, DRIVERS = 6, SCENE_PROBE = 7;
    private final Handler main = new Handler(Looper.getMainLooper());
    private final Messenger events = new Messenger(new Handler(Looper.getMainLooper(), this::receive));
    private final IBinder.DeathRecipient died = () -> main.post(this::fail);
    private final Runnable timeout = this::fail;
    private final boolean preview;
    private final Runnable fallback;
    private ContentProviderClient connection;
    private Messenger manager;
    private boolean opening;
    private volatile boolean closed;

    OverlayModelSurface(Context context, boolean preview, Runnable fallback) {
        super(context);
        this.preview = preview;
        this.fallback = fallback;
        // Embedded surfaces receive input only above the host surface. The drag bar,
        // navigation and collapse buttons are siblings, outside this rectangle.
        setZOrderOnTop(true);
        setFocusableInTouchMode(true);
    }

    @Override protected void onAttachedToWindow() {
        super.onAttachedToWindow();
        main.postDelayed(timeout, 6500);
        post(this::open);
    }

    @Override protected void onSizeChanged(int w, int h, int oldw, int oldh) {
        super.onSizeChanged(w, h, oldw, oldh);
        if (w <= 0 || h <= 0 || closed) return;
        if (manager == null) post(this::open);
        else send(RESIZE, null);
    }

    @SuppressWarnings("deprecation")
    private void open() {
        if (closed || opening || !isAttachedToWindow() || getWidth() == 0 || getHeight() == 0) return;
        opening = true;
        OverlaySettingsClient.openPanel(getContext(), (client, endpoint) -> {
            if (closed) { if (client != null) client.close(); return; }
            connection = client;
            if (endpoint == null || !isAttachedToWindow()) { fail(); return; }
            try {
                endpoint.linkToDeath(died, 0);
                manager = new Messenger(endpoint);
                Bundle data = new Bundle();
                data.putBoolean("preview", preview);
                data.putBoolean("sceneProbe", !preview && BemInstalledResources.probeLevel > 0);
                data.putInt("display", getDisplay().getDisplayId());
                if (Build.VERSION.SDK_INT >= 35) {
                    data.putParcelable("input", getRootSurfaceControl().getInputTransferToken());
                } else {
                    data.putBinder("token", getHostToken());
                }
                send(OPEN, data);
            } catch (RuntimeException | RemoteException | LinkageError unavailable) { fail(); }
        });
    }

    private void send(int what, Bundle data) {
        Message message = Message.obtain(null, what, getWidth(), getHeight());
        message.replyTo = events;
        if (data != null) message.setData(data);
        try { manager.send(message); }
        catch (RemoteException | RuntimeException error) { main.post(this::fail); }
    }

    @SuppressWarnings("deprecation")
    private boolean receive(Message message) {
        if (message.what == READY) {
            SurfaceControlViewHost.SurfacePackage surface = message.getData().getParcelable("surface");
            if (surface == null) { fail(); return true; }
            if (closed || !isAttachedToWindow()) { surface.release(); return true; }
            try {
                setChildSurfacePackage(surface); // Transfers ownership to the SurfaceView.
                main.removeCallbacks(timeout);
            } catch (RuntimeException | LinkageError error) {
                surface.release();
                fail();
            }
        } else if (message.what == SCENE_PROBE && !closed && !preview && BemInstalledResources.probeLevel > 0) {
            OverlaySettingsPage.requestProbe(getContext());
        } else if (message.what == DRIVERS && !closed && !preview) {
            // Do not retain Android's pooled Message across the worker dispatch.
            int sequence = message.arg1;
            Bundle request = message.getData();
            OverlaySettingsClient.readDrivers(request, () -> !closed, json -> {
                if (closed || manager == null) return;
                Message result = Message.obtain(null, DRIVERS, sequence, 0);
                result.getData().putString("drivers", json);
                try { manager.send(result); }
                catch (RemoteException | RuntimeException error) { fail(); }
            });
        } else if (message.what == FAILED) fail();
        return true;
    }

    private void fail() {
        if (closed) return;
        close();
        fallback.run();
    }

    @Override public void close() {
        if (closed) return;
        closed = true;
        main.removeCallbacks(timeout);
        if (manager != null) {
            send(CLOSE, null);
            try { manager.getBinder().unlinkToDeath(died, 0); }
            catch (java.util.NoSuchElementException ignored) { }
            manager = null;
        }
        if (connection != null) { connection.close(); connection = null; }
    }

    @Override protected void onDetachedFromWindow() {
        close();
        super.onDetachedFromWindow();
    }
}
