package dev.betterendfield.next;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.Intent;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.widget.EditText;

import androidx.compose.ui.platform.ComposeView;

import org.json.JSONArray;
import org.json.JSONObject;

import java.io.IOException;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.Collections;
import java.util.HashMap;
import java.util.HashSet;
import java.util.LinkedHashMap;
import java.util.LinkedHashSet;
import java.util.List;
import java.util.Map;
import java.util.Set;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

import dev.betterendfield.next.ui.BemAction;
import dev.betterendfield.next.ui.BemActionItem;
import dev.betterendfield.next.ui.BemActions;
import dev.betterendfield.next.ui.BemCaption;
import dev.betterendfield.next.ui.BemChoice;
import dev.betterendfield.next.ui.BemGap;
import dev.betterendfield.next.ui.BemPick;
import dev.betterendfield.next.ui.BemRow;
import dev.betterendfield.next.ui.BemRule;
import dev.betterendfield.next.ui.BemSettings;
import dev.betterendfield.next.ui.BemSettingsState;
import dev.betterendfield.next.ui.BemText;

/** Native editor; the preview Activity is created exclusively by an explicit action. */
public final class BemComposeActivity extends ModuleActivity {
    private final ExecutorService worker = Executors.newSingleThreadExecutor();
    private final Set<String> sources = new LinkedHashSet<>(), expanded = new HashSet<>(),
            selected = new HashSet<>();
    private final BemSettingsState rows = new BemSettingsState();
    private final Handler handler = new Handler(Looper.getMainLooper());
    private BemComposeSession session;
    private BemComposeState compose;
    private String status = "";
    private String installerStatus = "";
    private boolean installerBusy;
    private boolean busy, closed;
    private final Runnable refresh = new Runnable() {
        @Override public void run() {
            if (closed) return;
            // The installer runs outside this page, so its state is polled here.
            if (!installerStatus.equals(BemInstaller.status)
                    || installerBusy != BemInstaller.busy) {
                installerStatus = BemInstaller.status;
                installerBusy = BemInstaller.busy;
                render();
            }
            handler.postDelayed(this, 500);
        }
    };

    static void open(Activity activity) {
        activity.startActivity(new Intent(activity, BemComposeActivity.class));
    }

    @Override public void onCreate(Bundle saved) {
        super.onCreate(saved);
        installerStatus = BemInstaller.status;
        installerBusy = BemInstaller.busy;

        ComposeView view = new ComposeView(this);
        BemSettings.bind(view, Text.of("外观组合"), Text.of("‹"), this::finish, rows, true);
        setContentView(view);

        try {
            session = saved != null && saved.containsKey("session")
                    ? BemComposeSession.open(this, saved.getString("session"))
                    : BemComposeSession.create(this);
            if (saved != null) {
                Collections.addAll(sources, saved.getStringArray("sources") == null
                        ? new String[0] : saved.getStringArray("sources"));
                Collections.addAll(expanded, saved.getStringArray("expanded") == null
                        ? new String[0] : saved.getStringArray("expanded"));
            }
            if (session.file("plan.json").isFile())
                compose = new BemComposeState(session.read("plan.json"), session.read("choices.json"));
            render();
        } catch (Exception error) { error(error); }
    }

    @Override protected void onResume() {
        super.onResume();
        handler.removeCallbacks(refresh);
        handler.post(refresh);
        if (session != null && compose != null) {
            try {
                compose = new BemComposeState(session.read("plan.json"), session.read("choices.json"));
                render();
            } catch (Exception error) { error(error); }
        }
    }

    @Override protected void onPause() { handler.removeCallbacks(refresh); super.onPause(); }

    @Override protected void onSaveInstanceState(Bundle out) {
        super.onSaveInstanceState(out);
        if (session != null) out.putString("session", session.id());
        out.putStringArray("sources", sources.toArray(new String[0]));
        out.putStringArray("expanded", expanded.toArray(new String[0]));
    }

    private void error(Throwable failure) {
        status = Text.of("操作失败：") + (failure.getMessage() == null
                ? failure.getClass().getSimpleName() : failure.getMessage());
    }

    private void persist() {
        try { session.write("choices.json", compose.choices); }
        catch (Exception failure) { error(failure); }
        render();
    }

    private boolean blocked() { return busy || BemInstaller.busy; }

    private void render() {
        List<BemRow> list = new ArrayList<>();
        List<BemActionItem> top = new ArrayList<>();
        top.add(new BemActionItem(Text.of("选择来源"), true, this::chooseSources));
        if (compose != null) {
            top.add(new BemActionItem(Text.of("重新分析"), false, () -> analyze(null)));
            top.add(new BemActionItem(Text.of("预览"), false, () -> preview(null)));
        }
        list.add(new BemActions("top", top));
        if (installerBusy) {
            list.add(new BemText("installer", installerStatus));
            list.add(new BemAction("cancel", Text.of("取消"), false, BemInstaller::cancel));
        }
        if (!status.isEmpty()) list.add(new BemText("status", status));
        if (compose == null) {
            list.add(new BemText("hint", Text.of("选择至少两个已安装的包")));
            rows.submit(list);
            return;
        }

        list.add(new BemText("version", "BEM " + compose.plan.optInt("bem_major",1) + "." + compose.plan.optInt("bem_minor")
                + " · " + compose.plan.optString("package_version")));
        for (JSONObject group : compose.groups()) renderGroup(list, group);
        renderSourceOptions(list);
        list.add(new BemText("overlap", Text.of("重叠部分会同时绘制；不会自动裁剪或消除穿模。")));
        list.add(new BemAction("install", Text.of("生成并安装组合"), true,
                () -> { if (!blocked()) BemInstaller.installComposition(this, session); }));
        rows.submit(list);
    }

    private void chooseSources() {
        if (blocked()) { status = Text.of("正在处理"); render(); return; }
        List<JSONObject> entries = BemComposeState.objects(BemInstaller.index(this));
        String[] names = new String[entries.size()];
        boolean[] checked = new boolean[names.length];
        for (int i = 0; i < names.length; i++) {
            JSONObject entry = entries.get(i);
            names[i] = entry.optString("name");
            checked[i] = sources.contains(entry.optString("generation"));
        }
        new AlertDialog.Builder(this).setTitle(Text.of("选择来源"))
                .setMultiChoiceItems(names, checked, (d, which, value) -> checked[which] = value)
                .setNegativeButton(Text.of("取消"), null)
                .setPositiveButton(Text.of("分析组合"), (d, w) -> {
                    sources.clear();
                    for (int i = 0; i < checked.length; i++)
                        if (checked[i]) sources.add(entries.get(i).optString("generation"));
                    if (sources.size() < 2 || sources.size() > 16) {
                        status = Text.of("请选择 2 至 16 个来源包");
                        render();
                        return;
                    }
                    EditText name = new EditText(this);
                    name.setSingleLine(true);
                    name.setText(Text.of("我的外观组合"));
                    new AlertDialog.Builder(this).setTitle(Text.of("组合名称")).setView(name)
                            .setNegativeButton(Text.of("取消"), null)
                            .setPositiveButton(Text.of("分析组合"), (dialog, which) ->
                                    analyze(name.getText().toString().trim())).show();
                }).show();
    }

    private void analyze(String name) {
        if (blocked()) return;
        if (name != null && name.isEmpty()) { status = Text.of("组合名称不能为空"); render(); return; }
        busy = true;
        status = Text.of("正在分析组合…");
        render();
        worker.execute(() -> {
            try {
                JSONObject request;
                if (name == null) request = session.read("request.json");
                else {
                    JSONArray inputs = new JSONArray(), index = BemInstaller.index(this);
                    for (String generation : sources) {
                        JSONObject found = null;
                        for (JSONObject entry : BemComposeState.objects(index))
                            if (generation.equals(entry.optString("generation"))) found = entry;
                        if (found == null) throw new IOException(Text.of("源包已更新，请重新打开预览。"));
                        String selection = BemOptions.usesOptions(found)
                                ? found.optString("selected_options", found.optString("default_options"))
                                : found.optString("selected_appearance", found.optString("default_appearance"));
                        inputs.put(new JSONObject()
                                .put("path", BemComposeSession.installed(this, generation).getAbsolutePath())
                                .put("selection", selection).put("parameters", ""));
                    }
                    request = new JSONObject().put("schema", 1).put("platform", "android-arm64")
                            .put("project_id", "compose." + session.id()).put("name", name)
                            .put("author", "BEM Composer").put("version", "auto").put("sources", inputs);
                }
                session.write("request.json", request);
                session.analyze();
                BemComposeState next = new BemComposeState(session.read("plan.json"), session.read("choices.json"));
                runOnUiThread(() -> {
                    if (closed) return;
                    compose = next;
                    selected.clear();
                    expanded.clear();
                    status = Text.of("分析完成");
                    busy = false;
                    render();
                });
            } catch (Exception failure) {
                runOnUiThread(() -> { if (!closed) { busy = false; error(failure); render(); } });
            }
        });
    }

    private void renderGroup(List<BemRow> list, JSONObject group) {
        String parent = group.optString("id");
        list.add(new BemGap("gap:" + parent, 14));
        list.add(new BemRule("rule:" + parent, true));
        String heading = group.optString("display_name")
                + (group.optString("resource_name").isEmpty() ? "" : " · " + group.optString("resource_name"));
        list.add(new BemCaption("heading:" + parent, heading));

        List<JSONObject> candidates = BemComposeState.objects(group.optJSONArray("candidates"));
        String value = compose.choice(group), current = value;
        for (JSONObject candidate : candidates)
            if (value.equals(candidate.optString("id"))) current = candidate.optString("name");
        list.add(new BemChoice("choice:" + parent, Text.of("当前选择"), localChoice(value, current), () -> {
            if (blocked()) return;
            String[] options = new String[candidates.size()];
            for (int i = 0; i < options.length; i++)
                options[i] = localChoice(candidates.get(i).optString("id"), candidates.get(i).optString("name"));
            new AlertDialog.Builder(this).setTitle(heading).setItems(options, (d, w) -> {
                try {
                    compose.choices.put(parent, candidates.get(w).getString("id"));
                    persist();
                } catch (Exception failure) { error(failure); render(); }
            }).show();
        }));

        List<JSONObject> segments = BemComposeState.objects(group.optJSONArray("segments"));
        if (segments.isEmpty()) return;
        boolean hasBody = segments.stream().anyMatch(s -> s.has("body_region"));
        if (hasBody) renderBody(list, group, segments);

        List<BemActionItem> tools = new ArrayList<>();
        tools.add(new BemActionItem(expanded.contains(parent) ? Text.of("收起细分") : Text.of("展开细分"),
                false, () -> { if (!expanded.add(parent)) expanded.remove(parent); render(); }));
        if (hasBody) tools.add(new BemActionItem(Text.of("分区预览"), false, () -> preview(null)));
        list.add(new BemActions("tools:" + parent, tools));
        if (!expanded.contains(parent)) return;

        list.add(new BemActions("bulk:" + parent, Arrays.asList(
                new BemActionItem(Text.of("启用所选"), false, () -> set(group, selectedSegments(segments), true)),
                new BemActionItem(Text.of("停用所选"), false, () -> set(group, selectedSegments(segments), false)),
                new BemActionItem(Text.of("高亮所选"), false, () -> highlight(group, selectedSegments(segments))))));

        String source = "";
        for (List<JSONObject> members : compose.bundles(group).values()) {
            JSONObject first = members.get(0);
            if (!source.equals(first.optString("source_id"))) {
                source = first.optString("source_id");
                list.add(new BemCaption("source:" + parent + source, first.optString("source_name")));
                List<String> shared = new ArrayList<>();
                for (JSONObject binding : BemComposeState.objects(first.optJSONArray("shared_option_bindings")))
                    shared.add(binding.optString("name"));
                if (!shared.isEmpty()) list.add(new BemText("shared:" + parent + source,
                        Text.of("共用选项：") + String.join(" / ", shared)));
            }
            renderRecord(list, group, members, compose.label(first));
            if (members.size() > 1) {
                String key = parent + "|" + first.optString("id");
                list.add(new BemChoice("records:" + key, Text.of("绘制记录"),
                        expanded.contains(key) ? Text.of("收起 ▴") : Text.of("展开 ▾"), () -> {
                            if (!expanded.add(key)) expanded.remove(key);
                            render();
                        }));
                if (expanded.contains(key)) for (JSONObject segment : members)
                    renderRecord(list, group, Collections.singletonList(segment),
                            Text.of("绘制段 ") + (segment.optInt("draw") + 1) + " · "
                                    + segment.optString("material_name"));
            }
        }
    }

    private String localChoice(String id, String name) {
        return switch (id) {
            case "original" -> Text.of("保留原版 / 不加入");
            case "split" -> Text.of("自定义分段");
            default -> name;
        };
    }

    private List<JSONObject> selectedSegments(List<JSONObject> segments) {
        List<JSONObject> result = new ArrayList<>();
        for (JSONObject segment : segments)
            if (selected.contains(segment.optString("id")) && compose.triangles(segment) > 0) result.add(segment);
        return result;
    }

    private void renderRecord(List<BemRow> list, JSONObject group, List<JSONObject> members, String name) {
        int count = members.stream().mapToInt(compose::triangles).sum();
        boolean all = members.stream().filter(s -> compose.triangles(s) > 0)
                .allMatch(s -> compose.enabled(group, s));
        boolean any = members.stream().filter(s -> compose.triangles(s) > 0)
                .anyMatch(s -> compose.enabled(group, s));
        boolean ticked = members.stream().allMatch(s -> selected.contains(s.optString("id")));
        String id = "record:" + group.optString("id") + ":" + members.get(0).optString("id") + ":" + count;
        list.add(new BemPick(id, name,
                count + Text.of(" 个三角形") + " · "
                        + Text.of(count == 0 ? "未提供" : all ? "已启用" : any ? "部分启用" : "已停用"),
                ticked, count > 0, all ? Text.of("停用") : Text.of("启用"),
                on -> {
                    for (JSONObject segment : members) {
                        String segmentId = segment.optString("id");
                        if (on) selected.add(segmentId); else selected.remove(segmentId);
                    }
                    render();
                },
                () -> set(group, members, !all)));
    }

    private void set(JSONObject group, List<JSONObject> targets, boolean value) {
        if (targets.isEmpty()) { status = Text.of("请先选择绘制段"); render(); return; }
        try { compose.setEnabled(group, targets, value); persist(); }
        catch (Exception failure) { error(failure); render(); }
    }

    private void renderBody(List<BemRow> list, JSONObject group, List<JSONObject> segments) {
        String parent = group.optString("id");
        for (String region : new String[]{"neck", "head", "torso", "pelvis", "left_arm", "right_arm",
                "left_leg", "right_leg", "unclassified"}) {
            List<JSONObject> present = new ArrayList<>();
            for (JSONObject segment : segments)
                if (region.equals(segment.optString("body_region")) && compose.triangles(segment) > 0)
                    present.add(segment);
            Set<String> active = new LinkedHashSet<>();
            for (JSONObject segment : present) if (compose.enabled(group, segment)) active.add(segment.optString("source_name"));
            String text = present.isEmpty() ? Text.of("未提供")
                    : active.isEmpty() ? Text.of("不启用") : String.join(" + ", active);
            list.add(new BemChoice("body:" + parent + region, BemComposeSession.bodyName(region), text, () -> {
                if (blocked() || present.isEmpty()) return;
                LinkedHashMap<String, List<JSONObject>> options = new LinkedHashMap<>();
                for (JSONObject segment : present)
                    options.computeIfAbsent(segment.optString("source_name"), k -> new ArrayList<>()).add(segment);
                List<String> names = new ArrayList<>(options.keySet());
                names.add(0, Text.of("不启用"));
                new AlertDialog.Builder(this).setTitle(BemComposeSession.bodyName(region))
                        .setItems(names.toArray(new String[0]), (d, w) -> {
                            try {
                                compose.setEnabled(group, present, false);
                                if (w > 0) compose.setEnabled(group, options.get(names.get(w)), true);
                                persist();
                            } catch (Exception failure) { error(failure); render(); }
                        }).show();
            }));
        }
    }

    private void renderSourceOptions(List<BemRow> list) {
        JSONArray projects = compose.plan.optJSONArray("projects");
        if (projects == null) sourceOptions(list, compose.plan, "");
        else for (JSONObject project : BemComposeState.objects(projects))
            sourceOptions(list, project.optJSONObject("plan"), project.optString("id") + ".");
    }

    private void sourceOptions(List<BemRow> list, JSONObject plan, String prefix) {
        for (JSONObject source : BemComposeState.objects(plan.optJSONArray("source_options"))) {
            String expandKey = prefix + "source" + source.optInt("source_index");
            list.add(new BemChoice("source:" + expandKey, source.optString("name"),
                    expanded.contains(expandKey) ? Text.of("收起 ▴") : Text.of("切换选项 ▾"), () -> {
                        if (!expanded.add(expandKey)) expanded.remove(expandKey);
                        render();
                    }));
            if (!expanded.contains(expandKey)) continue;
            List<JSONObject> groups = BemComposeState.objects(source.optJSONArray("groups"));
            Map<String, String> active = new HashMap<>();
            for (int i = 0; i < groups.size(); i++)
                active.put(groups.get(i).optString("id"), compose.choices.optString(
                        prefix + "s" + source.optInt("source_index") + ".g" + i,
                        groups.get(i).optString("default")));
            for (int i = 0; i < groups.size(); i++) {
                JSONObject group = groups.get(i);
                String id = prefix + "s" + source.optInt("source_index") + ".g" + i;
                List<JSONObject> options = BemComposeState.objects(group.optJSONArray("choices"));
                String choice = active.get(group.optString("id")), current = choice;
                for (JSONObject option : options)
                    if (choice.equals(option.optString("id"))) current = option.optString("name");
                boolean available;
                try { available = BemOptions.test(group.opt("available_when"), active); }
                catch (Exception unavailable) { available = false; }
                final boolean usable = available;
                list.add(new BemChoice("option:" + id, group.optString("name"), current, () -> {
                    if (blocked()) return;
                    if (!usable) { status = Text.of("该选项当前不可用"); render(); return; }
                    String[] labels = new String[options.size()];
                    for (int n = 0; n < labels.length; n++) labels[n] = options.get(n).optString("name");
                    new AlertDialog.Builder(this).setTitle(group.optString("name"))
                            .setItems(labels, (d, w) -> {
                                try {
                                    compose.choices.put(id, options.get(w).getString("id"));
                                    persist();
                                } catch (Exception failure) { error(failure); render(); }
                            }).show();
                }));
            }
        }
    }

    private void highlight(JSONObject group, List<JSONObject> segments) {
        if (segments.isEmpty()) { status = Text.of("请先选择绘制段"); render(); return; }
        Set<String> layouts = new HashSet<>();
        for (JSONObject segment : segments) layouts.add(segment.optJSONObject("layout").toString());
        if (layouts.size() > 1) { status = Text.of("所选段的顶点布局不兼容，请分别查看"); render(); return; }
        try {
            JSONArray keys = new JSONArray();
            for (JSONObject segment : segments) keys.put(segment.optString("preview_key"));
            JSONObject inspect = new JSONObject()
                    .put("choices", compose.inspection(group, segments)).put("keys", keys);
            preview(inspect);
        } catch (Exception failure) { error(failure); render(); }
    }

    private void preview(JSONObject inspect) {
        try {
            session.write("inspection.json", inspect == null ? new JSONObject() : inspect);
            BemPreviewActivity.openComposition(this, session.id());
        } catch (Exception failure) { error(failure); render(); }
    }

    @Override protected void onDestroy() {
        closed = true;
        handler.removeCallbacks(refresh);
        worker.shutdown();
        super.onDestroy();
    }
}
