package dev.betterendfield.next;

import android.content.Intent;
import android.content.SharedPreferences;
import android.net.Uri;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.widget.Toast;

import androidx.compose.ui.platform.ComposeView;

import org.json.JSONArray;
import org.json.JSONObject;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.util.ArrayList;
import java.util.HashMap;
import java.util.Map;
import java.util.UUID;

import dev.betterendfield.next.ui.BemAction;
import dev.betterendfield.next.ui.BemCaption;
import dev.betterendfield.next.ui.BemChoice;
import dev.betterendfield.next.ui.BemField;
import dev.betterendfield.next.ui.BemInput;
import dev.betterendfield.next.ui.BemRow;
import dev.betterendfield.next.ui.BemSettings;
import dev.betterendfield.next.ui.BemSettingsState;
import dev.betterendfield.next.ui.BemText;
import dev.betterendfield.next.ui.BemToggle;

/** File sources are configured here; takeover is explicitly triggered in-game. */
public final class MediaScreenActivity extends ModuleActivity {
    private static final int PICK = 71;
    private static final int[][] RESOLUTIONS = {{1280, 720}, {1920, 1080}, {2560, 1440}, {3840, 2160}};
    private static final String[] FIT_MODES = {"fit", "crop", "stretch"};

    private final BemSettingsState rows = new BemSettingsState();
    private final Handler handler = new Handler(Looper.getMainLooper());
    private final BemField intervalField = new BemField("10"), gainField = new BemField("1"),
            targetField = new BemField("ReceptionRoomImagePoster"), widthField = new BemField("1920"),
            heightField = new BemField("1080");
    private SharedPreferences settings;
    private boolean enabled, audio, loop, wallScreen, deskScreen;
    private int sourceMode, fitMode, resolutionPreset;
    private int captureFps = 60;
    private boolean pending, busy;
    private MediaScreenFiles.Selection selection;
    private volatile boolean cancelled;
    private String stateText = "";
    private final Runnable saveTask = this::save;

    @Override public void onCreate(Bundle saved) {
        super.onCreate(saved);
        settings = FrameworkSettings.open(this);
        loadSettings();

        ComposeView view = new ComposeView(this);
        BemSettings.bind(view, Text.of("会客室媒体屏"), Text.of("‹"), this::finish, rows, true);
        setContentView(view);
        refresh();
        render();
    }

    private void loadSettings() {
        Map<String, String> values = MediaScreenSettings.values(MediaScreenSettings.current(settings));
        enabled = !values.isEmpty() && "true".equals(values.get("enabled"));
        wallScreen = !"false".equals(values.get("wall_screen_enabled")) && !"0".equals(values.get("wall_screen_enabled"));
        deskScreen = !"false".equals(values.get("desk_screen_enabled")) && !"0".equals(values.get("desk_screen_enabled"));
        fitMode = "crop".equals(values.get("desk_fit_mode")) ? 1 : "stretch".equals(values.get("desk_fit_mode")) ? 2 : 0;
        audio = !"false".equals(values.get("audio_enabled"));
        loop = !"false".equals(values.get("loop"));
        sourceMode = "video".equals(values.get("source")) ? 2 : "slideshow".equals(values.get("source")) ? 1 : 0;
        intervalField.setText(values.getOrDefault("slide_interval", "10"));
        gainField.setText(Double.toString(MediaScreenSettings.number(values.getOrDefault("gain", "1"), 0, 1, false, null, 1)));
        targetField.setText(values.getOrDefault("target_object", "ReceptionRoomImagePoster"));
        widthField.setText(values.getOrDefault("width", "1920"));
        heightField.setText(values.getOrDefault("height", "1080"));
        try { captureFps = Math.max(1, Math.min(120, Integer.parseInt(values.getOrDefault("fps", "60")))); }
        catch (NumberFormatException ignored) { captureFps = 60; }
        resolutionPreset = RESOLUTIONS.length;
        for (int i = 0; i < RESOLUTIONS.length; i++) {
            if (widthField.getText().equals(Integer.toString(RESOLUTIONS[i][0]))
                    && heightField.getText().equals(Integer.toString(RESOLUTIONS[i][1]))) resolutionPreset = i;
        }
        selection = MediaScreenFiles.Selection.from(values);
    }

    private void render() {
        boolean usable = !busy;
        // Labels are resolved per render so they follow the selected language.
        String[] sourceLabels = {Text.of("单张图片"), Text.of("图片轮播"), Text.of("视频文件")};
        String[] fitLabels = {Text.of("完整显示（保持比例，留黑边）"), Text.of("裁剪填满（保持比例）"),
                Text.of("拉伸填满")};
        String[] resolutionLabels = {"720p · 1280 × 720", "1080p · 1920 × 1080",
                "1440p · 2560 × 1440", "4K · 3840 × 2160", Text.of("自定义")};
        ArrayList<BemRow> list = new ArrayList<>();
        list.add(new BemCaption("state_caption", Text.of("功能状态")));
        list.add(new BemToggle("enabled", Text.of("启用媒体屏"), enabled, usable, checked -> {
            if (checked) {
                enabled = true;
                if (!save()) { enabled = false; render(); }
            } else {
                handler.removeCallbacks(saveTask);
                pending = false;
                enabled = false;
                try {
                    try {
                        if (!FrameworkSettings.commit(settings, draft().changes(selection)))
                            throw new IOException(Text.of("设置保存失败"));
                    } catch (IllegalArgumentException invalidDraft) {
                        // An unfinished field must never prevent turning the screen off.
                        MediaScreenSettings.disable(settings);
                        loadSettings();
                    }
                    refresh();
                } catch (IOException error) {
                    saveFailed();
                }
                render();
            }
        }));

        list.add(new BemCaption("source_caption", Text.of("媒体内容")));
        list.add(new BemChoice("source", Text.of("媒体来源类型"), sourceLabels[sourceMode], () -> {
            if (!usable) return;
            new android.app.AlertDialog.Builder(this).setTitle(Text.of("媒体来源类型"))
                    .setSingleChoiceItems(sourceLabels, sourceMode, (dialog, which) -> {
                        dialog.dismiss();
                        if (which == sourceMode) return;
                        sourceMode = which;
                        save();
                    })
                    .setNegativeButton(Text.of("取消"), null).show();
        }));
        String importLabel = sourceMode == 1
                ? String.format(Text.of("导入轮播图片（最多 %d 张）"), MediaScreenFiles.LIMIT - selection.replace(1, "").names().size())
                : Text.of("导入媒体文件");
        list.add(new BemAction("import", importLabel, true, this::choose));
        list.add(new BemText("state", stateText));
        list.add(new BemToggle("audio", Text.of("播放视频声音"), audio, usable, checked -> {
            audio = checked;
            save();
        }));
        list.add(new BemToggle("loop", Text.of("循环播放"), loop, usable, checked -> {
            loop = checked;
            save();
        }));
        list.add(input("interval", Text.of("轮播间隔（秒）"), intervalField, usable));
        list.add(input("gain", Text.of("音量（0.0 - 1.0）"), gainField, usable));

        list.add(new BemCaption("screen_caption", Text.of("投屏与适配")));
        list.add(new BemToggle("wall", Text.of("大屏投屏（墙面轮播屏）"), wallScreen, usable, checked -> {
            wallScreen = checked;
            save();
        }));
        list.add(new BemToggle("desk", Text.of("小屏投屏（桌面电脑）"), deskScreen, usable, checked -> {
            deskScreen = checked;
            save();
        }));
        list.add(new BemChoice("fit", Text.of("小屏画面适配"), fitLabels[fitMode], () -> {
            if (!usable || !deskScreen) return;
            new android.app.AlertDialog.Builder(this).setTitle(Text.of("小屏画面适配"))
                    .setSingleChoiceItems(fitLabels, fitMode, (dialog, which) -> {
                        dialog.dismiss();
                        if (which == fitMode) return;
                        fitMode = which;
                        save();
                    })
                    .setNegativeButton(Text.of("取消"), null).show();
        }));
        list.add(input("target", Text.of("屏幕对象路径"), targetField, usable));

        list.add(new BemCaption("render_caption", Text.of("分辨率与控制")));
        list.add(new BemChoice("resolution", Text.of("输出分辨率"), resolutionLabels[resolutionPreset], () -> {
            if (!usable) return;
            new android.app.AlertDialog.Builder(this).setTitle(Text.of("输出分辨率"))
                    .setSingleChoiceItems(resolutionLabels, resolutionPreset, (dialog, which) -> {
                        dialog.dismiss();
                        if (which == resolutionPreset) return;
                        resolutionPreset = which;
                        if (which < RESOLUTIONS.length) {
                            widthField.setText(Integer.toString(RESOLUTIONS[which][0]));
                            heightField.setText(Integer.toString(RESOLUTIONS[which][1]));
                        }
                        save();
                    })
                    .setNegativeButton(Text.of("取消"), null).show();
        }));
        if (resolutionPreset == RESOLUTIONS.length) {
            list.add(input("width", Text.of("画布宽度"), widthField, usable));
            list.add(input("height", Text.of("画布高度"), heightField, usable));
        }
        list.add(new BemAction("save", Text.of("保存设置"), true, () -> {
            if (save()) Toast.makeText(this, Text.of("媒体屏设置已保存，冷重启游戏后生效"), Toast.LENGTH_SHORT).show();
        }));
        list.add(new BemText("hint", Text.of("注意：修改设置后需彻底强制停止并重新启动游戏。")));
        rows.submit(list);
    }

    private BemRow input(String id, String title, BemField field, boolean usable) {
        return new BemInput(id, title, field, "", value -> {
            if (!usable) return;
            pending = true;
            handler.removeCallbacks(saveTask);
            handler.postDelayed(saveTask, 450);
        });
    }

    private void choose() {
        if (busy) return;
        Intent intent = new Intent(Intent.ACTION_OPEN_DOCUMENT).addCategory(Intent.CATEGORY_OPENABLE)
                .setType("*/*")
                .putExtra(Intent.EXTRA_ALLOW_MULTIPLE, sourceMode == 1);
        startActivityForResult(intent, PICK);
    }

    private MediaScreenSettings draft() {
        Map<String, String> saved = MediaScreenSettings.values(MediaScreenSettings.current(settings));
        double seconds = MediaScreenSettings.number(intervalField.getText(), 1, 3600, sourceMode == 1, saved.get("slide_interval"), 10);
        double volume = MediaScreenSettings.number(gainField.getText(), 0, 1, sourceMode == 2 && audio, saved.get("gain"), 1);
        int outputWidth = Integer.parseInt(widthField.getText()), outputHeight = Integer.parseInt(heightField.getText());
        String destination = MediaScreenSettings.target(targetField.getText(), wallScreen, saved.get("target_object"));
        if (outputWidth < 64 || outputHeight < 64 || outputWidth > 3840 || outputHeight > 3840 ||
                (long) outputWidth * outputHeight > 3840L * 2160)
            throw new IllegalArgumentException(Text.of("设置值无效"));
        return new MediaScreenSettings(enabled, sourceMode, "wall_screen_enabled=" + wallScreen + "\ndesk_screen_enabled=" + deskScreen
                + "\ndesk_fit_mode=" + FIT_MODES[fitMode]
                + "\ntarget_object=" + destination + "\naudio_enabled=" + audio + "\nloop=" + loop
                + "\nslide_interval=" + seconds + "\ngain=" + volume + "\nwidth=" + outputWidth
                + "\nheight=" + outputHeight + "\nfps=" + captureFps + "\n",
                saved.getOrDefault("toggle_hotkey", "-"), saved.getOrDefault("pause_hotkey", "NONE"));
    }

    private boolean save() {
        handler.removeCallbacks(saveTask);
        if (busy) return false;
        pending = false;
        try {
            if (!FrameworkSettings.commit(settings, draft().changes(selection))) {
                saveFailed();
                return false;
            }
            refresh();
            return true;
        } catch (IllegalArgumentException invalid) {
            stateText = Text.of("设置值无效");
            return false;
        } finally {
            render();
        }
    }

    private void saveFailed() {
        loadSettings();
        stateText = Text.of("设置保存失败");
        Toast.makeText(this, stateText, Toast.LENGTH_SHORT).show();
    }

    private void refresh() {
        String selectedPath = selection.path(sourceMode), selectedImages = selection.slides();
        if (sourceMode == 1) {
            int count = selectedImages.isEmpty() ? 0 : selectedImages.split("\\|").length;
            stateText = count > 0 ? Text.of("已选择 ") + count + Text.of(" 张轮播图片") : Text.of("未选择轮播图片");
        } else if (selectedPath.isEmpty()) {
            stateText = Text.of("未选择媒体文件");
        } else {
            String filename = selectedPath.startsWith("@") ? selectedPath.substring(1) : selectedPath;
            stateText = Text.of("已选择 ") + filename;
        }
    }

    private void setBusy(boolean value) {
        busy = value;
        render();
    }

    @Override public void onPause() {
        if (pending) save();
        super.onPause();
    }

    @Override protected void onDestroy() {
        cancelled = true;
        handler.removeCallbacksAndMessages(null);
        super.onDestroy();
    }

    @Override protected void onActivityResult(int request, int result, Intent data) {
        super.onActivityResult(request, result, data);
        if (request != PICK || result != RESULT_OK || data == null || busy) return;
        ArrayList<Uri> uris = new ArrayList<>();
        if (data.getClipData() != null) {
            int count = data.getClipData().getItemCount();
            if (count > (sourceMode == 1 ? MediaScreenFiles.LIMIT : 1)) {
                stateText = Text.of("媒体文件数量已达上限");
                render();
                return;
            }
            for (int i = 0; i < count; ++i) uris.add(data.getClipData().getItemAt(i).getUri());
        } else if (data.getData() != null) uris.add(data.getData());
        if (uris.isEmpty()) return;
        MediaScreenSettings draft;
        try { draft = draft(); }
        catch (IllegalArgumentException error) { stateText = error.getMessage(); render(); return; }
        String previous = MediaScreenSettings.current(settings);
        String oldIndex = settings.getString(MediaScreenFiles.INDEX, "[]");
        MediaScreenFiles.Selection retained = selection.replace(sourceMode, "");
        stateText = Text.of("导入中...");
        setBusy(true);
        new Thread(() -> {
            ArrayList<String> tokens = new ArrayList<>();
            ArrayList<File> imported = new ArrayList<>();
            try {
                var replacement = MediaScreenFiles.replacement(new JSONArray(oldIndex), retained, uris.size());
                long connection = FrameworkSettings.awaitConnection(this::checkpoint);
                File root = new File(getFilesDir(), "media-screen");
                if (java.nio.file.Files.isSymbolicLink(root.toPath()) || (!root.isDirectory() && !root.mkdirs()))
                    throw new IOException(Text.of("无法创建媒体目录"));
                for (Uri uri : uris) {
                    checkpoint();
                    File file = copyMedia(root, uri, draft.mode() == 2);
                    imported.add(file);
                    String name = file.getName();
                    FrameworkSettings.publishFile(file, name, connection, this::checkpoint);
                    replacement.manifest().put(new JSONObject().put("remote", name).put("bytes", file.length()));
                    tokens.add("@" + name);
                }
                var next = retained.replace(draft.mode(), String.join("|", tokens));
                var changes = new HashMap<>(draft.changes(next));
                changes.put(MediaScreenFiles.INDEX, replacement.manifest().toString());
                synchronized (FrameworkSettings.class) {
                    checkpoint();
                    if (!oldIndex.equals(settings.getString(MediaScreenFiles.INDEX, "[]")) ||
                            !previous.equals(MediaScreenSettings.current(settings)))
                        throw new IOException(Text.of("设置已变更，请重试"));
                    FrameworkSettings.commitPublished(settings, changes, connection);
                }
                imported.clear();
                for (String name : replacement.obsolete()) {
                    FrameworkSettings.removeMedia(name);
                    new File(root, name).delete();
                }
                runOnUiThread(() -> {
                    if (cancelled) return;
                    selection = next;
                    stateText = Text.of("导入完成");
                    setBusy(false);
                    Toast.makeText(this, Text.of("媒体导入完成并已自动保存"), Toast.LENGTH_SHORT).show();
                });
            } catch (Exception error) {
                if (!(error instanceof FrameworkSettings.UnconfirmedPublication)) {
                    for (File file : imported) {
                        FrameworkSettings.removeMedia(file.getName());
                        file.delete();
                    }
                }
                runOnUiThread(() -> {
                    if (cancelled) return;
                    loadSettings();
                    stateText = Text.of("导入失败：") + error.getMessage();
                    setBusy(false);
                });
            }
        }, "BetterEndfieldNext-MediaImport").start();
    }

    private void checkpoint() throws IOException {
        if (cancelled || Thread.currentThread().isInterrupted()) throw new IOException(Text.of("已取消"));
    }

    private File copyMedia(File root, Uri uri, boolean video) throws IOException {
        File staged = File.createTempFile("media-", ".part", root);
        try {
            byte[] header = new byte[12];
            int headerSize = 0;
            try (InputStream input = getContentResolver().openInputStream(uri); FileOutputStream output = new FileOutputStream(staged)) {
                if (input == null) throw new IOException(Text.of("无法读取所选文件"));
                byte[] buffer = new byte[65536];
                long total = 0, limit = video ? 512L * 1024 * 1024 : 32L * 1024 * 1024;
                int count;
                while ((count = input.read(buffer)) != -1) {
                    checkpoint();
                    total += count;
                    if (total > limit) throw new IOException(Text.of("文件过大"));
                    int copy = Math.min(header.length - headerSize, count);
                    System.arraycopy(buffer, 0, header, headerSize, copy);
                    headerSize += copy;
                    output.write(buffer, 0, count);
                }
                if (total == 0) throw new IOException(Text.of("文件为空"));
                output.getFD().sync();
            }
            String extension = MediaScreenFiles.extension(header, headerSize, video);
            if (video) {
                android.media.MediaExtractor extractor = new android.media.MediaExtractor();
                try {
                    extractor.setDataSource(staged.getAbsolutePath());
                    boolean found = false;
                    for (int i = 0; i < extractor.getTrackCount(); ++i) {
                        String mime = extractor.getTrackFormat(i).getString(android.media.MediaFormat.KEY_MIME);
                        if (mime != null && mime.startsWith("video/")) {found = true; break;}
                    }
                    if (!found) throw new IOException(Text.of("请选择 PNG、JPEG 或 MP4 文件"));
                } finally { extractor.release(); }
            } else {
                android.graphics.BitmapFactory.Options bounds = new android.graphics.BitmapFactory.Options();
                bounds.inJustDecodeBounds = true;
                android.graphics.BitmapFactory.decodeFile(staged.getPath(), bounds);
                if (bounds.outWidth <= 0 || bounds.outHeight <= 0) throw new IOException(Text.of("请选择 PNG、JPEG 或 MP4 文件"));
            }
            File file = new File(root, "media-" + UUID.randomUUID() + extension);
            java.nio.file.Files.move(staged.toPath(), file.toPath(), java.nio.file.StandardCopyOption.ATOMIC_MOVE);
            return file;
        } finally { staged.delete(); }
    }
}
