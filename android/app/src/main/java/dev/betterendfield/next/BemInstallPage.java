package dev.betterendfield.next;

import android.app.Activity;
import android.content.Intent;
import android.net.Uri;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.os.SystemClock;
import android.view.View;
import android.view.ViewGroup;
import android.widget.Toast;

import androidx.compose.ui.platform.ComposeView;

import org.json.JSONArray;
import org.json.JSONObject;

import java.util.ArrayList;
import java.util.HashMap;
import java.util.HashSet;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Locale;
import java.util.Map;
import java.util.Set;

import dev.betterendfield.next.ui.BemAction;
import dev.betterendfield.next.ui.BemActionItem;
import dev.betterendfield.next.ui.BemActions;
import dev.betterendfield.next.ui.BemCaption;
import dev.betterendfield.next.ui.BemChoice;
import dev.betterendfield.next.ui.BemGap;
import dev.betterendfield.next.ui.BemRule;
import dev.betterendfield.next.ui.BemRow;
import dev.betterendfield.next.ui.BemSettings;
import dev.betterendfield.next.ui.BemSettingsState;
import dev.betterendfield.next.ui.BemSlider;
import dev.betterendfield.next.ui.BemText;
import dev.betterendfield.next.ui.BemToggle;

/** Reusable BEM management content for the main tab and external file entry. */
final class BemInstallPage {
    private static final int PICK = 101;
    private static final String STATE_PENDING_URI = "bem.pending_uri";
    private static final String STATE_INCOMING_NOTICE = "bem.incoming_notice";
    private static final String STATE_CHARACTER = "bem.character_filter";

    private final Activity activity;
    private final BemSettingsState state = new BemSettingsState();
    private final Handler handler = new Handler(Looper.getMainLooper());
    private final Set<String> expanded = new HashSet<>();
    private final Map<String, LinkedHashMap<String, Integer>> parameterDrafts = new HashMap<>();
    private final List<String> characterIds = new ArrayList<>();
    private final List<String> characterLabels = new ArrayList<>();

    private boolean active;
    private Uri pendingImport;
    private String incomingNotice = "";
    private String selectedCharacter = "";
    private boolean hasEnabledPackages;
    private JSONObject characterNames = new JSONObject();
    private String signature = "";
    private int renderVersion;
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
        if (root instanceof ViewGroup group) {
            group.removeAllViews();
            ComposeView view = new ComposeView(activity);
            // Both hosts already pad for the system bars, so the page must not.
            BemSettings.bind(view, activity.getString(R.string.custom_model_page),
                    Text.of("‹"), onBack, this.state, false);
            group.addView(view, new ViewGroup.LayoutParams(-1, -2));
        }
        loadCharacterNames();
        if (state != null) {
            selectedCharacter = state.getString(STATE_CHARACTER, "");
            ArrayList<String> restored = state.getStringArrayList("bem.expanded");
            if (restored != null) expanded.addAll(restored);
            // A rotation/recreated task must not replay an already accepted Intent.
            // Only an explicitly pending (busy) request is restored for manual retry.
            String pending = state.getString(STATE_PENDING_URI);
            if (pending != null) {
                try { pendingImport = BemImportRequest.requireContentUri(Uri.parse(pending)); }
                catch (IllegalArgumentException invalid) { pendingImport = null; }
            }
            String notice = state.getString(STATE_INCOMING_NOTICE);
            if (notice != null) incomingNotice = notice;
        }
        render();
    }

    private void loadCharacterNames() {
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
                .append(settings.getBoolean(BemInstaller.CLONE_SUPPORT, false))
                .append(settings.getBoolean(BemInstaller.RELEASE_RETIRED_RESOURCES, false))
                .append(settings.getBoolean(BemInstaller.FAST_LOADING, false))
                .append(settings.getBoolean(BemInstaller.KEEP_LOCAL_COPIES, true))
                .append('').append(selectedCharacter)
                .append('').append(expanded)
                .append('').append(parameterDrafts)
                .append('').append(pendingImport)
                .append('').append(incomingNotice);
        return text.toString();
    }

    private void render() {
        renderVersion++;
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
        rows.add(new BemAction("import", activity.getString(R.string.bem_import), !busy, () ->
                activity.startActivityForResult(new Intent(Intent.ACTION_OPEN_DOCUMENT)
                        .setType("*/*")
                        .putExtra(Intent.EXTRA_TITLE, Text.of("选择 BEM 或 ZIP"))
                        .addCategory(Intent.CATEGORY_OPENABLE), PICK)));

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

        // The experimental switches stay together in one area.
        rows.add(new BemCaption("experiment_caption", Text.of("实验功能")));
        experimentRow(rows, "hot_switch", BemInstaller.HOT_SWITCH,
                activity.getString(R.string.bem_hot_switch), busy);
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

        packageRows(rows, busy);

        state.submit(rows);
    }

    private void experimentRow(List<BemRow> rows, String id, String key, String title, boolean busy) {
        android.content.SharedPreferences settings = FrameworkSettings.open(activity);
        rows.add(new BemToggle(id, title, settings.getBoolean(key, false), !busy, checked -> {
            if (settings.getBoolean(key, false) == checked) return;
            if (!settings.edit().putBoolean(key, checked).commit()) {
                saveError(new IllegalStateException(Text.of("实验选项保存失败")));
                return;
            }
            BemInstaller.status = Text.of("实验设置已保存，重启游戏后生效。");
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
        rows.add(new BemCaption("packages_caption", Text.of("模型包")));
        JSONArray list;
        try {
            list = BemInstaller.index(activity);
        } catch (Exception error) {
            hasEnabledPackages = false;
            String message = Text.of("安装列表读取失败：") + error.getMessage();
            if (!busy) BemInstaller.status = message;
            rows.add(new BemText("index_error", message));
            return;
        }
        try {
            updateCharacterFilter(list);
        } catch (Exception error) {
            hasEnabledPackages = false;
            rows.add(new BemText("filter_error", Text.of("安装列表读取失败：") + error.getMessage()));
            return;
        }
        rows.add(new BemChoice("character_filter",
                activity.getString(R.string.bem_filter_character),
                characterFilterLabel(), this::pickCharacterFilter));
        rows.add(new BemActions("package_tools", List.of(
                new BemActionItem(activity.getString(R.string.bem_disable_all), false, () -> {
                    try {
                        BemInstaller.disableAll(activity);
                        BemInstaller.status = activity.getString(R.string.bem_all_disabled);
                        Toast.makeText(activity, R.string.bem_all_disabled, Toast.LENGTH_SHORT).show();
                    } catch (Exception error) { saveError(error); }
                    render();
                }),
                new BemActionItem(Text.of("外观组合"), false,
                        () -> BemComposeActivity.open(activity)),
                new BemActionItem(Text.of("修复所有法线"), false,
                        () -> BemInstaller.repairAllInstalledNormals(activity)))));

        if (list.length() == 0) {
            rows.add(new BemText("empty", Text.of("暂无模型包")));
            return;
        }
        for (int i = 0; i < list.length(); ++i) {
            try {
                packageRows(rows, list.getJSONObject(i), busy);
            } catch (Exception error) {
                rows.add(new BemText("entry_error", Text.of("安装列表读取失败：") + error.getMessage()));
            }
        }
    }

    private void packageRows(List<BemRow> rows, JSONObject entry, boolean busy) throws Exception {
        String generation = entry.getString("generation");
        String name = entry.getString("name");
        String targetKey = BemOptions.targetKey(entry);
        if (!selectedCharacter.isEmpty() && !selectedCharacter.equals(targetKey)) return;
        String textureMode = entry.optString("texture_mode");
        boolean isAstc = entry.optBoolean("astc_converted", false) || "astc".equals(textureMode);
        boolean isRgba32 = "rgba32".equals(textureMode);

        // A strong rule plus a gap starts a new block, so each package reads as
        // its own group instead of one continuous list.
        rows.add(new BemGap("gap:" + generation, 18));
        rows.add(new BemRule("rule:" + generation, true));
        // The package name is the row title, not a caption: it is the thing the
        // user is looking for, so it gets the primary text size and colour.
        rows.add(new BemToggle("enable:" + generation,
                (BemOptions.targetKind(entry).equals("weapon") ? Text.of("武器 · ") : "") + name,
                entry.optBoolean("enabled", true), !busy, checked -> {
                    try {
                        saveChange(new JSONObject().put("generation", generation)
                                .put("enabled", checked));
                    } catch (Exception error) { saveError(error); }
                }));

        boolean open = expanded.contains(generation);
        int minor = entry.optInt("bem_minor", 0);
        // The disclosure shares the action row: a package block spends one row on
        // its buttons, not two.
        rows.add(new BemActions("package_actions:" + generation, List.of(
                new BemActionItem(open ? Text.of("收起 ▴") : Text.of("选项 ▾"), false, () -> {
                    if (!expanded.add(generation)) expanded.remove(generation);
                    render();
                }),
                new BemActionItem(Text.of("预览"), false,
                        () -> BemPreviewActivity.open(activity, generation)),
                new BemActionItem(isAstc ? Text.of("已转码")
                        : isRgba32 ? Text.of("已转码") : Text.of("转 ASTC"), false,
                        () -> new android.app.AlertDialog.Builder(activity)
                                .setTitle(Text.of("将「") + name + Text.of("」转为 ASTC？"))
                                .setMessage(Text.of("将扫描模型包内所有纹理并重编码为移动端原生 ASTC 格式；设备不支持 ASTC 时改为 RGBA32（自动补全法线 Z 轴并启用流压缩）。用于解决部分机型贴图黑屏、粉屏或显存过大问题。"))
                                .setNegativeButton(Text.of("取消"), null)
                                .setPositiveButton(Text.of("开始转换"),
                                        (dialog, which) -> BemInstaller.convertToAstc(activity, generation))
                                .show()),
                new BemActionItem(Text.of("移除"), false,
                        () -> new android.app.AlertDialog.Builder(activity)
                                .setTitle(Text.of("移除「") + name + Text.of("」？"))
                                .setMessage(Text.of("将删除此模型包的安装文件和配置。下载目录中的原始 BEM 文件会保留，可重新导入。游戏内已加载的模型需重启游戏后恢复。"))
                                .setNegativeButton(Text.of("取消"), null)
                                .setPositiveButton(Text.of("移除"), (dialog, which) -> {
                                    try { BemInstaller.remove(activity, generation); }
                                    catch (Exception error) { saveError(error); }
                                }).show()))));
        if (open) {
            if (minor >= 1) {
                optionRows(rows, entry, generation, busy);
                if (minor >= 3) parameterRows(rows, entry, generation, busy);
            } else {
                appearanceRow(rows, entry, generation, busy);
            }
        }
    }

    private void appearanceRow(List<BemRow> rows, JSONObject entry, String generation, boolean busy)
            throws Exception {
        JSONArray apps = entry.getJSONArray("appearances");
        String[] choices = new String[apps.length()];
        String active = entry.optString("selected_appearance", entry.getString("default_appearance"));
        int selected = 0;
        for (int j = 0; j < choices.length; ++j) {
            choices[j] = apps.getString(j);
            if (active.equals(choices[j])) selected = j;
        }
        final int current = selected;
        rows.add(new BemChoice("appearance:" + generation, Text.of("启动外观"), choices[current],
                () -> new android.app.AlertDialog.Builder(activity)
                        .setTitle(Text.of("启动外观"))
                        .setSingleChoiceItems(choices, current, (dialog, which) -> {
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
        parameterDrafts.put(generation, values);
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
                new BemActionItem(Text.of("作者默认值"), false, () -> {
                    try {
                        for (int i = 0; i < parameters.length(); ++i) {
                            JSONObject parameter = parameters.getJSONObject(i);
                            values.put(parameter.getString("id"),
                                    BemParameters.tick(parameter, "default"));
                        }
                        render();
                    } catch (Exception error) { saveError(error); }
                }))));
    }

    private void updateCharacterFilter(JSONArray list) throws Exception {
        Set<String> installed = new java.util.TreeSet<>();
        hasEnabledPackages = false;
        for (int i = 0; i < list.length(); ++i) {
            JSONObject entry = list.getJSONObject(i);
            installed.add(BemOptions.targetKey(entry));
            hasEnabledPackages |= entry.optBoolean("enabled", true);
        }
        if (!installed.contains(selectedCharacter)) selectedCharacter = "";
        List<String> next = new ArrayList<>();
        next.add("");
        next.addAll(installed);
        if (!next.equals(characterIds)) {
            characterIds.clear();
            characterIds.addAll(next);
            characterLabels.clear();
            characterLabels.add(activity.getString(R.string.bem_all_characters));
            for (int i = 1; i < characterIds.size(); ++i) {
                String key = characterIds.get(i);
                String id = key.substring(key.indexOf(':') + 1);
                characterLabels.add(key.startsWith("character:")
                        ? characterNames.optString(id, id) : BemOptions.targetLabel(key));
            }
        }
    }

    private String characterFilterLabel() {
        int position = characterIds.indexOf(selectedCharacter);
        if (position < 0 || position >= characterLabels.size()) {
            return activity.getString(R.string.bem_all_characters);
        }
        return characterLabels.get(position);
    }

    private void pickCharacterFilter() {
        if (characterIds.size() <= 1) return;
        new android.app.AlertDialog.Builder(activity)
                .setTitle(activity.getString(R.string.bem_filter_character))
                .setSingleChoiceItems(characterLabels.toArray(new String[0]),
                        characterIds.indexOf(selectedCharacter), (dialog, which) -> {
                            dialog.dismiss();
                            selectedCharacter = characterIds.get(which);
                            render();
                        })
                .setNegativeButton(android.R.string.cancel, null)
                .show();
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
        state.putString(STATE_CHARACTER, selectedCharacter);
        state.putStringArrayList("bem.expanded", new ArrayList<>(expanded));
        if (pendingImport != null) state.putString(STATE_PENDING_URI, pendingImport.toString());
        if (!incomingNotice.isEmpty()) state.putString(STATE_INCOMING_NOTICE, incomingNotice);
    }

    void receiveImport(Intent intent) {
        try {
            Uri uri = BemImportRequest.fromIntent(intent);
            if (uri != null) {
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
        if (request != PICK) return false;
        if (result == Activity.RESULT_OK && data != null) {
            // Reuse the same validation for the in-app picker. Only URI-bearing
            // fields are forwarded, never arbitrary paths or filenames.
            Intent selected = new Intent(Intent.ACTION_VIEW).setData(data.getData());
            selected.setClipData(data.getClipData());
            receiveImport(selected);
        }
        return true;
    }

    void resume() { active = true; handler.removeCallbacks(refresh); handler.post(refresh); }
    void pause() { active = false; handler.removeCallbacks(refresh); }

    void close() {
        pause();
        renderVersion++;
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
        BemInstaller.saveAll(activity, new JSONArray().put(change));
        BemInstaller.status = FrameworkSettings.open(activity)
                .getBoolean(BemInstaller.HOT_SWITCH, false)
                ? Text.of("设置已保存；已启用实验热切换的游戏将在下次切换配队或重新打开详情时更新。首次开启需重启游戏。")
                : Text.of("设置已保存，重启游戏后生效。资源目标重叠的其他包已自动停用。");
        render();
    }

    private void saveError(Exception error) {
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
