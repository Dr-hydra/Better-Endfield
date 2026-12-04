package dev.betterendfield.next;

import android.app.AlertDialog;
import android.content.Intent;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;

import androidx.compose.ui.platform.ComposeView;

import java.util.ArrayList;
import java.util.Arrays;
import java.util.List;

import dev.betterendfield.next.ui.BemAction;
import dev.betterendfield.next.ui.BemActionItem;
import dev.betterendfield.next.ui.BemActions;
import dev.betterendfield.next.ui.BemCaption;
import dev.betterendfield.next.ui.BemChoice;
import dev.betterendfield.next.ui.BemField;
import dev.betterendfield.next.ui.BemInput;
import dev.betterendfield.next.ui.BemRow;
import dev.betterendfield.next.ui.BemSettings;
import dev.betterendfield.next.ui.BemSettingsState;
import dev.betterendfield.next.ui.BemText;

/** Review cached sources and explicitly confirm an immutable work installation. */
public final class MmdImportActivity extends ModuleActivity {
    private static final int ARCHIVE = 71, DIRECTORY = 72, FILE = 73;
    private final Handler handler = new Handler(Looper.getMainLooper());
    private final BemSettingsState state = new BemSettingsState();
    private final BemField nameField = new BemField("");
    private MmdImportSession session;
    private int rendered = -1;
    private String pendingSlot;
    private Bundle restored;
    private String signature = "";
    private final Runnable poll = new Runnable() {
        @Override public void run() {
            if (session.installed) { session.dispose(); finish(); return; }
            // Rebuild only when something the page shows has changed; a rebuild
            // every tick would fight the text field and the dialogs.
            String next = signature();
            if (!next.equals(signature)) { signature = next; render(); }
            handler.postDelayed(this, 250);
        }
    };

    @Override protected void onCreate(Bundle state) {
        super.onCreate(state);
        restored = state;
        session = MmdImportSession.open(getApplicationContext(), state == null ? null : state.getString("session"));
        pendingSlot = state == null ? null : state.getString("pendingSlot");

        ComposeView view = new ComposeView(this);
        BemSettings.bind(view, Text.of("导入 MMD"), Text.of("‹"), () -> {
            session.cancel();
            finish();
        }, this.state, true);
        setContentView(view);
        signature = signature();
        render();
    }

    private String signature() {
        return session.revision + "|" + session.selected + "|" + session.status + "|"
                + session.busy + "|" + MmdInstaller.busy + "|" + session.cancelled + "|"
                + (session.plan == null ? -1 : session.plan.works.size());
    }

    private boolean available() {
        return !session.busy && !MmdInstaller.busy && !session.cancelled;
    }

    private void pick(int request) {
        if (!available()) return;
        Intent intent;
        if (request == DIRECTORY) intent = new Intent(Intent.ACTION_OPEN_DOCUMENT_TREE);
        else {
            intent = new Intent(Intent.ACTION_OPEN_DOCUMENT).addCategory(Intent.CATEGORY_OPENABLE).setType("*/*");
            if (request == ARCHIVE) intent.putExtra(Intent.EXTRA_MIME_TYPES, new String[]{"application/zip", "application/x-zip-compressed", "application/x-7z-compressed", "application/octet-stream"});
            // VMD providers use inconsistent MIME types; inspect the copied bytes instead.
        }
        intent.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION | Intent.FLAG_GRANT_PERSISTABLE_URI_PERMISSION);
        try { startActivityForResult(intent, request); }
        catch (android.content.ActivityNotFoundException error) { session.status = Text.of("文件选择器不可用"); }
    }

    private void chooseSlot(String slot) {
        if (!available()) return;
        List<MmdImportPlan.Asset> candidates = new ArrayList<>();
        if (session.plan != null) for (MmdImportPlan.Asset asset : session.plan.assets) if (asset.supports(slot)) candidates.add(asset);
        String[] labels = new String[candidates.size() + 1];
        labels[0] = Text.of("选择外部文件");
        for (int i = 0; i < candidates.size(); i++) labels[i + 1] = candidates.get(i).label();
        new AlertDialog.Builder(this).setTitle(slotLabel(slot)).setItems(labels, (dialog, index) -> {
            if (!available()) return;
            if (index == 0) { pendingSlot = slot; pick(FILE); }
            else { current().slots.put(slot, candidates.get(index - 1).path); render(); }
        }).setNegativeButton(Text.of("取消"), null).show();
    }

    private void chooseWork() {
        if (session.plan == null || session.plan.works.size() < 2) return;
        String[] names = new String[session.plan.works.size()];
        for (int i = 0; i < names.length; i++) names[i] = session.plan.works.get(i).name;
        new AlertDialog.Builder(this).setTitle(Text.of("作品"))
                .setSingleChoiceItems(names, session.selected, (dialog, which) -> {
                    dialog.dismiss();
                    if (!available() || which == session.selected) return;
                    session.selected = which;
                    render();
                })
                .setNegativeButton(Text.of("取消"), null).show();
    }

    @Override protected void onActivityResult(int request, int result, Intent data) {
        super.onActivityResult(request, result, data);
        if (result != RESULT_OK || data == null || data.getData() == null) return;
        if (request != ARCHIVE && request != DIRECTORY && request != FILE) return;
        String slot = request == FILE ? pendingSlot : null;
        if (request == FILE && slot == null) { session.status = Text.of("请重新选择文件"); return; }
        session.prepare(this, data.getData(), data.getFlags(), request == DIRECTORY, slot);
        pendingSlot = null;
    }

    private void render() {
        List<BemRow> rows = new ArrayList<>();
        rows.add(new BemActions("pick", Arrays.asList(
                new BemActionItem(Text.of("选择 ZIP / 7z"), true, () -> pick(ARCHIVE)),
                new BemActionItem(Text.of("选择目录"), false, () -> pick(DIRECTORY)))));

        if (session.plan == null) {
            if (!session.status.isEmpty()) rows.add(new BemText("status", session.status));
            state.submit(rows);
            return;
        }

        if (restored != null) {
            session.selected = Math.max(0, Math.min(restored.getInt("selected", 0), session.plan.works.size() - 1));
            restored = null;
        }
        rendered = session.revision;
        MmdImportPlan.Work work = current();
        nameField.setText(work.name);

        if (session.plan.works.size() > 1) {
            rows.add(new BemChoice("work", Text.of("作品"), work.name, this::chooseWork));
        }
        rows.add(new BemInput("name", Text.of("作品名"), nameField, "",
                value -> { if (session.plan != null) current().name = value; }));

        for (String slot : MmdImportPlan.SLOTS) {
            MmdImportPlan.Asset asset = session.plan.asset(work.slots.get(slot));
            rows.add(new BemCaption("slot:" + slot, slotLabel(slot)));
            rows.add(new BemActions("slot_actions:" + slot, Arrays.asList(
                    new BemActionItem(asset == null ? Text.of("选择文件") : asset.display(), false,
                            () -> chooseSlot(slot)),
                    new BemActionItem(Text.of("清空"), false, () -> {
                        if (!available()) return;
                        current().slots.remove(slot);
                        render();
                    }))));
        }

        StringBuilder summary = new StringBuilder();
        for (java.util.Map.Entry<String, String> selected : work.slots.entrySet()) {
            MmdImportPlan.Asset asset = session.plan.asset(selected.getValue());
            if (asset != null) summary.append(slotLabel(selected.getKey())).append(Text.of("：")).append(asset.label()).append('\n');
        }
        for (String warning : session.plan.warnings) summary.append(warning).append('\n');
        if (summary.length() > 0) rows.add(new BemText("results", summary.toString().trim()));

        if (!session.status.isEmpty()) rows.add(new BemText("status", session.status));
        rows.add(new BemAction("import", Text.of("导入"), true, () -> {
            if (session.plan == null || !available()) return;
            try {
                MmdImportPlan.Work target = current();
                session.plan.validate(target.name, target.slots);
                if (!MmdInstaller.start(this, session, target.name, target.slots, target.settings))
                    session.status = Text.of("请等待当前操作完成");
            } catch (Exception error) { session.status = error.getMessage(); }
        }));
        state.submit(rows);
    }

    private MmdImportPlan.Work current() { return session.plan.works.get(session.selected); }

    @Override protected void onSaveInstanceState(Bundle state) {
        super.onSaveInstanceState(state);
        state.putString("session", session.id);
        state.putString("pendingSlot", pendingSlot);
        state.putInt("selected", session.selected);
        session.saveEdits();
    }

    @Override protected void onResume() { super.onResume(); handler.post(poll); }
    @Override protected void onPause() { handler.removeCallbacks(poll); session.saveEdits(); super.onPause(); }
    @Override protected void onDestroy() {
        handler.removeCallbacksAndMessages(null);
        if (isFinishing() && !session.installed) session.cancel();
        super.onDestroy();
    }

    private static String slotLabel(String slot) {
        if (slot.equals("camera")) return Text.of("镜头");
        if (slot.equals("music")) return Text.of("音乐");
        String number = slot.replaceAll("[^0-9]", "");
        return (slot.startsWith("motion") ? Text.of("动作") : Text.of("表情")) + (number.isEmpty() ? "" : " " + number);
    }
}
