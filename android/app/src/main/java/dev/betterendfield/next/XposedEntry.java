package dev.betterendfield.next;

import android.app.Application;
import android.content.Context;
import android.content.SharedPreferences;

import java.lang.reflect.Method;
import java.util.concurrent.CopyOnWriteArrayList;
import java.util.concurrent.atomic.AtomicBoolean;
import android.os.ParcelFileDescriptor;

import io.github.libxposed.api.XposedModule;

/** The module's only framework entry point: libxposed API 102. */
public final class XposedEntry extends XposedModule {
    private String processName;
    private final AtomicBoolean attached = new AtomicBoolean();

    @Override public void onModuleLoaded(ModuleLoadedParam param) {
        processName = param.getProcessName();
    }

    @Override public void onPackageReady(PackageReadyParam param) {
        if (!RuntimeBootstrap.isTarget(param.getPackageName(), processName)
                || !attached.compareAndSet(false, true)) return;
        try {
            SharedPreferences settings = getRemotePreferences("module_settings");
            var snapshot = new java.util.HashMap<String, Object>(settings.getAll());
            AppLog.configure(settings.getString(LogSettings.KEY, ""));
            if (!Integer.valueOf(1).equals(snapshot.getOrDefault("schemaVersion", 1))) {
                AppLog.e("host", "unsupported settings schema; native runtime disabled");
                return;
            }
            OverlaySettingsClient.initialize(settings, ()->getRemotePreferences("module_settings"));
            ModuleConfigurations configs = ModuleConfigurations.read(snapshot);
            hook(Application.class.getDeclaredMethod("attach", Context.class)).intercept(chain -> {
                // The application may start Unity from attachBaseContext. Apply the
                // title selection before delegating, not in the first-frame worker.
                Context context = (Context) chain.getArg(0);
                try {
                    TitleScreenPreference.apply(context, ModuleSettings.activeTitleGender(snapshot));
                } catch (RuntimeException error) {
                    AppLog.e("host", "Could not apply title screen preference: " + error);
                }
                Object result = chain.proceed();
                AndroidLogging.start(context, settings, true);
                try {
                    try {
                        GameOverlay.install((Application) chain.getThisObject(), param.getClassLoader(),
                            () -> {
                                // The service-backed preferences proxy can be
                                // stale after the settings Activity commits a
                                // new snapshot. Re-acquire it when an Activity
                                // resumes or the visible deck polls, so appearance
                                // changes also reach the already running game.
                                try {
                                    SharedPreferences current = getRemotePreferences("module_settings");
                                    AndroidLogging.observe(current);
                                    return current;
                                } catch (RuntimeException unavailable) {
                                    return settings;
                                }
                            });
                    } catch (RuntimeException | LinkageError unavailable) {
                        AppLog.e("host", "Overlay unavailable: " + unavailable);
                    }
                    Application application=(Application) chain.getThisObject();
                    if (configs.pcMouse()) installPcMouseCapture(application);
                    new Thread(() -> {
                        BemInstalledResources.Source modelSource =
                                name -> new ParcelFileDescriptor.AutoCloseInputStream(openRemoteFile(name));
                        Runnable startHotSwitch = null;
                        try {
                            String initialIndex = (String) snapshot.getOrDefault(BemInstaller.INDEX, "[]");
                            boolean skipValidation = Boolean.TRUE.equals(snapshot.get(BemInstaller.SKIP_VALIDATION));
                            boolean hotSwitch = Boolean.TRUE.equals(snapshot.get(BemInstaller.HOT_SWITCH));
                            boolean cloneSupport = Boolean.TRUE.equals(snapshot.get(BemInstaller.CLONE_SUPPORT));
                            boolean releaseRetiredResources = Boolean.TRUE.equals(snapshot.get(BemInstaller.RELEASE_RETIRED_RESOURCES));
                            boolean fastLoading = Boolean.TRUE.equals(snapshot.get(BemInstaller.FAST_LOADING));
                            boolean forceApply = Boolean.TRUE.equals(snapshot.get(BemInstaller.FORCE_APPLY));
                            var prepared = BemInstalledResources.prepareSelection(context,
                                    initialIndex, modelSource, message -> AppLog.i("custom_model", message), skipValidation, hotSwitch, fastLoading,
                                    true, cloneSupport, releaseRetiredResources, forceApply, null);
                            BemInstalledResources.configuration = prepared.configuration();
                            startHotSwitch = () -> BemHotSwitchUpdater.start(context,
                                    () -> getRemotePreferences("module_settings"), modelSource, initialIndex, prepared,
                                    skipValidation, hotSwitch, fastLoading, cloneSupport, releaseRetiredResources, forceApply, message -> AppLog.i("custom_model", message));
                        } catch (Exception error) { AppLog.e("custom_model", "Installed BEM preparation failed: " + error); }
                        if (!configs.mediaScreen().isEmpty()) try {
                            MediaScreenFiles.prepare(context, configs.mediaScreen(),
                                    (String) snapshot.getOrDefault(MediaScreenFiles.INDEX, "[]"), modelSource, message -> AppLog.i("media_screen", message));
                        } catch (RuntimeException error) { AppLog.e("media_screen", "Media preparation failed: " + error); }
                        if (configs.mmdEnabled()) try {
                            MmdInstalledResources.prepare(context, (String) snapshot.getOrDefault(MmdInstaller.INDEX, "[]"),
                                    name -> new ParcelFileDescriptor.AutoCloseInputStream(openRemoteFile(name)), message -> AppLog.i("camera", message));
                        } catch (Exception error) { AppLog.e("camera", "MMD preparation failed: " + error); }
                        RuntimeBootstrap.prepare(application,context,param.getClassLoader(),configs,this::installFrames,
                                this::report, () -> {
                                    if (!configs.camera().isEmpty()) GlobalFovUpdater.start(()->getRemotePreferences("module_settings"));
                                    startRemoteCommandPoller(application);
                                });
                        if (startHotSwitch != null) startHotSwitch.run();
                    },"BetterEndfieldNext-InstalledModels").start();
                } catch (Throwable error) { AppLog.e("host", "bootstrap failed: " + error); }
                return result;
            });
            report("attached to " + param.getPackageName());
        } catch (Throwable error) { AppLog.e("host", "entry failed: " + error); }
    }

    private void installFrames(ClassLoader loader, java.util.function.BooleanSupplier callback) throws Throwable {
        Class<?> unity = null;
        for (int attempt = 0; attempt < 120; ++attempt) {
            try { unity = Class.forName("com.unity3d.player.UnityPlayer", false, loader); break; }
            catch (ClassNotFoundException missing) { Thread.sleep(100); }
        }
        if (unity == null) throw new ClassNotFoundException("UnityPlayer did not become available");
        CopyOnWriteArrayList<HookHandle> hooks = new CopyOnWriteArrayList<>();
        AtomicBoolean complete = new AtomicBoolean();
        try {
            for (Method method : unity.getDeclaredMethods()) {
                if (!method.getName().equals("nativeRender") || method.getReturnType() != boolean.class) continue;
                HookHandle handle = hook(method).intercept(chain -> {
                    Object result = chain.proceed();
                    if (Boolean.TRUE.equals(result)) {
                        if (!complete.get() && callback.getAsBoolean()) complete.set(true);
                        if (RuntimeBootstrap.loaded()) {
                            // Already on Unity's nativeRender thread. Never use a
                            // background watchdog to invoke Unity APIs for unpause.
                            NativeCommandBridge.frame();
                        } else if (complete.get()) {
                            hooks.forEach(HookHandle::unhook);
                        }
                    }
                    return result;
                });
                hooks.add(handle);
                if (complete.get() && !RuntimeBootstrap.loaded()) handle.unhook();
            }
            if (hooks.isEmpty()) throw new NoSuchMethodException("UnityPlayer.nativeRender");
        } catch (Throwable error) {
            hooks.forEach(HookHandle::unhook);
            throw error;
        }
    }

    private void installPcMouseCapture(Application application) {
        CopyOnWriteArrayList<HookHandle> hooks = new CopyOnWriteArrayList<>();
        try {
            for (Class<?> type : new Class<?>[]{android.view.View.class, android.view.ViewGroup.class}) {
                hooks.add(hook(type.getDeclaredMethod("dispatchCapturedPointerEvent", android.view.MotionEvent.class))
                        .intercept(chain -> {
                            if (PcUiMouseBridge.capturedEvent((android.view.View) chain.getThisObject(),
                                    (android.view.MotionEvent) chain.getArg(0))) return true;
                            return chain.proceed();
                        }));
            }
            hooks.add(hook(android.view.View.class.getDeclaredMethod("dispatchPointerCaptureChanged", boolean.class))
                    .intercept(chain -> {
                        Object result = chain.proceed();
                        PcUiMouseBridge.captureChanged((android.view.View) chain.getThisObject(), (boolean) chain.getArg(0));
                        return result;
                    }));
            hooks.add(hook(android.view.View.class.getDeclaredMethod("dispatchWindowFocusChanged", boolean.class))
                    .intercept(chain -> {
                        Object result = chain.proceed();
                        PcUiMouseBridge.windowFocusChanged((android.view.View) chain.getThisObject(), (boolean) chain.getArg(0));
                        return result;
                    }));
            // These dispatch points still carry coordinates local to the Unity
            // root. A child SurfaceView can change event offsets later, so do
            // not infer root coordinates from UnityPlayer.injectEvent instead.
            hooks.add(hook(android.view.ViewGroup.class.getDeclaredMethod("dispatchTouchEvent", android.view.MotionEvent.class))
                    .intercept(chain -> {
                        PcUiMouseBridge.ordinaryEvent((android.view.View) chain.getThisObject(), (android.view.InputEvent) chain.getArg(0));
                        return chain.proceed();
                    }));
            hooks.add(hook(android.view.View.class.getDeclaredMethod("dispatchGenericMotionEvent", android.view.MotionEvent.class))
                    .intercept(chain -> {
                        PcUiMouseBridge.ordinaryEvent((android.view.View) chain.getThisObject(), (android.view.InputEvent) chain.getArg(0));
                        return chain.proceed();
                    }));
            PcUiMouseBridge.install(application, message -> AppLog.d("ui", message));
        } catch (Throwable error) {
            hooks.forEach(HookHandle::unhook);
            AppLog.e("host", "PC mouse capture bridge unavailable: " + error);
        }
    }

    private void report(String message) { AppLog.i("host", message); }

    // The external command protocol is opt-in via a pre-existing subscription
    // file. The in-game panel uses the direct bridge and needs no file poller.
    private void startRemoteCommandPoller(Context context) {
        Thread worker = new Thread(() -> {
            String last = "", lastStatus = "";
            while (attached.get()) {
                try {
                    if (!java.util.Arrays.asList(listRemoteFiles()).contains("command.next")) return;
                    try (var input = new ParcelFileDescriptor.AutoCloseInputStream(openRemoteFile("command.next"))) {
                        byte[] raw = new byte[4097];
                        int size = 0, count;
                        while (size < raw.length && (count = input.read(raw, size, raw.length - size)) != -1) size += count;
                        if (size > 0 && size < raw.length) {
                            String value = new String(raw, 0, size, java.nio.charset.StandardCharsets.UTF_8);
                            if (!value.equals(last) && NativeCommandBridge.submit(value)) last = value;
                        }
                    }
                    String status = NativeCommandBridge.status();
                    if (status != null && !status.equals(lastStatus) && OverlaySettingsClient.publishCommandStatus(context, status))
                        lastStatus = status;
                } catch (java.io.FileNotFoundException missing) {
                    return;
                } catch (RuntimeException | java.io.IOException | LinkageError unavailable) {
                    try { Thread.sleep(2000); } catch (InterruptedException stopped) { return; }
                    continue;
                }
                try { Thread.sleep(250); } catch (InterruptedException stopped) { return; }
            }
        }, "BetterEndfieldNext-Commands");
        worker.setDaemon(true); worker.start();
    }
}
