package dev.betterendfield.next;

import android.app.Activity;
import android.content.Intent;
import android.net.Uri;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.os.SystemClock;
import android.view.View;
import android.widget.Toast;

import org.json.JSONArray;
import org.json.JSONObject;

import java.util.ArrayList;
import java.util.HashMap;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Locale;
import java.util.Map;

import dev.betterendfield.next.ui.BemAction;
import dev.betterendfield.next.ui.BemActionItem;
import dev.betterendfield.next.ui.BemActions;
import dev.betterendfield.next.ui.BemCaption;
import dev.betterendfield.next.ui.BemChoice;
import dev.betterendfield.next.ui.BemRow;
import dev.betterendfield.next.ui.BemSettingsState;
import dev.betterendfield.next.ui.BemSlider;
import dev.betterendfield.next.ui.BemText;
import dev.betterendfield.next.ui.BemToggle;

/** Reusable BEM management content for the main tab and external file entry. */
final class BemInstallPage {
    private static final int PICK = 101;
    private static final String STATE_PENDING_URI = "bem.pending_uri";
    private static final String STATE_INCOMING_NOTICE = "bem.incoming_notice";

    private final Activity activity;
    private final BemSettingsState state = new BemSettingsState();
    private final Handler handler = new Handler(Looper.getMainLooper());
    private final BemLibraryView library;
    private final Map<String, LinkedHashMap<String, Integer>> parameterDrafts = new HashMap<>();

    private boolean active;
    private Uri pendingImport;
    private String incomingNotice = "";
    private JSONObject characterNames;
    private String signature = "";
    private android.app.AlertDialog bundleDialog;
    private BemInstaller.PendingBundle reviewedBundle;

    private final Runnable refresh = new Runnable() {
        @Override public void run() {
            if (!active) return;
            reviewBundle();
            String next = signature();
            if (!next.equals(signature)) {
                signature = next;
                render();
            }
            handler.postDelayed(this, 500);
        }
    };

    BemInstallPage(Activity activity, View root, Bundle state, Runnable onBack) {
        this.activity = activity;
        library = new BemLibraryView(activity, root, this, this.state, state, onBack, this::render);
        if (state != null) {
            // A rotation/recreated task must not replay an already accepted Intent.
            // Only an explicitly pending (busy) request is restored for manual retry.
            String pending = state.getString(STATE_PENDING_URI);
            if (pending != null) {
                try { pendingImport = BemImportRequest.requireContentUri(Uri.parse(pending)); }
                catch (IllegalArgumentException invalid) { pendingImport = null; }
            }
            String notice = state.getString(STATE_INCOMING_NOTICE);
            if (notice != null) incomingNotice = notice;
            // A result can return to a recreated host before onResume.
            render();
        }
    }

    private void loadCharacterNames() {
        characterNames = new JSONObject();
        try (java.io.InputStream input = GameResourceStore.openCore(activity, "model/character-names.json");
                java.io.ByteArrayOutputStream output = new java.io.ByteArrayOutputStream()) {
            byte[] buffer = new byte[8192];
            int count;
            while ((count = input.read(buffer)) != -1) output.write(buffer, 0, count);
            characterNames = new JSONObject(
                    new String(output.toByteArray(), java.nio.charset.StandardCharsets.UTF_8));
        } catch (Exception unavailable) {
            // Unknown characters still use their stable IDs.
        }
    }

    /**
     * Everything the page shows, as one string. The page is only rebuilt when it
     * changes, so a poll tick never disturbs a drag or an open dialog.
     */
    private String signature() {
        StringBuilder text = new StringBuilder();
        text.append(BemInstaller.status).append('')
                .append(BemInstaller.busy).append('')
                .append(BemInstaller.removing).append('')
                .append(BemInstaller.progressPercent).append('');
        if (BemInstaller.busy) {
            text.append((SystemClock.elapsedRealtime() - BemInstaller.startedAt) / 1000);
        }
        android.content.SharedPreferences settings = FrameworkSettings.open(activity);
        text.append('').append(settings.getString(BemInstaller.INDEX, "[]"))
                .append('').append(settings.getBoolean(BemInstaller.SKIP_VALIDATION, false))
                .append(settings.getBoolean(BemInstaller.HOT_SWITCH, false))
                .append(settings.getBoolean(BemInstaller.COMPATIBILITY_MODE, false))
                .append(settings.getBoolean(BemInstaller.CLONE_SUPPORT, false))
                .append(settings.getBoolean(BemInstaller.RELEASE_RETIRED_RESOURCES, false))
                .append(settings.getBoolean(BemInstaller.FAST_LOADING, true))
                .append(settings.getInt(BemInstaller.PROBE_LEVEL, 0))
                .append(settings.getBoolean(ModuleSettings.OVERLAY_ENABLED, false))
                .append(settings.getBoolean(BemInstaller.KEEP_LOCAL_COPIES, true))
                .append(settings.getBoolean(BemInstaller.FORCE_APPLY, false))
                .append('\u0001').append(library.revision())
                .append('').append(parameterDrafts)
                .append('').append(pendingImport)
                .append('').append(incomingNotice);
        return text.toString();
    }

    private void render() {
        List<BemRow> rows = new ArrayList<>();
        boolean busy = BemInstaller.busy;

        if (busy || !BemInstaller.IDLE_STATUS.equals(BemInstaller.status)) {
            rows.add(new BemText("status", BemInstaller.status));
        }
        if (busy) {
            int percent = BemInstaller.progressPercent;
            long seconds = (SystemClock.elapsedRealtime() - BemInstaller.startedAt) / 1000;
            rows.add(new BemText("progress",
                    (percent < 0 ? Text.of("正在处理") : Text.of("当前进度：") + percent + "%")
                            + Text.of(" · 已用 ") + (seconds / 60) + Text.of("分")
                            + (seconds % 60) + Text.of("秒")));
            rows.add(new BemAction("cancel", activity.getString(R.string.bem_cancel), false,
                    () -> BemInstaller.cancel()));
        }
        if (library.isBrowsing()) {
            rows.add(new BemAction("library_actions", activity.getString(R.string.bem_import), !busy,
                    () -> activity.startActivityForResult(new Intent(Intent.ACTION_OPEN_DOCUMENT)
                            .setType("*/*")
                            .putExtra(Intent.EXTRA_TITLE, Text.of("选择 BEM 或 ZIP"))
                            .addCategory(Intent.CATEGORY_OPENABLE), PICK)));
        }

        if (!incomingNotice.isEmpty()) {
            rows.add(new BemCaption("incoming_caption", Text.of("收到的文件")));
            rows.add(new BemText("incoming_notice", incomingNotice));
            List<BemActionItem> incoming = new ArrayList<>();
            if (pendingImport != null) {
                incoming.add(new BemActionItem(
                        activity.getString(R.string.bem_incoming_retry), !busy,
                        this::startPendingImport));
            }
            incoming.add(new BemActionItem(
                    activity.getString(R.string.bem_incoming_dismiss), false, () -> {
                        pendingImport = null;
                        incomingNotice = "";
                        render();
                    }));
            rows.add(new BemActions("incoming_actions", incoming));
        }

        if (library.getSection() == BemLibraryView.SETTINGS) {
            // The experimental switches stay together in one area.
            rows.add(new BemCaption("experiment_caption", activity.getString(R.string.library_experimental)));
            experimentRow(rows, "hot_switch", BemInstaller.HOT_SWITCH,
                    activity.getString(R.string.bem_hot_switch), busy);
            experimentRow(rows, "compatibility_mode", BemInstaller.COMPATIBILITY_MODE,
                    activity.getString(R.string.bem_compatibility_mode), busy);
            experimentRow(rows, "clone_support", BemInstaller.CLONE_SUPPORT,
                    activity.getString(R.string.bem_clone_support), busy);
            experimentRow(rows, "release_retired", BemInstaller.RELEASE_RETIRED_RESOURCES,
                    activity.getString(R.string.bem_release_retired_resources), busy);
            experimentRow(rows, "fast_loading", BemInstaller.FAST_LOADING,
                    activity.getString(R.string.bem_fast_loading), busy);
            experimentRow(rows, "skip_validation", BemInstaller.SKIP_VALIDATION,
                    activity.getString(R.string.bem_skip_validation), busy);
            experimentRow(rows, "force_apply", BemInstaller.FORCE_APPLY,
                    activity.getString(R.string.bem_force_apply), busy);

            android.content.SharedPreferences settings = FrameworkSettings.open(activity);
            probeRows(rows, settings, busy);
            rows.add(new BemCaption("storage_caption", activity.getString(R.string.bem_storage)));
            rows.add(new BemToggle("keep_local_copies",
                    activity.getString(R.string.bem_keep_local_copies),
                    settings.getBoolean(BemInstaller.KEEP_LOCAL_COPIES, true), !busy,
                    checked -> saveKeepLocalCopies(checked)));
            rows.add(new BemActions("storage_actions", List.of(
                    new BemActionItem(activity.getString(R.string.bem_clean_unused), false, () -> {
                        if (BemInstaller.cleanUnused(activity)) render();
                    }),
                    // A file rewrite, so it asks first; the preview is the only place the
                    // user sees what will be written before it lands in the package.
                    new BemActionItem(activity.getString(R.string.bem_backfill_baseline), false,
                            () -> new android.app.AlertDialog.Builder(activity)
                                    .setTitle(R.string.bem_backfill_baseline)
                                    .setMessage(Text.of("将为缺少版本信息的模型包补记创建时的游戏版本，不会修改模型内容。来源版本无法识别的包会跳过。"))
                                    .setNegativeButton(Text.of("取消"), null)
                                    .setPositiveButton(Text.of("补全"), (dialog, which) -> {
                                        if (BemInstaller.backfillAllBaselines(activity)) render();
                                    }).show()))));
            rows.add(new BemAction("repair_normals", Text.of("修复所有法线"), false,
                    () -> BemInstaller.repairAllInstalledNormals(activity)));
        } else if (library.getSection() == BemLibraryView.SOURCES) {
            rows.add(new BemCaption("sources_caption", activity.getString(R.string.bem_models_title)));
            rows.add(new BemActions("community_sources", List.of(
                    new BemActionItem(Text.of("创意工坊"), true,
                            () -> activity.startActivity(new Intent(activity, WorkshopActivity.class))),
                    new BemActionItem(Text.of("Discord 社区"), false,
                            () -> openModelSource("https://discord.gg/F49akXaxy8")))));
            rows.add(new BemActions("workshop_mirrors", List.of(
                    new BemActionItem(activity.getString(R.string.bem_models_quark), false,
                            () -> openModelSource("https://pan.quark.cn/s/d82e4708775b")),
                    new BemActionItem(activity.getString(R.string.bem_models_baidu), false,
                            () -> openModelSource("https://pan.baidu.com/s/5BIgtMD1TUbSR9WyOBckhww")))));
        } else {
            packageRows(rows, busy);
        }

        state.submit(rows);
    }

    private void probeRows(List<BemRow> rows, android.content.SharedPreferences settings, boolean busy) {
        String[] levels = { activity.getString(R.string.bem_probe_off), activity.getString(R.string.bem_probe_roles),
                activity.getString(R.string.bem_probe_renderers), activity.getString(R.string.bem_probe_full) };
        int current = BemInstalledResources.validProbeLevel(settings.getInt(BemInstaller.PROBE_LEVEL, 0));
        rows.add(new BemCaption("probe_caption", activity.getString(R.string.bem_probe)));
        rows.add(new BemChoice("probe_level", activity.getString(R.string.bem_probe_level), levels[current],
                () -> new android.app.AlertDialog.Builder(activity).setTitle(R.string.bem_probe_level)
                        .setSingleChoiceItems(levels, current, (dialog, which) -> {
                            dialog.dismiss();
                            if (current == which) return;
                            if (!settings.edit().putInt(BemInstaller.PROBE_LEVEL, which).commit()) {
                                saveError(new IllegalStateException(Text.of("实验选项保存失败")));
                                return;
                            }
                            BemInstaller.status = Text.of("已保存，下次启动游戏时生效。");
                            render();
                        }).setNegativeButton(android.R.string.cancel, null).show(), true));
        if (current > 0) {
            // Reflect the same game panel setting as the enhancement page.
            // Selecting a probe level never changes the user's overlay preference.
            experimentRow(rows, "probe_overlay", ModuleSettings.OVERLAY_ENABLED,
                    activity.getString(R.string.bem_probe_overlay), busy);
            rows.add(new BemText("probe_output", activity.getString(R.string.bem_probe_output)));
        }
    }

    private void experimentRow(List<BemRow> rows, String id, String key, String title, boolean busy) {
        android.content.SharedPreferences settings = FrameworkSettings.open(activity);
        // Keep the existing preference and runtime flag. The visible control
        // opts into split uploads, the inverse of fast_loading.
        boolean split = BemInstaller.FAST_LOADING.equals(key);
        boolean defaultValue = split;
        boolean live = BemInstaller.COMPATIBILITY_MODE.equals(key);
        boolean visible = settings.getBoolean(key,defaultValue) != split;
        rows.add(new BemToggle(id, title, visible, !busy, checked -> {
            boolean stored=checked!=split;
            synchronized (BemInstaller.class) {
                if (settings.getBoolean(key,defaultValue) == stored) return;
                if (!settings.edit().putBoolean(key,stored).commit()) {
                    saveError(new IllegalStateException(Text.of("实验选项保存失败")));
                    return;
                }
            }
            BemInstaller.status = live && settings.getBoolean(BemInstaller.HOT_SWITCH,false)
                    ? Text.of("设置已保存。") : Text.of("实验设置已保存，重启游戏后生效。");
            render();
        }));
    }

    private void saveKeepLocalCopies(boolean checked) {
        android.content.SharedPreferences settings = FrameworkSettings.open(activity);
        if (settings.getBoolean(BemInstaller.KEEP_LOCAL_COPIES, true) == checked) return;
        if (BemInstaller.busy || !settings.edit().putBoolean(BemInstaller.KEEP_LOCAL_COPIES, checked).commit()) {
            if (!BemInstaller.busy) saveError(new IllegalStateException(Text.of("存储选项保存失败")));
            render();
            return;
        }
        BemInstaller.applyLocalCopies(activity, checked);
        render();
    }

    private void packageRows(List<BemRow> rows, boolean busy) {
        try {
            JSONArray list = BemInstaller.index(activity);
            if (characterNames == null) loadCharacterNames();
            JSONObject entry = library.update(list, characterNames, busy, active);
            if (entry == null) return;
            String generation = entry.getString("generation");
            String name = entry.getString("name");
            String textureMode = entry.optString("texture_mode");
            boolean converted = entry.optBoolean("astc_converted", false)
                    || "astc".equals(textureMode) || "rgba32".equals(textureMode);
            rows.add(new BemActions("package_actions:" + generation, List.of(
                    new BemActionItem(Text.of("预览"), true,
                            () -> BemPreviewActivity.open(activity, generation)),
                    new BemActionItem(activity.getString(converted
                            ? R.string.library_converted : R.string.library_convert), false,
                            () -> new android.app.AlertDialog.Builder(activity)
                                    .setTitle(activity.getString(R.string.library_convert_title, name))
                                    .setMessage(R.string.library_convert_info)
                                    .setNegativeButton(android.R.string.cancel, null)
                                    .setPositiveButton(R.string.library_convert_apply, (dialog, which) ->
                                            BemInstaller.convertToAstc(activity, generation))
                                    .show()),
                    new BemActionItem(Text.of("移除"), false, () -> confirmRemove(generation, name)))));
            if (BemOptions.usesOptions(entry)) {
                optionRows(rows, entry, generation, busy);
                if (BemOptions.supportsParameters(entry)) parameterRows(rows, entry, generation, busy);
            } else {
                appearanceRow(rows, entry, generation, busy);
            }
        } catch (Exception error) {
            rows.add(new BemText("index_error", Text.of("安装列表读取失败：") + error.getMessage()));
        }
    }

    void confirmRemove(String generation, String name) {
        new android.app.AlertDialog.Builder(activity)
                .setTitle(activity.getString(R.string.library_remove_title, name))
                .setMessage(R.string.library_remove_note)
                .setNegativeButton(android.R.string.cancel, null)
                .setPositiveButton(Text.of("移除"), (dialog, which) -> {
                    try {
                        BemInstaller.remove(activity, generation);
                        parameterDrafts.remove(generation);
                        library.removed(generation);
                        render();
                    } catch (Exception error) { saveError(error); }
                }).show();
    }

    boolean onBackPressed() { return library.onBackPressed(); }
    void showDetails(String generation) {
        parameterDrafts.remove(generation);
        library.showDetails(generation);
    }

    private void appearanceRow(List<BemRow> rows, JSONObject entry, String generation, boolean busy)
            throws Exception {
        JSONArray apps = entry.getJSONArray("appearances");
        String[] choices = new String[apps.length()];
        String[] labels = new String[apps.length()];
        JSONObject names = library.getCurrent().getAppearanceNames();
        String active = entry.optString("selected_appearance", entry.getString("default_appearance"));
        int selected = 0;
        for (int j = 0; j < choices.length; ++j) {
            choices[j] = apps.getString(j);
            labels[j] = names == null ? choices[j] : names.optString(choices[j], choices[j]);
            if (labels[j].isBlank()) labels[j] = choices[j];
            if (active.equals(choices[j])) selected = j;
        }
        final int current = selected;
        rows.add(new BemChoice("appearance:" + generation, Text.of("启动外观"), labels[current],
                () -> new android.app.AlertDialog.Builder(activity)
                        .setTitle(Text.of("启动外观"))
                        .setSingleChoiceItems(labels, current, (dialog, which) -> {
                            dialog.dismiss();
                            if (choices[which].equals(active)) return;
                            try {
                                saveChange(new JSONObject().put("generation", generation)
                                        .put("appearance", choices[which]));
                            } catch (Exception error) { saveError(error); }
                        })
                        .setNegativeButton(android.R.string.cancel, null)
                        .show()));
    }

    private void optionRows(List<BemRow> rows, JSONObject entry, String generation, boolean busy)
            throws Exception {
        String active = entry.optString("selected_options", entry.getString("default_options"));
        final LinkedHashMap<String, String> values = BemOptions.parse(entry, active);
        JSONArray groups = entry.getJSONArray("option_groups");
        Map<String, String> effective = BemOptions.effective(entry, values);
        for (int i = 0; i < groups.length(); ++i) {
            JSONObject group = groups.getJSONObject(i);
            String id = group.getString("id");
            if (!effective.containsKey(id)) continue;
            JSONArray items = group.getJSONArray("choices");
            String[] labels = new String[items.length()];
            String[] ids = new String[items.length()];
            int selected = 0;
            for (int j = 0; j < items.length(); ++j) {
                JSONObject item = items.getJSONObject(j);
                ids[j] = item.getString("id");
                labels[j] = item.getString("name");
                if (ids[j].equals(values.get(id))) selected = j;
            }
            final int current = selected;
            rows.add(new BemChoice("option:" + generation + ":" + id, group.getString("name"),
                    labels[current], () -> new android.app.AlertDialog.Builder(activity)
                            .setTitle(group.optString("name"))
                            .setSingleChoiceItems(labels, current, (dialog, which) -> {
                                dialog.dismiss();
                                if (ids[which].equals(values.get(id))) return;
                                LinkedHashMap<String, String> next = new LinkedHashMap<>(values);
                                next.put(id, ids[which]);
                                try {
                                    saveChange(new JSONObject().put("generation", generation)
                                            .put("options", BemOptions.encode(next)));
                                } catch (Exception error) { saveError(error); }
                            })
                            .setNegativeButton(android.R.string.cancel, null)
                            .show()));
        }
    }

    private void parameterRows(List<BemRow> rows, JSONObject entry, String generation, boolean busy)
            throws Exception {
        JSONArray parameters = BemParameters.groups(entry);
        if (parameters.length() == 0) return;
        LinkedHashMap<String, Integer> saved = BemParameters.parse(entry,
                entry.optString("selected_parameters", entry.optString("default_parameters", "")));
        LinkedHashMap<String, Integer> previous = parameterDrafts.get(generation);
        if (previous != null) {
            for (int i = 0; i < parameters.length(); ++i) {
                JSONObject parameter = parameters.getJSONObject(i);
                String id = parameter.getString("id");
                if (previous.containsKey(id) && BemParameters.accepts(parameter, previous.get(id))) {
                    saved.put(id, previous.get(id));
                }
            }
        }
        final LinkedHashMap<String, Integer> values = saved;
        Map<String, String> options = BemOptions.parse(entry,
                entry.optString("selected_options", entry.getString("default_options")));

        for (int i = 0; i < parameters.length(); ++i) {
            JSONObject parameter = parameters.getJSONObject(i);
            String id = parameter.getString("id");
            if (!BemParameters.available(entry, parameter, options)) continue;
            int min = BemParameters.tick(parameter, "min");
            int max = BemParameters.tick(parameter, "max");
            int step = BemParameters.tick(parameter, "step");
            int current = values.get(id);
            rows.add(new BemSlider("parameter:" + generation + ":" + id, parameter.getString("name"),
                    String.format(Locale.ROOT, "%.3f", current / 1000.0),
                    (current - min) / (float) (max - min), !busy, fraction -> {
                        values.put(id, min + Math.round((max - min) * fraction / step) * step);
                        parameterDrafts.put(generation, values);
                        render();
                    }));
            rows.add(new BemText("parameter_range:" + generation + ":" + id,
                    Text.of("范围 ") + min / 1000.0 + "–" + max / 1000.0
                            + Text.of("，步长 ") + step / 1000.0
                            + Text.of("，默认 ") + BemParameters.tick(parameter, "default") / 1000.0
                            + Text.of("，原形 ") + BemParameters.tick(parameter, "neutral") / 1000.0));
        }
        rows.add(new BemText("parameter_hint:" + generation,
                Text.of("调整后点击应用。隐藏的滑条按原形生效，并保留已保存数值。开启实验热切换后，下次切换配队或打开详情时更新；否则重启游戏生效。")));
        rows.add(new BemActions("parameter_actions:" + generation, List.of(
                new BemActionItem(Text.of("应用滑条"), true, () -> {
                    try {
                        saveChange(new JSONObject().put("generation", generation)
                                .put("parameters", BemParameters.encode(values)));
                    } catch (Exception error) {
                        parameterDrafts.remove(generation);
                        saveError(error);
                    }
                }),
                new BemActionItem(activity.getString(R.string.library_restore), false, () -> {
                    try {
                        parameterDrafts.put(generation, values);
                        for (int i = 0; i < parameters.length(); ++i) {
                            JSONObject parameter = parameters.getJSONObject(i);
                            values.put(parameter.getString("id"),
                                    BemParameters.tick(parameter, "default"));
                        }
                        render();
                    } catch (Exception error) { saveError(error); }
                }))));
    }

    private void openModelSource(String url) {
        try {
            activity.startActivity(new Intent(Intent.ACTION_VIEW, Uri.parse(url))
                    .addCategory(Intent.CATEGORY_BROWSABLE));
        } catch (RuntimeException error) {
            String detail = error.getMessage();
            new android.app.AlertDialog.Builder(activity)
                    .setTitle(Text.of("无法打开模型链接"))
                    .setMessage(error.getClass().getSimpleName()
                            + (detail == null || detail.isEmpty() ? "" : Text.of("：") + detail))
                    .setPositiveButton(Text.of("确定"), null).show();
        }
    }

    void saveState(Bundle state) {
        library.saveState(state);
        if (pendingImport != null) state.putString(STATE_PENDING_URI, pendingImport.toString());
        if (!incomingNotice.isEmpty()) state.putString(STATE_INCOMING_NOTICE, incomingNotice);
    }

    void receiveImport(Intent intent) {
        try {
            Uri uri = BemImportRequest.fromIntent(intent);
            if (uri != null) {
                library.browse();
                pendingImport = uri;
                startPendingImport();
            }
        } catch (RuntimeException error) {
            // Do not overwrite a different operation's global progress/status.
            pendingImport = null;
            showIncoming(error.getMessage() == null
                    ? Text.of("无法打开此文件，请重新选择 BEM 包。") : error.getMessage());
        }
    }

    private void startPendingImport() {
        if (pendingImport == null) return;
        try {
            if (BemInstaller.start(activity, pendingImport)) {
                pendingImport = null;
                incomingNotice = "";
                // An Activity kept on the back stack retains the temporary URI grant
                // while the worker streams the file. Never finish() a relay Activity.
            } else {
                showIncoming(Text.of("已有导入、转换或移除任务正在进行。此文件尚未导入；任务结束后可点下方按钮继续。再次打开文件会替换这条待处理请求。"));
            }
        } catch (RuntimeException error) {
            showIncoming(error.getMessage() == null
                    ? Text.of("无法开始导入，请重新选择 BEM 包。") : error.getMessage());
        }
        render();
    }

    private void showIncoming(String message) {
        incomingNotice = message;
        render();
    }

    boolean onActivityResult(int request, int result, Intent data) {
        if (request != PICK) return library.coverResult(request, result, data);
        if (result == Activity.RESULT_OK && data != null) {
            // Reuse the same validation for the in-app picker. Only URI-bearing
            // fields are forwarded, never arbitrary paths or filenames.
            Intent selected = new Intent(Intent.ACTION_VIEW).setData(data.getData());
            selected.setClipData(data.getClipData());
            receiveImport(selected);
        }
        return true;
    }

    void showTab(int section) {
        library.browse();
        library.tab(section);
    }

    void resume() {
        active = true;
        library.resume();
        signature = "";
        handler.removeCallbacks(refresh);
        handler.post(refresh);
    }
    void pause() { active = false; handler.removeCallbacks(refresh); }

    void close() {
        pause();
        library.close();
        if (bundleDialog != null) bundleDialog.dismiss();
        bundleDialog = null;
        reviewedBundle = null;
    }

    private void reviewBundle() {
        BemInstaller.PendingBundle bundle = BemInstaller.pendingBundle;
        if (bundle == null) {
            if (bundleDialog != null) bundleDialog.dismiss();
            bundleDialog = null;
            reviewedBundle = null;
            return;
        }
        if (reviewedBundle == bundle && bundleDialog != null && bundleDialog.isShowing()) return;
        if (bundleDialog != null) bundleDialog.dismiss();
        reviewedBundle = bundle;
        android.widget.ScrollView scroll = new android.widget.ScrollView(activity);
        android.widget.LinearLayout options = new android.widget.LinearLayout(activity);
        options.setOrientation(android.widget.LinearLayout.VERTICAL);
        options.setPadding(dp(16), dp(8), dp(16), dp(8));
        scroll.addView(options);
        boolean[] selected = new boolean[bundle.packages.size()];
        for (int i = 0; i < selected.length; ++i) {
            int position = i;
            BemInstaller.PreparedPackage item = bundle.packages.get(i);
            JSONObject report = item.report;
            String generation = report.optString("generation");
            selected[i] = !bundle.deselected.contains(generation);
            android.widget.CheckBox choice = new android.widget.CheckBox(activity);
            choice.setChecked(selected[i]);
            choice.setMinHeight(dp(56));
            String target = report.optString("target_id", report.optString("character_id", ""));
            choice.setText(report.optString("name", item.item.name) + " · " + target + "\n"
                    + String.format(Locale.ROOT, "%.1f MB", item.item.file.length() / 1048576.0));
            choice.setOnCheckedChangeListener((button, checked) -> {
                selected[position] = checked;
                if (checked) bundle.deselected.remove(generation);
                else bundle.deselected.add(generation);
            });
            options.addView(choice, new android.widget.LinearLayout.LayoutParams(-1, -2));
        }
        if (!bundle.issues.isEmpty()) {
            android.widget.TextView issues = new android.widget.TextView(activity);
            issues.setText(Text.of("以下项未通过校验：\n") + String.join("\n", bundle.issues));
            issues.setTextSize(12);
            options.addView(issues, new android.widget.LinearLayout.LayoutParams(-1, -2));
        }
        bundleDialog = new android.app.AlertDialog.Builder(activity)
                .setTitle(Text.of("导入 ZIP 中的模型包"))
                .setView(scroll)
                .setPositiveButton(Text.of("导入所选"), (dialog, which) -> {
                    try { BemInstaller.importSelected(bundle, selected); }
                    catch (RuntimeException error) {
                        showIncoming(Text.of("无法开始 ZIP 导入：") + error.getMessage());
                    }
                })
                .setNegativeButton(Text.of("取消"),
                        (dialog, which) -> BemInstaller.cancelBundle(bundle))
                .setOnCancelListener(dialog -> BemInstaller.cancelBundle(bundle)).create();
        bundleDialog.setOnShowListener(dialog -> {
            android.view.ViewGroup.LayoutParams layout = scroll.getLayoutParams();
            layout.height = Math.min(dp(420),
                    activity.getResources().getDisplayMetrics().heightPixels / 2);
            scroll.setLayoutParams(layout);
        });
        bundleDialog.show();
    }

    private void saveChange(JSONObject change) throws Exception {
        if (change.has("parameters")) parameterDrafts.remove(change.getString("generation"));
        saveChanges(new JSONArray().put(change));
    }

    void saveChanges(JSONArray changes) throws Exception {
        BemInstaller.saveAll(activity, changes);
        BemInstaller.status = FrameworkSettings.open(activity)
                .getBoolean(BemInstaller.HOT_SWITCH, false)
                ? Text.of("设置已保存；已启用实验热切换的游戏将在下次切换配队或重新打开详情时更新。首次开启需重启游戏。")
                : Text.of("设置已保存，重启游戏后生效。资源目标重叠的其他包已自动停用。");
        render();
    }

    void saveError(Exception error) {
        String message = Text.of("设置未保存：") + error.getMessage();
        // Replace every row with the actual committed snapshot, including
        // switches of other packages that an enable operation would disable.
        if (!BemInstaller.busy) BemInstaller.status = message;
        render();
        Toast.makeText(activity, message, Toast.LENGTH_LONG).show();
    }

    private int dp(int value) {
        return Math.round(value * activity.getResources().getDisplayMetrics().density);
    }
}
