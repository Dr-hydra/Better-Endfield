package dev.betterendfield.next;

import android.content.Context;
import android.content.SharedPreferences;
import java.lang.reflect.Proxy;
import java.util.HashMap;
import java.util.Map;

/** Host-only execution of production ModuleSettings/FrameworkSettings with isolated preferences. */
public final class ModuleSettingsFovTest {
    private static final Map<String, Object> values = new HashMap<>();
    private static boolean failNextCommit, throwNextCommit, throwNextEdit, throwOnRestore;
    private static int commits;
    static void rejectNextCommit() { failNextCommit = true; }
    static SharedPreferences preferences() {
        return (SharedPreferences) Proxy.newProxyInstance(ModuleSettingsFovTest.class.getClassLoader(),
                new Class<?>[]{SharedPreferences.class}, (proxy, method, arguments) -> {
                    String name = method.getName();
                    if (name.equals("getAll")) return new HashMap<>(values);
                    if (name.equals("edit")) {
                        if (throwNextEdit) { throwNextEdit = false; throw new IllegalStateException("editor unavailable"); }
                        return editor();
                    }
                    if (name.startsWith("get")) return values.getOrDefault(arguments[0], arguments[1]);
                    if (name.equals("contains")) return values.containsKey(arguments[0]);
                    throw new AssertionError("Unexpected preference call: " + name);
                });
    }
    public static void main(String[] args) throws Exception {
        checkLogging(java.nio.file.Path.of(args[0]));
        SharedPreferences prefs = preferences();
        Context context = new Context(prefs);
        values.put("camera_free_enabled", true);
        values.put("camera_field_of_view", "83.25");
        values.put("camera_movement_speed", "7.125");
        values.put("camera_follow_character", true);
        values.put("unrelated", "keep");
        values.put(BemInstaller.INDEX, "[]");
        ModuleSettings.setGlobalFieldOfView(context, 5);
        ModuleSettings.setGlobalFovEnabled(context, true);
        check("5".equals(values.get("camera_global_fov")), "minimum FOV");
        check(Boolean.TRUE.equals(values.get("camera_global_fov_enabled")), "global switch");
        String config = (String) values.get(ModuleSettings.CAMERA_CONFIGURATION);
        check(config.contains("global_fov=5\n") && config.contains("global_fov_enabled=true\n"), "camera configuration publication");
        check(config.contains("field_of_view=83.25\n") && !config.contains("first_person_"), "independent FOV configuration");
        check("83.25".equals(values.get("camera_field_of_view")) && "7.125".equals(values.get("camera_movement_speed")), "free camera keys rewritten");
        check("keep".equals(values.get("unrelated")) && "[]".equals(values.get(BemInstaller.INDEX)), "unrelated preferences rewritten");
        ModuleSettings.setGlobalFieldOfView(context, 150);
        check("150".equals(values.get("camera_global_fov")), "maximum FOV");
        Map<String, Object> before = new HashMap<>(values);
        failNextCommit = true;
        try { ModuleSettings.saveGlobalFov(context, false, 70.0); throw new AssertionError("Failed commit accepted"); }
        catch (java.io.IOException expected) {}
        check(before.equals(values), "optimistic in-memory commit was not rolled back");
        throwNextCommit = true;
        check(!FrameworkSettings.commit(FrameworkSettings.open(context), Map.of("unrelated", "new"))
                && before.equals(values), "throwing preference write left an optimistic value");
        throwNextEdit = true;
        check(!FrameworkSettings.commit(FrameworkSettings.open(context), Map.of("unrelated", "new"))
                && before.equals(values), "editor creation failure escaped or changed preferences");
        throwOnRestore = failNextCommit = true;
        check(!FrameworkSettings.commit(FrameworkSettings.open(context), Map.of("unrelated", "new"))
                && before.equals(values), "restore failure escaped or reported success");
        values.remove("camera_global_fov"); values.remove("camera_global_fov_enabled"); values.remove(ModuleSettings.CAMERA_CONFIGURATION);
        before = new HashMap<>(values); failNextCommit = true;
        try { ModuleSettings.saveGlobalFov(context, true, 60.0); throw new AssertionError("Failed first commit accepted"); }
        catch (java.io.IOException expected) {}
        check(before.equals(values), "rollback created previously absent keys");
        settings(context);
        rejectedEdits(context, prefs);
        media(prefs);
        publication(prefs);
        System.out.println("PASS atomic module settings, FOV rollback, independent selection, disable and import cancellation");
    }
    private static void publication(SharedPreferences prefs) throws Exception {
        for (String key : new String[]{MmdInstaller.INDEX, MediaScreenFiles.INDEX}) {
            Map<String, String> old = Map.of(key, "old"), next = Map.of(key, "next");
            values.putAll(old);
            FrameworkSettings.commitAndVerify(prefs, next, () -> next);
            check("next".equals(values.get(key)), "confirmed publication was rejected");

            values.putAll(old);
            try {
                FrameworkSettings.commitAndVerify(prefs, next, () -> old);
                throw new AssertionError("stale remote index reported success");
            } catch (FrameworkSettings.UnconfirmedPublication failure) {
                throw new AssertionError("verified rollback should permit new-file cleanup", failure);
            } catch (java.io.IOException expected) {
                check("old".equals(values.get(key)), "rollback lost the previous index");
            }

            for (boolean readable : new boolean[]{true, false}) {
                int[] reads = {0};
                try {
                    FrameworkSettings.commitAndVerify(prefs, next, () -> {
                        if (++reads[0] == 1) throw new IllegalStateException("publication reply lost");
                        return readable ? next : null;
                    });
                    throw new AssertionError("failed rollback accepted");
                } catch (FrameworkSettings.UnconfirmedPublication expected) {
                    check(reads[0] == 2 && "old".equals(values.get(key)),
                            "rollback must be checked before releasing imported files");
                }
            }
            try {
                FrameworkSettings.commitAndVerify(prefs, next, () -> {
                    failNextCommit = true;
                    return null;
                });
                throw new AssertionError("failed local restoration accepted");
            } catch (FrameworkSettings.UnconfirmedPublication expected) {
                check("next".equals(values.get(key)), "staged files still referenced by the local index");
            }
        }
    }

    private static void settings(Context app) throws Exception {
        int count = commits;
        ModuleSettings.setPcUiEnabled(app, true);
        check(commits == ++count && ModuleConfigurations.read(FrameworkSettings.open(app).getAll()).pcMouse(), "PC UI snapshot split");
        Map<String, Object> previous = new HashMap<>(values);
        previous.put(ModuleSettings.VOICE_RULES, false);
        previous.put(ModuleSettings.VOICE_REPLACEMENT_PACKS, "old-pack");
        check(ModuleConfigurations.read(previous).pcMouse() &&
                ModuleConfigurations.read(previous).voiceRevision().equals("legacy"), "legacy key blocked independent settings");
        previous.put(ModuleSettings.VOICE_CATALOG_REVISION, false);
        check(ModuleConfigurations.read(previous).voiceRevision().isEmpty(), "malformed revision revived legacy catalog");
        ModuleSettings.setCameraFollowCharacter(app, false);
        check(commits == ++count && values.get(ModuleSettings.CAMERA_CONFIGURATION).toString().contains("free_camera_follow_character=false"), "follow split");
        ModuleSettings.setMmdEnabled(app, true);
        check(commits == ++count && ModuleConfigurations.read(FrameworkSettings.open(app).getAll()).mmdEnabled(), "MMD split");
        String id = java.util.UUID.randomUUID().toString();
        ModuleSettings.setMmdSettings(app, id, true, false, 5, 1, 0);
        String camera = (String) values.get(ModuleSettings.CAMERA_CONFIGURATION);
        check(commits == ++count && camera.contains("mmd_work=" + id) && camera.contains("vmd_motion_loop=true")
                && camera.contains("mmd_music_enabled=false"), "MMD fields disagreed with configuration");
        check(camera.contains("vmd_scene_cast=false") && camera.contains("vmd_allow_movement=false")
                && camera.contains("vmd_squad_follow=false"), "MMD opt-ins changed existing sessions");
        var oldDance = ModuleSettings.getCameraExtras(app);
        var moving = new ModuleSettings.CameraExtras(true, oldDance.face(), oldDance.terrain(), true, true,
                ModuleSettings.MmdPlacement.MOVING, oldDance.motionScale(), oldDance.clothMode(), oldDance.preset(),
                oldDance.smoothing(), oldDance.motionSpeed(), oldDance.orbitSpeed(), oldDance.duration(),
                oldDance.targetHeight(), oldDance.segmentSeconds(), oldDance.keyframeLoop());
        check(ModuleSettings.setMmdSettings(app, null, true, false, 5, 1, 0, moving) &&
                ModuleSettings.getCameraExtras(app).equals(moving), "MMD participation and movement round trip");
        camera = (String) values.get(ModuleSettings.CAMERA_CONFIGURATION);
        check(commits == ++count && camera.contains("vmd_squad_follow=true") && camera.contains("vmd_scene_cast=true")
                && camera.contains("vmd_per_actor_anchor=false") && camera.contains("vmd_allow_movement=true")
                && camera.contains("mmd_work=" + id), "MMD positioning changed track or diverged from preferences");
        values.put(MmdInstaller.INDEX, "[{}]");
        rejectNextCommit();
        check(!ModuleSettings.removeMmdWork(app, id, "[]") && id.equals(values.get(ModuleSettings.MMD_WORK))
                && "[{}]".equals(values.get(MmdInstaller.INDEX)), "failed removal lost a work");
        count = commits;
        check(ModuleSettings.removeMmdWork(app, id, "[]") && commits == count + 1
                && values.get(ModuleSettings.CAMERA_CONFIGURATION).toString().contains("mmd_work=\n")
                && "[]".equals(values.get(MmdInstaller.INDEX)), "selected work and index removed separately");
        values.put(MmdInstaller.INDEX, "{");
        check(ModuleSettings.setMmdEnabled(app, false) && !ModuleSettings.isMmdEnabled(app), "bad library blocked MMD shutdown");
        ModuleSettings.setDisplaySettings(app, "1920x1080", "60");
        count = commits;
        ModuleSettings.setDisplayEnabled(app, false);
        check(commits == ++count && "".equals(values.get(ModuleSettings.DISPLAY_CONFIGURATION)), "display shutdown split");
        Map<String,Object> before = new HashMap<>(values);
        failNextCommit = true;
        check(!ModuleSettings.setDisplayEnabled(app, true) && values.equals(before),
                "display failure acknowledged or left a new master switch");
        ModuleSettings.setAppearanceSettings(app, true, false, "ink", false, "ink", false);
        check("".equals(values.get(ModuleSettings.APPEARANCE_CONFIGURATION)), "empty appearance loaded");
        ModuleSettings.setAppearanceSettings(app, true, true, "future", false, "default", false);
        check("future".equals(ModuleSettings.getAppearanceWeaponMode(app)) &&
                "".equals(values.get(ModuleSettings.APPEARANCE_CONFIGURATION)), "unknown appearance became ink");
        values.put("model_scale", "12");
        values.put(ModuleSettings.MODEL_CONFIGURATION, "model_replacement_enabled=true\nscale=12\nlogo_theme_enabled=true\n");
        ModuleSettings.migrateConfigurations(app);
        count = commits;
        ModuleSettings.migrateConfigurations(app);
        check(commits == count && values.get(ModuleSettings.MODEL_CONFIGURATION).toString().contains("scale=10.0\n"), "migration not idempotent");
        check(LoginModelValues.savedScale("20") == 10 && LoginModelValues.savedScale("0.05") == 0.05, "legacy scale");
        var old = LoginModelValues.DEFAULT.edit("10", "0", "30", "12", true);
        check(old.scale() == 10 && old.fade() == 12 && !old.invalidLoop(), "long crossfade rejected");
        var next = old.edit("12", "0", "1", "4", true);
        check(next.invalidScale() && next.scale() == 10 && next.end() == 1 && next.fade() == 0.5, "independent scale or loop clamp");
        check(!next.edit("0.05", "bad", "bad", "", false).invalidLoop(), "disabled fade blocked input");
        check(next.edit("NaN", "not a number", "2", "0.25", true).end() == 2, "bad field blocked legal loop edit");
    }
    private static void rejectedEdits(Context app, SharedPreferences prefs) {
        for (java.util.function.BooleanSupplier edit : java.util.List.<java.util.function.BooleanSupplier>of(
                () -> ModuleSettings.setPcUiEnabled(app, false),
                () -> ModuleSettings.setInterfaceSettings(app, true, true),
                () -> ModuleSettings.setOverlayEnabled(app, true),
                () -> ModuleSettings.setOverlayAutoSnap(app, true),
                () -> ModuleSettings.setOverlayTransparency(app, 17),
                () -> ModuleSettings.setGlobalFovEnabled(app, true),
                () -> ModuleSettings.setGlobalFieldOfView(app, 75),
                () -> ModuleSettings.setCameraFollowCharacter(app, true),
                () -> ModuleSettings.setCameraSettings(app, true, true, true, 7.5, 83),
                () -> ModuleSettings.setSustainedDashSettings(app, true, true, true, true, true, true),
                () -> ModuleSettings.setAppearanceSettings(app, true, true, "ink", true, "default", true),
                () -> ModuleSettings.setDisplayOrientation(app, "portrait"),
                () -> ModuleSettings.setDisplayFrameRate(app, "120"),
                () -> ModuleSettings.setDisplayResolution(app, "1280x720"),
                () -> ModuleSettings.setVoiceRule(app, "chr_0001_a", "English"))) {
            Map<String, Object> before = new HashMap<>(values);
            rejectNextCommit();
            check(!edit.getAsBoolean() && before.equals(values), "failed edit looked committed");
        }
        throwNextCommit = true;
        check(!ModuleSettings.setGlobalFieldOfView(app, 90), "global FOV editor accepted a throwing commit");
        check(ModuleSettings.setCameraSettings(app, false, false, false, 7.5, 83)
                && ModuleSettings.setGlobalFieldOfView(app, 90)
                && !ModuleSettings.isGlobalFovEnabled(app)
                && "90".equals(ModuleSettings.getGlobalFieldOfView(app))
                && "".equals(values.get(ModuleSettings.CAMERA_CONFIGURATION)), "preset activated a disabled camera");
        String work = java.util.UUID.randomUUID().toString();
        Map<String, Object> before = new HashMap<>(values);
        rejectNextCommit();
        check(!ModuleSettings.setMmdSettings(app, work, false, true, 2.5, 1, 0) && before.equals(values),
                "failed work selection changed MMD settings");
        check(ModuleSettings.setMmdSettings(app, work, false, true, 2.5, 1, 0)
                && work.equals(ModuleSettings.getMmdWork(app)) && OverlayFeatures.read(prefs).mmdSeekSeconds() == 2.5,
                "same work failed to retry or overlay ignored the configured seek step");
        check(ModuleSettings.setMmdSettings(app, null, true, true, 1.5, 1, 0)
                && work.equals(ModuleSettings.getMmdWork(app)), "unrelated edit cleared unavailable work");
        values.put("mmd_seek_seconds", "bad");
        check(OverlayFeatures.read(prefs).mmdSeekSeconds() == 5, "invalid seek step leaked into overlay");
        String previous = "chr_0001_a:Japanese;future-format;chr_0002_b:future";
        check(ModuleSettings.setVoiceRules(app, previous), "voice fixture");
        rejectNextCommit();
        check(!ModuleSettings.setVoiceRule(app, "chr_0001_a", null) && previous.equals(ModuleSettings.getVoiceRules(app)),
                "failed deletion lost voice rules");
        check(ModuleSettings.setVoiceRule(app, "chr_0001_a", null)
                && "future-format;chr_0002_b:future".equals(ModuleSettings.getVoiceRules(app)),
                "editing a rule damaged unrelated voice entries");
    }
    private static void media(SharedPreferences prefs) throws Exception {
        String video = "@media-" + java.util.UUID.randomUUID() + ".mp4";
        String image = "@media-" + java.util.UUID.randomUUID() + ".jpg";
        var files = new MediaScreenFiles.Selection(image, image, video);
        var draft = new MediaScreenSettings(true, 2, "gain=1\n", "ALT+-", "CTRL+-");
        Map<String, String> patch = draft.changes(files);
        check(FrameworkSettings.commit(prefs, patch), "media commit");
        String active = prefs.getString(ModuleSettings.MEDIA_CONFIGURATION, "");
        String stored = MediaScreenSettings.current(prefs);
        check(active.contains(video) && !active.contains(image) && !active.contains("ALT+-") && stored.contains("ALT+-"), "inactive media leaked");
        check(MediaScreenFiles.Selection.from(MediaScreenSettings.values(stored)).equals(files), "type switch lost choices");
        check(MediaScreenSettings.number("", 0, 1, false, "0.5", 1) == 0.5, "inactive invalid volume");
        check(MediaScreenSettings.target("\n", false, "previous").equals("previous"), "inactive wall blocked desk");
        try { MediaScreenSettings.target("bad\nname", true, "previous"); throw new AssertionError("unsafe target accepted"); }
        catch (IllegalArgumentException expected) {}
        Map<String,Object> before = new HashMap<>(values);
        failNextCommit = true;
        var replacement = new HashMap<>(draft.changes(files.replace(2, "")));
        replacement.put(MediaScreenFiles.INDEX, "[]");
        check(!FrameworkSettings.commit(prefs, replacement) && values.equals(before), "failed import published a partial selection");
        MediaScreenSettings.disable(prefs);
        check(prefs.getString(ModuleSettings.MEDIA_CONFIGURATION, "missing").isEmpty()
                && MediaScreenSettings.current(prefs).contains("enabled=false") && MediaScreenSettings.current(prefs).contains(video),
                "disable did not preserve selection");
        try {
            FrameworkSettings.awaitConnection(() -> { throw new java.io.IOException("cancelled"); }, () -> true);
            throw new AssertionError("cancel ignored when service connected");
        } catch (java.io.IOException expected) {check(expected.getMessage().equals("cancelled"), "wrong cancellation");}
        FrameworkSettings.awaitConnection(() -> {}, () -> true);

    }
    private static void checkLogging(java.nio.file.Path scratch) throws Exception {
        LogSettings defaults = LogSettings.parse("");
        check(defaults.level == LogSettings.INFO && !defaults.enabled("ui",LogSettings.DEBUG),"default verbosity");
        LogSettings custom = defaults.change(null, LogSettings.OFF).change("voice", LogSettings.DEBUG);
        LogSettings loaded = LogSettings.parse(custom.encode());
        check(loaded.enabled("voice",LogSettings.DEBUG) && !loaded.enabled("ui",LogSettings.ERROR)
                && !loaded.enabled("voice",LogSettings.TRACE), "global and module thresholds");
        check(!loaded.change("voice",-1).enabled("voice", LogSettings.ERROR), "restore inheritance");
        var dir = java.nio.file.Files.createTempDirectory(scratch, "log-test");
        var file = dir.resolve(AppLog.NAME);
        var keep = java.nio.file.Files.writeString(dir.resolve("keep.log"),"keep");
        AppLog.start(dir.toFile(),false,custom.encode(), () -> 17, (severity,line) -> {});
        AppLog.e("ui","must be filtered");
        check(!java.nio.file.Files.exists(file), "disabled level created a file");
        AppLog.d("voice","uid=41530 token=sensitive /home/Player/files");
        AppLog.e("voice","Authorization: Bearer hidden");
        String text = java.nio.file.Files.readString(file);
        check(text.contains("[DEBUG] [voice] [tid=17]") && text.contains("[ERROR]") &&
                !text.contains("41530") && !text.contains("sensitive") && !text.contains("hidden")
                && !text.contains("Player"), "redacted immediate flush");
        check(AppLog.configure(custom.cleared().encode()) && !java.nio.file.Files.exists(file)
                && java.nio.file.Files.exists(keep), "clear only app logs");
        AppLog.configure(defaults.encode());
        check(AppUpdateChecker.compareVersions("v4.4.6","4.4.7-pre.1") < 0 &&
                AppUpdateChecker.compareVersions("v4.4.7","4.4.7-pre.1") > 0 &&
                AppUpdateChecker.compareVersions("4.4.7-pre.1","4.4.7") < 0, "stable/preview ordering");
    }

    private static SharedPreferences.Editor editor() {
        Map<String, Object> pending = new HashMap<>();
        return (SharedPreferences.Editor) Proxy.newProxyInstance(ModuleSettingsFovTest.class.getClassLoader(),
                new Class<?>[]{SharedPreferences.Editor.class}, (proxy, method, arguments) -> {
                    String name = method.getName();
                    if (name.startsWith("put")) { pending.put((String) arguments[0], arguments[1]); return proxy; }
                    if (name.equals("remove")) { pending.put((String) arguments[0], null); return proxy; }
                    if (name.equals("commit")) {
                        commits++;
                        pending.forEach((key, value) -> { if (value == null) values.remove(key); else values.put(key, value); });
                        if (throwNextCommit) { throwNextCommit = false; throw new IllegalStateException("test failure"); }
                        if (throwOnRestore) { throwOnRestore = false; throwNextCommit = true; }
                        boolean success = !failNextCommit; failNextCommit = false; return success;
                    }
                    throw new AssertionError("Unexpected editor call: " + name);
                });
    }
    private static void check(boolean value, String message) { if (!value) throw new AssertionError(message); }
}
