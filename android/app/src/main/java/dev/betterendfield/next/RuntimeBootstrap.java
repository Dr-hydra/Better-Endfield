package dev.betterendfield.next;

import android.app.Application;
import android.content.Context;
import android.system.Os;

import java.io.File;
import java.lang.reflect.Method;
import java.util.concurrent.atomic.AtomicBoolean;
import java.util.concurrent.atomic.AtomicInteger;
import java.util.function.BooleanSupplier;
import java.util.function.Consumer;

/** Framework-independent catalog preparation and first-frame native loading. */
final class RuntimeBootstrap {
    static final String MODULE_PACKAGE = "dev.betterendfield.next";
    private static final AtomicBoolean PREPARED = new AtomicBoolean();
    private static final AtomicBoolean LOADING = new AtomicBoolean();
    private static final AtomicInteger ATTEMPTS = new AtomicInteger();
    private static volatile boolean loaded;
    private static volatile String failure = Text.of("等待游戏首帧");

    static boolean loaded() { return loaded; }
    static String failure() { return failure; }

    interface FrameTrigger {
        // Keep a successful frame hook for the Unity-thread control pump;
        // remove it only when loading permanently fails.
        void install(ClassLoader loader, BooleanSupplier callback) throws Throwable;
    }

    static boolean isTarget(String packageName, String processName) {
        return packageName != null && packageName.equals(processName) && !MODULE_PACKAGE.equals(packageName)
                && !"android".equals(packageName);
    }

    static void prepare(Application application, Context context, ClassLoader loader,
            ModuleConfigurations configs, FrameTrigger trigger, Consumer<String> log, Runnable afterLoad) {
        if (configs.none() && !debugResourceProbe() && customModelConfig().isEmpty()) {
            log.accept("no modules selected; native runtime skipped");
            return;
        }
        if (!PREPARED.compareAndSet(false, true)) return;
        Thread worker = new Thread(() -> {
            java.util.List<String> catalogs = new java.util.ArrayList<>();
            if (!configs.voiceRevision().isEmpty()) {
                try {
                    if (VoiceReplacementPackageService.materialize(context, configs.voiceRevision()))
                        catalogs.add(VoiceReplacementPackageService.CATALOG_FILE);
                } catch (Exception error) {
                    AppLog.e("voice", "custom voice catalog preparation failed: " + error);
                }
            }
            if (!configs.voice().isEmpty() && !configs.voice().equals("__custom_voice_replacements__")) {
                try {
                    VoiceCatalogMaterializer.Result result = VoiceCatalogMaterializer.prepare(context,
                            moduleContext(context), configs.voice());
                    catalogs.addAll(result.ready());
                    AppLog.i("voice", "catalog prepared: " + result.summary());
                    for (String issue : result.failures()) AppLog.w("voice", issue);
                } catch (Exception error) {
                    AppLog.e("voice", "voice catalog preparation failed: " + error);
                }
            }
            String poses = "";
            if (configs.needsActionPoses()) {
                try { poses = ActionPoseAssets.materialize(context, moduleContext(context), log); }
                catch (Exception error) { AppLog.e("actions", "action pose preparation failed: " + error); }
            }
            String actionPoseRoot = poses;
            String preparedCatalogs = String.join(";", catalogs);
            try {
                AtomicBoolean started = new AtomicBoolean();
                trigger.install(loader, () -> {
                    boolean complete = load(application, context, configs, actionPoseRoot, preparedCatalogs, log);
                    if (loaded && started.compareAndSet(false, true)) afterLoad.run();
                    return complete;
                });
                log.accept("waiting for first successful Unity frame");
            } catch (Throwable error) {
                failure = Text.of("Unity 首帧入口不可用");
                AppLog.e("host", "Unity frame trigger unavailable: " + error);
            }
        }, "BetterEndfieldNext-Catalog");
        worker.setDaemon(true);
        worker.start();
    }

    private static Context moduleContext(Context context) throws android.content.pm.PackageManager.NameNotFoundException {
        return context.createPackageContext(MODULE_PACKAGE, Context.CONTEXT_IGNORE_SECURITY | Context.CONTEXT_INCLUDE_CODE);
    }

    private static boolean load(Application application, Context context,
            ModuleConfigurations configs, String actionPoseRoot, String catalogs, Consumer<String> log) {
        if (loaded || ATTEMPTS.get() >= 3) return true;
        if (!LOADING.compareAndSet(false, true)) return false;
        try {
            // Recheck after acquiring the guard: another frame may have completed.
            if (loaded || ATTEMPTS.get() >= 3) return true;
            ATTEMPTS.incrementAndGet();
            Context module = moduleContext(context);
            File library = new File(module.getApplicationInfo().nativeLibraryDir,
                    "libbetterendfieldnext_android.so");
            if (!library.isFile()) throw new IllegalStateException("missing library: " + library);
            Os.setenv("BETTER_ENDFIELD_NEXT_VOICE_RULES", catalogs.isEmpty() ? "" : configs.voice(), true);
            Os.setenv("BETTER_ENDFIELD_NEXT_VOICE_CATALOGS", catalogs, true);
            Os.setenv("BETTER_ENDFIELD_NEXT_MODEL_CONFIG", configs.model(), true);
            Os.setenv("BETTER_ENDFIELD_NEXT_UI_CONFIG", configs.ui(), true);
            Os.setenv("BETTER_ENDFIELD_NEXT_CAMERA_CONFIG", configs.camera(), true);
            Os.setenv("BETTER_ENDFIELD_NEXT_MMD_ROOT", new File(context.getFilesDir(), "betterendfieldnext/mmd").getAbsolutePath(), true);
            Os.setenv("BETTER_ENDFIELD_NEXT_ACTIONS_CONFIG", configs.actions(), true);
            Os.setenv("BETTER_ENDFIELD_NEXT_MEDIA_SCREEN_CONFIG", MediaScreenFiles.configuration, true);
            Os.setenv("BETTER_ENDFIELD_NEXT_APPEARANCE_CONFIG", configs.appearance(), true);
            Os.setenv("BETTER_ENDFIELD_NEXT_DISPLAY_CONFIG", configs.display(), true);
            Os.setenv("BETTER_ENDFIELD_NEXT_ACTIONS_ASSET_ROOT", actionPoseRoot, true);
            Os.setenv("BETTER_ENDFIELD_NEXT_CUSTOM_MODEL_PROBE", debugResourceProbe() ? "1" : "0", true);
            Os.setenv("BETTER_ENDFIELD_NEXT_CUSTOM_MODEL_CONFIG", customModelConfig(), true);
            Os.setenv("BETTER_ENDFIELD_NEXT_VOICE_CATALOG_ROOT",
                    new File(context.getFilesDir(), "betterendfieldnext/catalog").getAbsolutePath(), true);
            Os.setenv("BETTER_ENDFIELD_NEXT_LOGGING", AppLog.settings().encode(), true);
            Os.setenv("BETTER_ENDFIELD_NEXT_DIAGNOSTICS_PATH",
                    new File(context.getCacheDir(), "betterendfieldnext-diagnostics.log").getAbsolutePath(), true);
            Os.setenv("BETTER_ENDFIELD_NEXT_RUNTIME_LOCK",
                    new File(context.getCacheDir(), "betterendfieldnext-runtime.lock").getAbsolutePath(), true);
            Thread current = Thread.currentThread();
            ClassLoader previous = current.getContextClassLoader();
            try {
                // JNI_OnLoad uses this *explicit* loader to RegisterNatives on
                // the bridge class, while the library stays in the game namespace.
                current.setContextClassLoader(NativeCommandBridge.class.getClassLoader());
                loadIntoTargetNamespace(library.getAbsolutePath(), context.getClassLoader(), application.getClass());
            } finally {
                current.setContextClassLoader(previous);
            }
            if (NativeCommandBridge.protocolVersion() != 1) throw new LinkageError("bridge protocol mismatch");
            loaded = true;
            NativeCommandBridge.updateLogging(AppLog.settings().encode());
            failure = "";
            log.accept("native runtime loaded; " + configs.summary());
        } catch (Throwable error) {
            failure = Text.of("运行时载入失败：") + error.getClass().getSimpleName();
            log.accept("native runtime load attempt " + ATTEMPTS.get() + "/3 failed: " + error);
        } finally {
            LOADING.set(false);
        }
        return loaded || ATTEMPTS.get() >= 3;
    }

    // This entry runs in the framework-authorized injected process. Unity's
    // linker namespace is required for named engine exports; a denied/missing
    // nativeLoad is caught by load(), reported, and leaves the runtime disabled.
    @android.annotation.SuppressLint("BlockedPrivateApi")
    private static void loadIntoTargetNamespace(String path, ClassLoader loader,
            Class<?> caller) throws ReflectiveOperationException {
        Method method;
        Object[] args;
        try {
            method = Runtime.class.getDeclaredMethod("nativeLoad", String.class, ClassLoader.class, Class.class);
            args = new Object[]{path, loader, caller};
        } catch (NoSuchMethodException unavailable) {
            method = Runtime.class.getDeclaredMethod("nativeLoad", String.class, ClassLoader.class);
            args = new Object[]{path, loader};
        }
        method.setAccessible(true);
        Object error = method.invoke(null, args);
        if (error != null) throw new UnsatisfiedLinkError(error.toString());
    }

    private static boolean debugResourceProbe() {
        if (!BuildConfig.DEBUG) return false;
        try {
            Method get = Class.forName("android.os.SystemProperties")
                    .getDeclaredMethod("get", String.class, String.class);
            return "1".equals(get.invoke(null, "debug.betterendfieldnext.resource_probe", "0"));
        } catch (ReflectiveOperationException unavailable) { return false; }
    }

    static String debugCustomModelConfig() {
        if (!BuildConfig.DEBUG) return "";
        try {
            Method get = Class.forName("android.os.SystemProperties")
                    .getDeclaredMethod("get", String.class, String.class);
            String value = (String) get.invoke(null, "debug.betterendfieldnext.custom_model_config", "");
            AppLog.i("BetterEndfieldNext.Debug", "custom model config present=" + (value != null && !value.isEmpty()));
            return value == null ? "" : value;
        } catch (ReflectiveOperationException unavailable) { return ""; }
    }

    static String customModelConfig() {
        String debug=debugCustomModelConfig();
        return debug.isEmpty()?BemInstalledResources.configuration:debug;
    }
}
