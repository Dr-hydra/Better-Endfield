package dev.betterendfield.next;

import android.app.AlertDialog;
import android.content.Intent;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.widget.Toast;

import androidx.compose.ui.platform.ComposeView;

import org.json.JSONArray;
import org.json.JSONObject;

import java.util.ArrayList;
import java.util.Arrays;
import java.util.HashMap;
import java.util.List;
import java.util.Map;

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
import dev.betterendfield.next.ui.BemToggle;

/** Settings and SAF imports live in the module app; playback lives in the game. */
public final class MmdLibraryActivity extends ModuleActivity {
    private final Handler handler = new Handler(Looper.getMainLooper());
    private final BemSettingsState rows = new BemSettingsState();
    private final BemField seekField = new BemField(""), gainField = new BemField(""),
            offsetField = new BemField(""), motionScaleField = new BemField(""),
            smoothingField = new BemField(""), motionSpeedField = new BemField(""),
            orbitSpeedField = new BemField(""), durationField = new BemField(""),
            targetHeightField = new BemField(""), segmentSecondsField = new BemField("");
    private final Map<String, String> errors = new HashMap<>();
    private final List<String> folders = new ArrayList<>(), workNames = new ArrayList<>(),
            workGenerations = new ArrayList<>();
    private boolean enabled, loop, music, body, face, terrain, keyframeLoop;
    private boolean squadFollow, sceneCast;
    private ModuleSettings.MmdPlacement placement;
    private int selectedClothMode;
    private String selectedPreset;
    private boolean pending;
    private String renderedIndex;
    private String selectedFolder = "";
    private String indexError;
    private String signature = "";
    private final Runnable save = () -> {
        pending = false;
        saveSettings();
    };
    private final Runnable poll = new Runnable() {
        @Override public void run() {
            refreshLibrary();
            // The installer works outside this page; rebuild only when what the
            // page shows has changed.
            String next = renderedIndex + "|" + MmdInstaller.busy + "|" + MmdInstaller.status
                    + "|" + MmdInstaller.failed + "|" + indexError + "|" + errors;
            if (!next.equals(signature)) { signature = next; render(); }
            handler.postDelayed(this, 500);
        }
    };

    @Override protected void onCreate(Bundle state) {
        super.onCreate(state);
        loadSettings();
        ComposeView view = new ComposeView(this);
        BemSettings.bind(view, getString(R.string.mmd_title), Text.of("‹"), this::finish, rows, true);
        setContentView(view);
        refreshLibrary();
        signature = "";
        render();
    }

    private boolean available() { return !MmdInstaller.busy && indexError == null; }

    private void loadSettings() {
        enabled = ModuleSettings.isMmdEnabled(this);
        String stored = ModuleSettings.getMmdWork(this);
        selectedFolder = folders.contains(stored) ? stored : "";
        loop = ModuleSettings.isMmdLoop(this);
        music = ModuleSettings.isMmdMusicEnabled(this);
        ModuleSettings.CameraExtras extras = ModuleSettings.getCameraExtras(this);
        body = extras.body();
        face = extras.face();
        terrain = extras.terrain();
        squadFollow = extras.squadFollow();
        sceneCast = extras.sceneCast();
        placement = extras.placement();
        keyframeLoop = extras.keyframeLoop();
        selectedClothMode = extras.clothMode();
        selectedPreset = extras.preset();
        seekField.setText(ModuleSettings.getMmdSeekSeconds(this));
        gainField.setText(ModuleSettings.getMmdMusicGain(this));
        offsetField.setText(ModuleSettings.getMmdAudioOffset(this));
        motionScaleField.setText(ModuleSettings.number(extras.motionScale()));
        smoothingField.setText(ModuleSettings.number(extras.smoothing()));
        motionSpeedField.setText(ModuleSettings.number(extras.motionSpeed()));
        orbitSpeedField.setText(ModuleSettings.number(extras.orbitSpeed()));
        durationField.setText(ModuleSettings.number(extras.duration()));
        targetHeightField.setText(ModuleSettings.number(extras.targetHeight()));
        segmentSecondsField.setText(ModuleSettings.number(extras.segmentSeconds()));
        errors.clear();
    }

    private void render() {
        boolean usable = !MmdInstaller.busy;
        List<BemRow> list = new ArrayList<>();

        list.add(new BemCaption("mmd_caption", "MMD · CAMERA"));
        list.add(new BemToggle("enabled", getString(R.string.mmd_enable), enabled, enabled || available(), checked -> {
            if (!ModuleSettings.setMmdEnabled(this, checked)) toast(Text.of("设置保存失败"));
            enabled = ModuleSettings.isMmdEnabled(this);
            render();
        }));
        list.add(new BemChoice("work", getString(R.string.mmd_active_work), workLabel(), () -> {
            if (!available() || folders.size() < 2) return;
            List<String> choices = new ArrayList<>(folders);
            String[] names = new String[choices.size()];
            int selected = 0;
            for (int i = 0; i < names.length; i++) {
                names[i] = i == 0 ? getString(R.string.mmd_no_selection) : workNames.get(i - 1);
                if (choices.get(i).equals(selectedFolder)) selected = i;
            }
            new AlertDialog.Builder(this).setTitle(getString(R.string.mmd_active_work))
                    .setSingleChoiceItems(names, selected, (dialog, which) -> {
                        dialog.dismiss();
                        String folder = choices.get(which);
                        if (!available() || !folders.contains(folder)) {
                            toast(Text.of("设置已变更，请重试"));
                            return;
                        }
                        if (!folder.equals(ModuleSettings.getMmdWork(this))) saveSettings(folder);
                    })
                    .setNegativeButton(Text.of("取消"), null).show();
        }));
        list.add(new BemToggle("loop", getString(R.string.mmd_loop), loop, usable, checked -> {
            loop = checked;
            saveSettings();
        }));
        list.add(new BemToggle("music", getString(R.string.mmd_music), music, usable, checked -> {
            music = checked;
            saveSettings();
        }));
        list.add(number("seek", getString(R.string.mmd_seek), seekField, usable));
        list.add(number("gain", getString(R.string.mmd_gain), gainField, usable));
        list.add(number("offset", getString(R.string.mmd_offset), offsetField, usable));

        list.add(new BemCaption("body_caption", "CAMERA"));
        list.add(new BemToggle("body", getString(R.string.mmd_body), body, usable, checked -> {
            body = checked;
            saveSettings();
        }));
        list.add(new BemToggle("face", getString(R.string.mmd_face), face, usable, checked -> {
            face = checked;
            saveSettings();
        }));
        list.add(new BemToggle("squad_follow", getString(R.string.mmd_squad_follow), squadFollow, usable, checked -> {
            squadFollow = checked;
            saveSettings();
        }));
        list.add(new BemToggle("scene_cast", getString(R.string.mmd_scene_cast), sceneCast, usable, checked -> {
            sceneCast = checked;
            saveSettings();
        }));
        String[] placements = {getString(R.string.mmd_formation), getString(R.string.mmd_individual),
                getString(R.string.mmd_moving)};
        list.add(new BemChoice("placement", getString(R.string.mmd_placement), placements[placement.ordinal()], () -> {
            if (!usable) return;
            new AlertDialog.Builder(this).setTitle(getString(R.string.mmd_placement))
                    .setSingleChoiceItems(placements, placement.ordinal(), (dialog, which) -> {
                        dialog.dismiss();
                        if (placement.ordinal() == which) return;
                        placement = ModuleSettings.MmdPlacement.values()[which];
                        saveSettings();
                    })
                    .setNegativeButton(Text.of("取消"), null).show();
        }));
        list.add(number("motion_scale", getString(R.string.mmd_motion_scale), motionScaleField, usable));
        list.add(new BemToggle("terrain", getString(R.string.mmd_terrain), terrain, usable && body, checked -> {
            terrain = checked;
            saveSettings();
        }));
        String[] clothLabels = {getString(R.string.mmd_cloth_game), getString(R.string.mmd_cloth_stable),
                getString(R.string.mmd_cloth_freeze)};
        list.add(new BemChoice("cloth", getString(R.string.mmd_cloth_mode),
                clothLabels[Math.max(0, Math.min(selectedClothMode, clothLabels.length - 1))], () -> {
                    if (!usable) return;
                    new AlertDialog.Builder(this).setTitle(getString(R.string.mmd_cloth_mode))
                            .setSingleChoiceItems(clothLabels, selectedClothMode, (dialog, which) -> {
                                dialog.dismiss();
                                if (which == selectedClothMode) return;
                                selectedClothMode = which;
                                saveSettings();
                            })
                            .setNegativeButton(Text.of("取消"), null).show();
                }));

        list.add(new BemCaption("advanced_caption", getString(R.string.camera_advanced_title)));
        String[] presetLabels = {Text.of("Orbit · 环绕"), Text.of("DollyZoom · 滑动变焦"),
                Text.of("Crane · 升降"), Text.of("Truck · 平移")};
        int presetIndex = ModuleSettings.choice(ModuleSettings.MOTION_PRESETS, selectedPreset, 0);
        list.add(new BemChoice("preset", getString(R.string.camera_motion_preset),
                presetLabels[Math.max(0, Math.min(presetIndex, presetLabels.length - 1))], () -> {
                    if (!usable) return;
                    new AlertDialog.Builder(this).setTitle(getString(R.string.camera_motion_preset))
                            .setSingleChoiceItems(presetLabels, presetIndex, (dialog, which) -> {
                                dialog.dismiss();
                                String preset = ModuleSettings.MOTION_PRESETS[which];
                                if (preset.equals(selectedPreset)) return;
                                selectedPreset = preset;
                                saveSettings();
                            })
                            .setNegativeButton(Text.of("取消"), null).show();
                }));
        list.add(number("smoothing", getString(R.string.camera_smoothing), smoothingField, usable));
        list.add(number("motion_speed", getString(R.string.camera_motion_speed), motionSpeedField, usable));
        list.add(number("orbit_speed", getString(R.string.camera_orbit_speed), orbitSpeedField, usable));
        list.add(number("duration", getString(R.string.camera_motion_duration), durationField, usable));
        list.add(number("target_height", getString(R.string.camera_target_height), targetHeightField, usable));
        list.add(number("segment", getString(R.string.camera_keyframe_segment), segmentSecondsField, usable));
        list.add(new BemToggle("keyframe_loop", getString(R.string.camera_keyframe_loop), keyframeLoop,
                usable, checked -> {
                    keyframeLoop = checked;
                    saveSettings();
                }));

        list.add(new BemCaption("library_caption", "LIBRARY"));
        list.add(new BemAction("import", getString(R.string.mmd_import), true, () -> {
            if (!available()) return;
            flushEdits();
            startActivity(new Intent(this, MmdImportActivity.class));
        }));
        String message = indexError == null ? MmdInstaller.status : indexError;
        if (!message.isEmpty()) list.add(new BemText("status", message));
        if (indexError != null) { rows.submit(list); return; }
        if (workNames.isEmpty()) {
            list.add(new BemText("empty", Text.of("暂无作品")));
        } else {
            for (int i = 0; i < workNames.size(); i++) {
                String generation = workGenerations.get(i);
                list.add(new BemText("work:" + generation, workNames.get(i)));
                list.add(new BemActions("work_actions:" + generation, Arrays.asList(
                        new BemActionItem(getString(R.string.mmd_publish), false, () -> {
                            flushEdits();
                            if (!MmdInstaller.republish(this, generation)) toast(Text.of("请等待当前作品操作完成"));
                        }),
                        new BemActionItem(getString(R.string.mmd_remove), false, () -> new AlertDialog.Builder(this)
                                .setTitle(R.string.mmd_remove_title).setMessage(R.string.mmd_remove_message)
                                .setNegativeButton(android.R.string.cancel, null)
                                .setPositiveButton(R.string.mmd_remove, (dialog, which) -> {
                                    flushEdits();
                                    if (!MmdInstaller.remove(this, generation))
                                        toast(Text.of("请等待当前作品操作完成"));
                                }).show()))));
            }
        }
        rows.submit(list);
    }

    private String workLabel() {
        int position = folders.indexOf(selectedFolder);
        if (position <= 0) return getString(R.string.mmd_no_selection);
        return workNames.get(position - 1);
    }

    private BemRow number(String id, String title, BemField field, boolean usable) {
        return new BemInput(id, title, field, errors.getOrDefault(id, ""), value -> {
            if (!usable) return;
            pending = true;
            handler.removeCallbacks(save);
            handler.postDelayed(save, 450);
        });
    }

    private void flushEdits() {
        handler.removeCallbacks(save);
        if (pending) save.run();
    }

    private void saveSettings() {
        saveSettings(null);
    }

    private void saveSettings(String work) {
        handler.removeCallbacks(save);
        pending = false;
        ModuleSettings.CameraExtras previous = ModuleSettings.getCameraExtras(this);
        ModuleSettings.CameraExtras extras = new ModuleSettings.CameraExtras(
                body, face, terrain, squadFollow, sceneCast, placement,
                valid("motion_scale", motionScaleField, 0, 5, ModuleSettings.number(previous.motionScale()), 1),
                selectedClothMode, selectedPreset,
                valid("smoothing", smoothingField, 0, 0.95, ModuleSettings.number(previous.smoothing()), 0.3),
                valid("motion_speed", motionSpeedField, -20, 20, ModuleSettings.number(previous.motionSpeed()), 1),
                valid("orbit_speed", orbitSpeedField, -180, 180, ModuleSettings.number(previous.orbitSpeed()), 20),
                valid("duration", durationField, 0, 600, ModuleSettings.number(previous.duration()), 0),
                valid("target_height", targetHeightField, -5, 5, ModuleSettings.number(previous.targetHeight()), 1.2),
                valid("segment", segmentSecondsField, 0.2, 60, ModuleSettings.number(previous.segmentSeconds()), 3),
                keyframeLoop);
        boolean saved = ModuleSettings.setMmdSettings(this, work, loop, music,
                valid("seek", seekField, 0.5, 60, ModuleSettings.getMmdSeekSeconds(this), 5),
                valid("gain", gainField, 0, 1, ModuleSettings.getMmdMusicGain(this), 1),
                valid("offset", offsetField, -600, 600, ModuleSettings.getMmdAudioOffset(this), 0), extras);
        if (!saved) {
            loadSettings();
            toast(Text.of("设置保存失败"));
        } else if (work != null) {
            selectedFolder = work;
        }
        render();
    }

    private double valid(String id, BemField field, double minimum, double maximum,
            String previous, double fallback) {
        double value = ModuleSettings.parse(field.getText(), Double.NaN);
        if (!Double.isFinite(value) || value < minimum || value > maximum) {
            errors.put(id, Text.of("范围 ") + ModuleSettings.number(minimum) + "–"
                    + ModuleSettings.number(maximum) + Text.of("；保留上次有效值"));
            return ModuleSettings.parse(previous, fallback);
        }
        errors.remove(id);
        return value;
    }

    private void refreshLibrary() {
        try {
            JSONArray entries = MmdInstaller.index(this);
            String serialized = entries.toString();
            if (indexError == null && serialized.equals(renderedIndex)) return;
            List<String> nextFolders = new ArrayList<>(), nextNames = new ArrayList<>(), nextGenerations = new ArrayList<>();
            nextFolders.add("");
            String configured = ModuleSettings.getMmdWork(this);
            for (int i = 0; i < entries.length(); i++) {
                JSONObject entry = entries.getJSONObject(i);
                String folder = entry.getString("folder");
                if (!folder.equals(entry.getString("generation")) || !folder.matches("[a-f0-9-]{36}") || nextFolders.contains(folder))
                    throw new IllegalArgumentException(Text.of("无效的作品目录编号"));
                nextFolders.add(folder);
                nextNames.add(entry.getString("name"));
                nextGenerations.add(folder);
            }
            folders.clear(); folders.addAll(nextFolders);
            workNames.clear(); workNames.addAll(nextNames);
            workGenerations.clear(); workGenerations.addAll(nextGenerations);
            selectedFolder = folders.contains(configured) ? configured : "";
            renderedIndex = serialized;
            indexError = null;
        } catch (Exception error) {
            indexError = Text.of("无法读取作品库：") + error.getMessage();
        }
    }

    private void toast(String text) {
        Toast.makeText(this, text == null ? Text.of("操作失败") : text, Toast.LENGTH_LONG).show();
    }

    @Override protected void onResume() {
        super.onResume();
        loadSettings();
        signature = "";
        handler.removeCallbacks(poll);
        handler.post(poll);
    }

    @Override protected void onPause() {
        flushEdits();
        handler.removeCallbacks(poll);
        super.onPause();
    }

    @Override protected void onDestroy() {
        handler.removeCallbacksAndMessages(null);
        super.onDestroy();
    }
}
