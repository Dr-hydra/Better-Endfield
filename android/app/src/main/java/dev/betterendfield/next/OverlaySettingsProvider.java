package dev.betterendfield.next;

import android.content.ContentProvider;
import android.content.ContentValues;
import android.content.Context;
import android.database.Cursor;
import android.net.Uri;
import android.os.Binder;
import android.os.Bundle;
import android.os.Process;
import org.json.JSONArray;
import org.json.JSONObject;

/** Only bounded settings patches cross UIDs; module-owned commits publish through FrameworkSettings. */
public final class OverlaySettingsProvider extends ContentProvider {
    static final String AUTHORITY = "dev.betterendfield.next.overlay.settings";
    private volatile String lastRejectedCaller = "";
    @Override public boolean onCreate() {
        try { OverlayWriteAuthorization.initialize(getContext()); }
        catch (java.io.IOException unavailable) { android.util.Log.e("BetterEndfieldNext.Overlay", "overlay authorization unavailable", unavailable); }
        return true;
    }
    @Override public Bundle call(String method, String arg, Bundle extras) {
        Context app = getContext();
        int caller = Binder.getCallingUid();
        Object authorization = extras == null ? null : extras.get(OverlayWriteAuthorization.REQUEST);
        String supplied = authorization instanceof String ? (String) authorization : null;
        String expected = OverlayWriteAuthorization.ownerToken();
        String[] packages = app == null ? null : app.getPackageManager().getPackagesForUid(caller);
        // Provider IPC grants visibility of its calling UID, including previously unknown channel packages.
        if (app == null || !OverlayWritePolicy.callerAllowed(caller, Process.myUid(),
                packages, supplied, expected)) {
            String failure = "settings bridge caller rejected uid=" + caller
                    + " packages=" + (packages == null ? -1 : packages.length)
                    + " supplied_valid=" + OverlayWritePolicy.validToken(supplied)
                    + " owner_ready=" + OverlayWritePolicy.validToken(expected);
            if (!failure.equals(lastRejectedCaller)) {
                lastRejectedCaller = failure;
                android.util.Log.e("BetterEndfieldNext.Overlay", failure);
                OverlaySettingsDiagnostics.record(app, failure);
            }
            throw new SecurityException("Caller cannot modify module settings");
        }
        lastRejectedCaller = "";
        if (extras != null) { extras = new Bundle(extras); extras.remove(OverlayWriteAuthorization.REQUEST); }
        if (arg != null) throw new IllegalArgumentException("Unexpected argument");
        long identity = Binder.clearCallingIdentity();
        Bundle result = new Bundle();
        try {
            if ("read_panel_style".equals(method)) {
                if (extras != null && !extras.isEmpty()) throw new IllegalArgumentException("Unexpected style fields");
                UiSkin skin = AppTheme.skin(app);
                Context themed = new android.view.ContextThemeWrapper(AppTheme.wrap(app), skin.style);
                int[] ids = { R.color.app_background, R.color.surface, R.color.input_background, R.color.surface_border,
                        R.color.text_primary, R.color.text_secondary, R.color.accent };
                int[] palette = new int[11];
                for (int i = 0; i < ids.length; i++) palette[i] = AppTheme.color(themed, ids[i]);
                palette[7] = AppTheme.signal(themed);
                palette[8] = skin == UiSkin.DEFAULT ? AppTheme.color(themed, R.color.accent_ink) : palette[4];
                palette[9] = AppTheme.color(themed, R.color.slider_track);
                palette[10] = skin == UiSkin.BA ? 6 : skin == UiSkin.DEFAULT ? 9 : 2;
                result.putIntArray("palette", palette);
                result.putBoolean("ok", true);
                return result;
            }
            if ("model_panel".equals(method) && android.os.Build.VERSION.SDK_INT >= 30) {
                if (extras != null && !extras.isEmpty()) throw new IllegalArgumentException("Unexpected panel fields");
                // Only the already authorized caller can acquire a session. No Activity or
                // additional exported component is needed to host the manager's UI.
                result.putBinder("panel", OverlayModelHost.create(app, caller));
                return result;
            }
            if ("read_custom_voice_catalog".equals(method)) {
                if (extras != null && !extras.isEmpty())
                    throw new IllegalArgumentException("Unexpected voice catalog request fields");
                java.io.File file = VoiceReplacementPackageService.catalogFile(app);
                if (file.isFile()) {
                    result.putParcelable("file", android.os.ParcelFileDescriptor.open(
                            file, android.os.ParcelFileDescriptor.MODE_READ_ONLY));
                }
                result.putBoolean("success", true);
                return result;
            }
            if("read_resource".equals(method)) {
                String path=extras==null?null:extras.getString("path");
                if(path==null || path.length()>1024)throw new java.io.IOException("Invalid resource request");
                GameResourceStore.ensureBundledCore(app);
                GameResourceStore.Snapshot snapshot=GameResourceStore.resolveCore(app);
                if(snapshot==null)throw new java.io.IOException("Missing Android core resource pack");
                java.io.File file=snapshot.file(path);
                result.putParcelable("file",android.os.ParcelFileDescriptor.open(file,android.os.ParcelFileDescriptor.MODE_READ_ONLY));
                result.putString("version",snapshot.version());result.putLong("length",file.length());result.putBoolean("success",true);return result;
            }
            boolean editCompatibility = "edit_model_compatibility".equals(method);
            boolean models = "read_models".equals(method) || "edit_models".equals(method) || "disable_models".equals(method) || editCompatibility;
            if (!models && !"read_fov".equals(method) && !"edit_fov".equals(method))
                throw new IllegalArgumentException("Unknown settings operation");
            boolean read = method.startsWith("read_");
            if (!read && (extras == null || !extras.keySet().equals("disable_models".equals(method)
                    ? java.util.Set.of("expected") : java.util.Set.of("expected", "patch"))))
                throw new IllegalArgumentException("Invalid request fields");
            if (read && extras != null && !extras.isEmpty()) throw new IllegalArgumentException("Invalid read request");
            if (models) synchronized (BemInstaller.class) {
                // Normalize once through the installer, then compare under the very same lock as every writer.
                JSONArray current = BemInstaller.index(app);
                String index = current.toString();
                if (index.length() > 200_000) throw new java.io.IOException(Text.of("模型列表超出桥接大小限制"));
                android.content.SharedPreferences settings = FrameworkSettings.open(app);
                boolean compatibility = settings.getBoolean(BemInstaller.COMPATIBILITY_MODE, false);
                if (!read) OverlayWritePolicy.requireRevision(extras.getString("expected"),
                        OverlayWritePolicy.modelState(index, compatibility));
                if (editCompatibility) {
                    if (BemInstaller.busy) throw new java.io.IOException(Text.of("请等待当前操作完成后修改"));
                    compatibility = OverlayWritePolicy.compatibilityMode(extras.getString("patch"));
                    if (!settings.edit().putBoolean(BemInstaller.COMPATIBILITY_MODE, compatibility).commit())
                        throw new java.io.IOException(Text.of("实验选项保存失败"));
                } else if (!read) {
                    JSONArray changes = new JSONArray();
                    boolean disable = "disable_models".equals(method);
                    if (disable) {
                        for (int i = 0; i < current.length(); ++i) changes.put(new JSONObject()
                                .put("generation", current.getJSONObject(i).getString("generation")).put("enabled", false));
                    } else changes.put(OverlayWritePolicy.patch(extras.getString("patch"), false));
                    if (OverlayWritePolicy.apply(current, changes).toString().length() > 200_000)
                        throw new java.io.IOException(Text.of("模型列表超出桥接大小限制"));
                    if (disable) BemInstaller.disableAll(app); else BemInstaller.saveAll(app, changes);
                    index = BemInstaller.index(app).toString();
                }
                result.putString("index", index);
                result.putBoolean("compatibility_mode", compatibility);
                result.putString("revision", OverlayWritePolicy.revision(OverlayWritePolicy.modelState(index, compatibility)));
                result.putBoolean("busy", BemInstaller.busy);
            } else synchronized (ModuleSettings.class) {
                if (!read) {
                    OverlayWritePolicy.requireRevision(extras.getString("expected"), fovState(app));
                    JSONObject patch = OverlayWritePolicy.patch(extras.getString("patch"), true);
                    ModuleSettings.saveGlobalFov(app, patch.has("enabled") ? patch.getBoolean("enabled") : null,
                            patch.has("value") ? patch.getDouble("value") : null);
                }
                result.putBoolean("enabled", ModuleSettings.isGlobalFovEnabled(app));
                result.putString("value", ModuleSettings.getGlobalFieldOfView(app));
                result.putString("revision", OverlayWritePolicy.revision(fovState(app)));
            }
            result.putBoolean("ok", true);
        } catch (Exception error) {
            result.clear(); result.putBoolean("ok", false);
            result.putString("error", error.getMessage() == null ? Text.of("设置未保存") : error.getMessage());
            result.putString("error_code", "provider_" + error.getClass().getSimpleName());
            OverlaySettingsDiagnostics.record(app, "operation=" + diagnosticOperation(method)
                    + " result=failed category=provider_" + error.getClass().getSimpleName());
        } finally {
            Binder.restoreCallingIdentity(identity);
        }
        return result;
    }
    private static String diagnosticOperation(String method) {
        return "read_models".equals(method) || "edit_models".equals(method) || "disable_models".equals(method)
                || "edit_model_compatibility".equals(method)
                || "read_fov".equals(method) || "edit_fov".equals(method) ? method : "unknown";
    }
    private static String fovState(Context app) {
        return ModuleSettings.isGlobalFovEnabled(app) + ":" + ModuleSettings.getGlobalFieldOfView(app);
    }
    @Override public Cursor query(Uri u, String[] p, String s, String[] a, String o) { throw new SecurityException("Unsupported"); }
    @Override public String getType(Uri u) { return null; }
    @Override public Uri insert(Uri u, ContentValues v) { throw new SecurityException("Unsupported"); }
    @Override public int update(Uri u, ContentValues v, String s, String[] a) { throw new SecurityException("Unsupported"); }
    @Override public int delete(Uri u, String s, String[] a) { throw new SecurityException("Unsupported"); }
}
