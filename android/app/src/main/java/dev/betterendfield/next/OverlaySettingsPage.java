package dev.betterendfield.next;

import android.app.Activity;
import android.graphics.drawable.GradientDrawable;
import android.os.Bundle;
import android.view.Gravity;
import android.view.MotionEvent;
import android.view.View;
import android.widget.LinearLayout;
import android.widget.SeekBar;
import android.widget.Switch;
import android.widget.TextView;
import android.widget.Toast;
import org.json.JSONArray;
import org.json.JSONObject;
import java.util.ArrayList;
import java.util.LinkedHashMap;
import java.util.Map;
import java.util.Set;
import java.util.TreeSet;
import java.util.function.IntConsumer;

/** Two independent tabs, sharing only a settings transport, never package materialization. */
final class OverlaySettingsPage extends OverlayUi {
    // 0 stopped, 1 playing, 2 paused. Mirrors the native DriverState enum.
    private static final Map<String, Integer> driverStates = new java.util.HashMap<>();
    private static final Map<String, Integer> driverSpeedStates = new java.util.HashMap<>();
    final LinearLayout root;
    private final boolean models, preview;
    private final Set<String> expanded;
    private final ArrayList<View> mutations = new ArrayList<>();
    private final OverlayModelCatalogState modelCatalog = new OverlayModelCatalogState();
    private String character, revision = "", index = "[]";
    private boolean closed, reading, writing, busy, tracking, dirty, fovEnabled, updating, fovReady;
    private float fov = 60;
    private float savedFov = 60;
    private boolean savedFovEnabled, compatibilityMode;
    private int render;
    private long sequence;
    private Switch fovSwitch;
    private SeekBar fovSlider;
    private TextView fovLabel, fovStatus;
    private final ArrayList<TextView> presets = new ArrayList<>();
    private Runnable finishDrag;

    OverlaySettingsPage(Activity activity, Palette style, boolean models, boolean preview, Set<String> expanded, String character) {
        super(activity, style);
        this.models = models; this.preview = preview;
        this.expanded = expanded; this.character = character;
        root = column();
        if (models) renderModels(); else buildFov();
        refresh();
    }
    String character() { return character; }
    void runtime(RuntimeSnapshot snapshot) {
        fovReady = snapshot.ready("betterendfieldnext.camera") && snapshot.number("camera.global_fov_ready") == 1;
        if (models) updateEnabled(); else updateFov();
    }
    void refresh() {
        if (closed || reading || writing || tracking || (!models && preview && !revision.isEmpty())) return;
        reading = true;
        long request = ++sequence;
        if (models) modelCatalog.beginRead(request);
        OverlaySettingsClient.call(activity, models ? "read_models" : "read_fov", null, null, reply -> {
            if (closed || request != sequence) return;
            reading = false;
            if (tracking) return;
            if (reply.getBoolean("ok")) accept(reply);
            else if (models) modelReadFailed(request, reply);
            else { revision = ""; updateEnabled(); updateFov(); }
        });
    }
    private void accept(Bundle reply) {
        if (models) {
            int previous = modelCatalog.version();
            if (!modelCatalog.succeed(sequence, reply.getString("index"), reply.getString("revision", ""))) return;
            revision = modelCatalog.revision(); index = modelCatalog.index(); busy = reply.getBoolean("busy");
            compatibilityMode = reply.getBoolean("compatibility_mode", false);
            if (previous != modelCatalog.version()) renderModels();
            updateEnabled();
        } else {
            revision = reply.getString("revision", ""); busy = reply.getBoolean("busy");
            fovEnabled = reply.getBoolean("enabled");
            fov = (float) Math.max(5, Math.min(150, ModuleSettings.parse(reply.getString("value", "60"), 60)));
            savedFovEnabled = fovEnabled; savedFov = fov;
            updateFov();
        }
    }
    private void modelReadFailed(long request, Bundle reply) {
        int previous = modelCatalog.version();
        if (!modelCatalog.fail(request, reply.getString("error", Text.of("设置桥不可用")))) return;
        revision = modelCatalog.revision();
        if (previous != modelCatalog.version()) renderModels();
        updateEnabled();
    }
    private void save(String method, JSONObject patch) {
        if (preview || writing || revision.isEmpty() || (models && busy)) return;
        ++sequence; reading = false; writing = true;
        if (models) modelCatalog.invalidate(sequence);
        updateEnabled(); if (!models) updateFov();
        OverlaySettingsClient.call(activity, method, revision, patch == null ? null : patch.toString(), reply -> {
            writing = false;
            // A closed tab still rolls a failed FOV preview back to the authoritative module setting.
            if (reply.getBoolean("ok")) {
                if (!models) applyFov(reply.getBoolean("enabled"), (float) ModuleSettings.parse(reply.getString("value", "60"), 60));
                if (!closed) { accept(reply); if (models) renderModels(); }
            } else {
                writing = true;
                if (!models) { fovEnabled = savedFovEnabled; fov = savedFov; applyFov(fovEnabled, fov); updateFov(); }
                else if (!closed) renderModels();
                if (!closed) Toast.makeText(activity, reply.getString("error", Text.of("设置未保存")), Toast.LENGTH_SHORT).show();
                if (models) modelCatalog.beginRead(sequence);
                OverlaySettingsClient.call(activity, models ? "read_models" : "read_fov", null, null, restored -> {
                    writing = false;
                    if (!models && restored.getBoolean("ok")) applyFov(restored.getBoolean("enabled"),
                            (float) ModuleSettings.parse(restored.getString("value", "60"), 60));
                    if (!closed) {
                        if (restored.getBoolean("ok")) { accept(restored); if (models) renderModels(); }
                        else if (models) modelReadFailed(sequence, restored);
                        else { revision = ""; updateEnabled(); updateFov(); }
                    }
                });
            }
        });
    }
    private void modelPatch(String generation, String field, Object value) {
        try { save("edit_models", new JSONObject().put("generation", generation).put(field, value)); }
        catch (Exception error) { fail(error); }
    }
    private void updateEnabled() {
        boolean enabled = !preview && !writing && !busy && !revision.isEmpty();
        for (View view : mutations) { view.setEnabled(enabled); view.setAlpha(enabled ? 1 : 0.4f); }
    }
    private void buildFov() {
        fovSwitch = toggle(Text.of("全局 FOV"));
        root.addView(switchRow(Text.of("全局 FOV"), ControlIcon.EYE, fovSwitch));
        fovSwitch.setOnCheckedChangeListener((button, checked) -> {
            if (updating) return;
            fovEnabled = checked;
            applyFov(fovEnabled, fov);
            if (preview) { updateFov(); return; }
            try { save("edit_fov", new JSONObject().put("enabled", checked)); }
            catch (Exception error) { fail(error); }
        });
        fovLabel = text("", 28, style.accent());
        fovLabel.setGravity(Gravity.CENTER);
        root.addView(fovLabel, stacked(14));
        fovSlider = slider(145, 55);
        fovSlider.setContentDescription(Text.of("全局 FOV"));
        root.addView(fovSlider, height(46));
        bindSlider(fovSlider, progress -> {
            fov = 5 + progress;
            fovLabel.setText(Math.round(fov) + "°");
            dirty = true;
            applyFov(fovEnabled, fov);
        }, this::commitFov);
        LinearLayout choices = row();
        for (int value : new int[]{45, 60, 75, 90, 105}) {
            TextView preset = action(value + "°", () -> {
                fov = value;
                dirty = true;
                applyFov(fovEnabled, fov);
                commitFov();
            });
            preset.setTag(value);
            choices.addView(preset, weighted(presets.size()));
            presets.add(preset);
        }
        root.addView(choices, stacked(6));
        fovStatus = label("");
        root.addView(fovStatus, stacked(4));
        updateFov();
    }

    private void commitFov() {
        if (!dirty) return;
        dirty = false;
        if (preview) { updateFov(); return; }
        try { save("edit_fov", new JSONObject().put("value", fov)); }
        catch (Exception error) { fail(error); }
    }

    private void applyFov(boolean enabled, float value) {
        if (preview || !RuntimeBootstrap.loaded()) return;
        try { NativeCommandBridge.globalFov(enabled, value); }
        catch (RuntimeException | LinkageError error) { android.util.Log.e("BetterEndfieldNext.Overlay", "FOV bridge failed", error); }
    }
    private void updateFov() {
        if (models || fovSwitch == null) return;
        updating = true;
        fovSwitch.setChecked(fovEnabled);
        boolean loaded = RuntimeBootstrap.loaded();
        fovStatus.setText(preview ? Text.of("预览模式") : !loaded ? Text.of("全局 FOV（运行时未加载）")
                : fovReady ? "" : Text.of("全局 FOV（重启后生效）"));
        fovStatus.setVisibility(fovStatus.length() == 0 ? View.GONE : View.VISIBLE);
        boolean editable = preview || (!writing && !revision.isEmpty());
        available(fovSwitch, editable);
        available(fovSlider, editable && fovEnabled);
        for (TextView preset : presets) {
            available(preset, editable && fovEnabled);
            preset.setSelected((int) preset.getTag() == Math.round(fov));
        }
        if (!tracking) fovSlider.setProgress(Math.round(fov) - 5);
        fovLabel.setText(Math.round(fov) + "°");
        updating = false;
    }
    // The card view, simple view and quick controls all arrive on the game
    // main looper. Keep the request across tab changes without retaining an Activity.
    private static boolean probePending;
    static boolean probePending() { return probePending; }
    static void requestProbe(android.content.Context context) {
        boolean queued = false;
        try {
            queued = BemInstalledResources.probeLevel > 0 && RuntimeBootstrap.loaded()
                    && NativeCommandBridge.requestModelSceneProbe();
        } catch (LinkageError ignored) {}
        if (queued) probePending = true;
        Toast.makeText(context, Text.of(queued ? "场景探针已排队" : "场景探针未就绪或正在导出"),
                Toast.LENGTH_SHORT).show();
    }
    static void observeProbe(android.content.Context context, RuntimeSnapshot snapshot) {
        if (!probePending) return;
        String file = snapshot.probeFile();
        if (file.isEmpty() && !snapshot.probeError()) return;
        probePending = false;
        Toast.makeText(context, file.isEmpty() ? Text.of("场景探针导出失败，请检查日志和可用空间")
                : Text.of("已保存场景报告") + "\n" + file, Toast.LENGTH_LONG).show();
    }
    static void copyProbePath(android.content.Context context, String name) {
        if (name.isEmpty() || BemInstalledResources.probeDirectory.isEmpty()) return;
        String path = new java.io.File(BemInstalledResources.probeDirectory, name).getAbsolutePath();
        try {
            android.content.ClipboardManager clipboard = context.getSystemService(android.content.ClipboardManager.class);
            clipboard.setPrimaryClip(android.content.ClipData.newPlainText(Text.of("场景报告路径"), path));
            Toast.makeText(context, Text.of("已复制报告路径"), Toast.LENGTH_SHORT).show();
        } catch (RuntimeException unavailable) {
            new android.app.AlertDialog.Builder(context).setTitle(Text.of("场景报告路径")).setMessage(path)
                    .setPositiveButton(android.R.string.ok, null).show();
        }
    }
    private void renderModels() {
        ++render; mutations.clear(); root.removeAllViews();
        if (!preview && BemInstalledResources.probeLevel > 0) {
            TextView capture = button(Text.of("导出在场角色"));
            root.addView(capture, height(44));
            capture.setOnClickListener(v -> requestProbe(activity));
        }
        if (!modelCatalog.hasCatalog() || modelCatalog.hasError()) {
            root.addView(label(modelCatalog.message()));
            if (modelCatalog.hasError()) addModelReadRetry();
            if (!modelCatalog.hasCatalog()) { updateEnabled(); return; }
        }
        try {
            JSONArray entries = new JSONArray(index); TreeSet<String> characters = new TreeSet<>(); boolean enabled = false;
            String title = Text.of("旧包兼容模式（BEM 1.x）");
            Switch compatibility = toggle(title);
            compatibility.setChecked(compatibilityMode);
            LinearLayout row = row();
            row.addView(text(title, 13, style.ink()), weighted(0));
            row.addView(compatibility);
            root.addView(row);
            mutations.add(compatibility);
            compatibility.setOnCheckedChangeListener((v, checked) -> {
                try { save("edit_model_compatibility", new JSONObject().put("compatibility_mode", checked)); }
                catch (Exception error) { fail(error); }
            });
            for (int i = 0; i < entries.length(); ++i) {
                JSONObject entry = entries.getJSONObject(i); characters.add(BemOptions.targetKey(entry));
                enabled |= entry.optBoolean("enabled", true);
            }
            if (!characters.contains(character)) character = "";
            TextView filter = button(character.isEmpty() ? Text.of("全部模型 ▾") : BemOptions.targetLabel(character) + " ▾"); filter.setSingleLine(true);
            filter.setEllipsize(android.text.TextUtils.TruncateAt.END);
            filter.setOnClickListener(v -> {
                String[] ids = new String[characters.size() + 1]; ids[0] = ""; int i = 1;
                for (String id : characters) ids[i++] = id;
                String[] names = ids.clone(); names[0] = Text.of("全部模型");
                for (int n = 1; n < names.length; ++n) names[n] = BemOptions.targetLabel(ids[n]);
                new android.app.AlertDialog.Builder(activity).setTitle(Text.of("角色或武器筛选")).setItems(names, (dialog, which) -> {
                    character = ids[which]; renderModels();
                }).show();
            });
            TextView disable = button(Text.of("关闭全部"));
            root.addView(strip(filter, disable));
            disable.setOnClickListener(v -> save("disable_models", null));
            if (enabled) mutations.add(disable); else { disable.setEnabled(false); disable.setAlpha(0.4f); }
            if (entries.length() == 0) root.addView(label(Text.of("无已安装模型")));
            for (int i = 0; i < entries.length(); ++i) {
                JSONObject entry = entries.getJSONObject(i);
                if (!character.isEmpty() && !character.equals(BemOptions.targetKey(entry))) continue;
                addModel(entry);
            }
            updateEnabled();
        } catch (Exception error) {
            modelCatalog.fail(sequence, Text.of("模型列表格式不可用")); revision = modelCatalog.revision();
            root.addView(label(modelCatalog.message())); addModelReadRetry(); updateEnabled();
        }
    }
    private void addModelReadRetry() {
        TextView retry = button(Text.of("重试读取")); root.addView(retry, height(44));
        retry.setOnClickListener(v -> refresh());
    }
    private void addModel(JSONObject entry) throws Exception {
        String generation = entry.getString("generation"); final int version = render;
        LinearLayout card = column(); card.setPadding(dp(10), dp(8), dp(10), dp(8)); card.setBackground(background());
        LinearLayout.LayoutParams space = new LinearLayout.LayoutParams(-1, -2); space.topMargin = dp(10); root.addView(card, space);
        card.addView(label(entry.getString("name")));
        if (entry.optBoolean("global_scope")) card.addView(label(Text.of("全局修改")));
        Switch enabled = toggle(entry.getString("name"));
        enabled.setChecked(entry.optBoolean("enabled", true));
        LinearLayout control = row();
        control.addView(text(BemOptions.targetLabel(BemOptions.targetKey(entry)), 13, style.muted()), weighted(0));
        control.addView(enabled);
        card.addView(control); mutations.add(enabled);
        enabled.setOnCheckedChangeListener((v, checked) -> {
            if (version!=render) return;
            if (checked && entry.optBoolean("global_scope")) {
                new android.app.AlertDialog.Builder(activity).setTitle(Text.of("启用全局修改"))
                        .setMessage(Text.of("此模型的修改可能影响其他角色或共用资源。")+"\n"+entry.optString("name"))
                        .setPositiveButton(Text.of("启用"),(dialog,which)->{
                            if (version==render) modelPatch(generation,"enabled",true);
                        })
                        .setNegativeButton(android.R.string.cancel,(dialog,which)->renderModels())
                        .setOnCancelListener(dialog->renderModels()).show();
            } else modelPatch(generation,"enabled",checked);
        });
        TextView details = button(expanded.contains(generation) ? Text.of("收起详细选项 ▴") : Text.of("详细选项 ▾")); card.addView(details, height(44));
        details.setOnClickListener(v -> {
            if (!expanded.remove(generation)) expanded.add(generation); renderModels();
        });
        if (!expanded.contains(generation)) return;
        if (!BemOptions.usesOptions(entry)) {
            JSONArray apps = entry.getJSONArray("appearances"); String[] ids = new String[apps.length()];
            for (int i = 0; i < ids.length; ++i) ids[i] = apps.getString(i);
            choice(card, Text.of("外观"), ids, ids, entry.optString("selected_appearance", entry.getString("default_appearance")),
                    value -> { if (version == render) modelPatch(generation, "appearance", value); });
            return;
        }
        LinkedHashMap<String, String> options = BemOptions.parse(entry, entry.optString("selected_options", entry.getString("default_options")));
        Map<String, String> effective = BemOptions.effective(entry, options);
        JSONArray groups = entry.getJSONArray("option_groups");
        for (int i = 0; i < groups.length(); ++i) {
            JSONObject group = groups.getJSONObject(i); String id = group.getString("id");
            if (!effective.containsKey(id)) continue;
            JSONArray choices = group.getJSONArray("choices"); String[] ids = new String[choices.length()], labels = ids.clone();
            for (int j = 0; j < ids.length; ++j) { ids[j] = choices.getJSONObject(j).getString("id"); labels[j] = choices.getJSONObject(j).getString("name"); }
            choice(card, group.getString("name"), ids, labels, options.get(id), value -> {
                if (version != render) return;
                LinkedHashMap<String, String> next = new LinkedHashMap<>(options); next.put(id, value);
                try { BemOptions.parse(entry, BemOptions.encode(next)); modelPatch(generation, "options", BemOptions.encode(next)); }
                catch (Exception error) { fail(error); }
            });
        }
        JSONArray parameters = BemParameters.groups(entry);
        LinkedHashMap<String, Integer> values = BemParameters.parse(entry, entry.optString("selected_parameters", entry.optString("default_parameters", "")));
        for (int i = 0; i < parameters.length(); ++i) {
            JSONObject parameter = parameters.getJSONObject(i); if (!BemParameters.available(entry, parameter, options)) continue;
            String id = parameter.getString("id"), name = parameter.getString("name");
            int min = BemParameters.tick(parameter, "min"), max = BemParameters.tick(parameter, "max"), step = BemParameters.tick(parameter, "step");
            TextView title = label(name + "  " + values.get(id) / 1000.0); card.addView(title);
            SeekBar slider = slider((max - min) / step, (values.get(id) - min) / step); mutations.add(slider); card.addView(slider, height(48));
            slider.setContentDescription(name);
            final boolean[] changed = {false};
            bindSlider(slider, progress -> {
                if (version != render) return;
                values.put(id, min + progress * step); title.setText(name + "  " + values.get(id) / 1000.0); changed[0] = true;
            }, () -> {
                if (version == render && changed[0]) { changed[0] = false; modelPatch(generation, "parameters", BemParameters.encode(values)); }
            });
        }
        if (parameters.length() > 0) {
            TextView reset = button(Text.of("作者默认值")); card.addView(reset, height(44)); mutations.add(reset);
            reset.setOnClickListener(v -> { if (version == render) modelPatch(generation, "parameters", entry.optString("default_parameters", "")); });
        }
        JSONArray drivers = entry.optJSONArray("drivers");
        if (drivers != null && drivers.length() > 0) {
            card.addView(label(Text.of("动效")));
            for (int i = 0; i < drivers.length(); ++i) {
                JSONObject driver = drivers.getJSONObject(i);
                String id = driver.getString("id");
                String name = driver.optString("name", id);
                boolean defaultPlaying = driver.optBoolean("default_playing", false);
                boolean once = "once".equals(driver.optString("playback", "loop"));
                String key = generation + ":" + id;
                int state = driverStates.computeIfAbsent(key, k -> defaultPlaying ? 1 : 0);
                int speed = driverSpeedStates.computeIfAbsent(key, k -> 1000);

                TextView title = label(name + " · " + stateLabel(state, once));
                card.addView(title);

                LinearLayout buttons = new LinearLayout(activity);
                buttons.setOrientation(LinearLayout.HORIZONTAL);
                TextView start = button(state == 3 ? Text.of("重播") : Text.of("开始"));
                TextView pause = button(state == 2 ? Text.of("继续") : Text.of("暂停"));
                TextView stop = button(Text.of("停止"));
                buttons.addView(start, weight(1));
                buttons.addView(pause, weight(1));
                buttons.addView(stop, weight(1));
                card.addView(buttons);
                mutations.add(start); mutations.add(pause); mutations.add(stop);

                start.setOnClickListener(v -> {
                    if (version != render) return;
                    if (!sendDriver(generation, id, 1, 0)) return;
                    driverStates.put(key, 1);
                    pause.setText(Text.of("暂停"));
                    title.setText(name + " · " + stateLabel(1, once));
                });
                pause.setOnClickListener(v -> {
                    if (version != render) return;
                    int next = driverStates.get(key) == 2 ? 1 : 2;
                    if (!sendDriver(generation, id, next, 0)) return;
                    driverStates.put(key, next);
                    pause.setText(next == 2 ? Text.of("继续") : Text.of("暂停"));
                    title.setText(name + " · " + stateLabel(next, once));
                });
                stop.setOnClickListener(v -> {
                    if (version != render) return;
                    if (!sendDriver(generation, id, 0, 0)) return;
                    driverStates.put(key, 0);
                    pause.setText(Text.of("暂停"));
                    title.setText(name + " · " + stateLabel(0, once));
                });

                final int minSpeed = 250, maxSpeed = 4000, stepSpeed = 50;
                TextView speedTitle = label(Text.of("速度  ") + String.format(java.util.Locale.ROOT, "%.2fx", speed / 1000.0));
                card.addView(speedTitle);

                SeekBar speedSlider = slider((maxSpeed - minSpeed) / stepSpeed, (speed - minSpeed) / stepSpeed);
                mutations.add(speedSlider);
                card.addView(speedSlider, height(48));
                speedSlider.setContentDescription(name + Text.of(" 速度"));

                final boolean[] speedChanged = {false};
                bindSlider(speedSlider, progress -> {
                    if (version != render) return;
                    int curSpeed = minSpeed + progress * stepSpeed;
                    driverSpeedStates.put(key, curSpeed);
                    speedTitle.setText(Text.of("速度  ") + String.format(java.util.Locale.ROOT, "%.2fx", curSpeed / 1000.0));
                    speedChanged[0] = true;
                }, () -> {
                    if (version == render && speedChanged[0]) {
                        speedChanged[0] = false;
                        sendDriver(generation, id, -1, driverSpeedStates.get(key));
                    }
                });
            }
        }
    }
    private static String stateLabel(int state, boolean once) {
        if (state == 1) return Text.of("播放中");
        if (state == 2) return Text.of("已暂停");
        return once ? Text.of("已停止 / 结束") : Text.of("已停止");
    }
    private boolean sendDriver(String generation, String id, int state, int speed) {
        if (preview || closed || !RuntimeBootstrap.loaded()) return false;
        try {
            if (NativeCommandBridge.modelDrivers(generation, id, state, speed) != null) return true;
        } catch (RuntimeException | LinkageError ignored) { }
        Toast.makeText(activity, Text.of("当前模型动效不可用"), Toast.LENGTH_SHORT).show();
        return false;
    }
    private static LinearLayout.LayoutParams weight(float value) {
        return new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, value);
    }
    private void choice(LinearLayout parent, String title, String[] ids, String[] names, String selected, java.util.function.Consumer<String> changed) {
        int active = 0; for (int i = 0; i < ids.length; ++i) if (ids[i].equals(selected)) active = i;
        TextView view = button(title + " · " + (names.length == 0 ? "—" : names[active]) + " ▾"); parent.addView(view, height(48)); mutations.add(view);
        final int version = render;
        view.setOnClickListener(v -> new android.app.AlertDialog.Builder(activity).setTitle(title).setItems(names, (dialog, which) -> {
            if (version == render && !writing && !closed && !ids[which].equals(selected)) changed.accept(ids[which]);
        }).show());
    }
    private void bindSlider(SeekBar slider, IntConsumer changed, Runnable save) {
        slider.setOnSeekBarChangeListener(new SeekBar.OnSeekBarChangeListener() {
            @Override public void onProgressChanged(SeekBar bar, int progress, boolean fromUser) {
                if (!fromUser || updating) return; changed.accept(progress); if (!tracking) save.run();
            }
            @Override public void onStartTrackingTouch(SeekBar bar) {
                tracking = true; finishDrag = save; bar.getParent().requestDisallowInterceptTouchEvent(true);
            }
            @Override public void onStopTrackingTouch(SeekBar bar) {
                tracking = false; finishDrag = null; bar.getParent().requestDisallowInterceptTouchEvent(false); save.run();
            }
        });
        slider.setOnTouchListener((view, event) -> {
            if (event.getActionMasked() == MotionEvent.ACTION_CANCEL) finishGesture(); return false;
        });
    }
    void finishGesture() {
        Runnable save = finishDrag; finishDrag = null; tracking = false;
        root.requestDisallowInterceptTouchEvent(false); if (save != null) save.run();
    }
    void close() { finishGesture(); closed = true; }
    private void fail(Exception error) { Toast.makeText(activity, error.getMessage(), Toast.LENGTH_SHORT).show(); }
    private TextView label(String value) {
        TextView label = text(value, 13, style.accent());
        label.setPadding(0, dp(8), 0, dp(8));
        return label;
    }
    private TextView button(String value) {
        TextView button = smallButton(value);
        button.setGravity(Gravity.CENTER_VERTICAL);
        button.setPadding(dp(8), dp(4), dp(8), dp(4));
        return button;
    }
    private GradientDrawable background() { return surface(style.tile(), style.radius(), style.line()); }
    private SeekBar slider(int max, int value) {
        SeekBar bar = new SeekBar(activity);
        bar.setMax(max); bar.setProgress(value);
        styleSlider(bar);
        return bar;
    }
}
