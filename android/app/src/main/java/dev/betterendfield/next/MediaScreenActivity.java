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
import java.util.Locale;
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
    private static final String[] SOURCE_TYPES = {"image", "slideshow", "video"};
    private static final String[] FIT_MODES = {"fit", "crop", "stretch"};

    private final BemSettingsState rows = new BemSettingsState();
    private final Handler handler = new Handler(Looper.getMainLooper());
    private final BemField intervalField = new BemField("10"), gainField = new BemField("1"),
            targetField = new BemField("ReceptionRoomImagePoster"), toggleHotkeyField = new BemField("-"),
            pauseHotkeyField = new BemField(""), widthField = new BemField("1920"),
            heightField = new BemField("1080");
    private SharedPreferences settings;
    private boolean enabled, audio, loop, wallScreen, deskScreen;
    private int sourceMode, fitMode, resolutionPreset;
    private int captureFps = 60;
    private boolean loading, busy;
    private String selectedPath = "", selectedImages = "";
    private String stateText = "";
    private final Runnable saveTask = this::save;

    @Override public void onCreate(Bundle saved) {
        super.onCreate(saved);
        settings = FrameworkSettings.open(this);
        loading = true;

        Map<String, String> values = values(settings.getString(ModuleSettings.MEDIA_SETTINGS,
                settings.getString(ModuleSettings.MEDIA_CONFIGURATION, "")));
        enabled = !values.isEmpty() && "true".equals(values.get("enabled"));
        wallScreen = !"false".equals(values.get("wall_screen_enabled")) && !"0".equals(values.get("wall_screen_enabled"));
        deskScreen = !"false".equals(values.get("desk_screen_enabled")) && !"0".equals(values.get("desk_screen_enabled"));
        fitMode = "crop".equals(values.get("desk_fit_mode")) ? 1 : "stretch".equals(values.get("desk_fit_mode")) ? 2 : 0;
        audio = !"false".equals(values.get("audio_enabled"));
        loop = !"false".equals(values.get("loop"));
        sourceMode = "video".equals(values.get("source")) ? 2 : "slideshow".equals(values.get("source")) ? 1 : 0;
        intervalField.setText(values.getOrDefault("slide_interval", "10"));
        gainField.setText(values.getOrDefault("gain", "1"));
        targetField.setText(values.getOrDefault("target_object", "ReceptionRoomImagePoster"));
        toggleHotkeyField.setText(values.getOrDefault("toggle_hotkey", "-"));
        String pauseBinding = values.getOrDefault("pause_hotkey", "");
        pauseHotkeyField.setText("NONE".equals(pauseBinding) ? "" : pauseBinding);
        widthField.setText(values.getOrDefault("width", "1920"));
        heightField.setText(values.getOrDefault("height", "1080"));
        try { captureFps = Math.max(1, Math.min(120, Integer.parseInt(values.getOrDefault("fps", "60")))); }
        catch (NumberFormatException ignored) {}
        resolutionPreset = RESOLUTIONS.length;
        for (int i = 0; i < RESOLUTIONS.length; i++) {
            if (widthField.getText().equals(Integer.toString(RESOLUTIONS[i][0]))
                    && heightField.getText().equals(Integer.toString(RESOLUTIONS[i][1]))) resolutionPreset = i;
        }
        selectedPath = values.getOrDefault("source_path", "");
        selectedImages = values.getOrDefault("image_paths", "");
        loading = false;

        ComposeView view = new ComposeView(this);
        BemSettings.bind(view, Text.of("会客室媒体屏"), Text.of("‹"), this::finish, rows, true);
        setContentView(view);
        refresh();
        render();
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
            enabled = checked;
            save();
        }));

        list.add(new BemCaption("source_caption", Text.of("媒体内容")));
        list.add(new BemChoice("source", Text.of("媒体来源类型"), sourceLabels[sourceMode], () -> {
            if (!usable) return;
            new android.app.AlertDialog.Builder(this).setTitle(Text.of("媒体来源类型"))
                    .setSingleChoiceItems(sourceLabels, sourceMode, (dialog, which) -> {
                        dialog.dismiss();
                        if (which == sourceMode) return;
                        sourceMode = which;
                        refresh();
                        save();
                        render();
                    })
                    .setNegativeButton(Text.of("取消"), null).show();
        }));
        list.add(new BemAction("import", Text.of("导入媒体文件"), true, this::choose));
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
        list.add(input("gain", Text.of("音量（0.0 - 2.0）"), gainField, usable));

        list.add(new BemCaption("screen_caption", Text.of("投屏与适配")));
        list.add(new BemToggle("wall", Text.of("大屏投屏（墙面轮播屏）"), wallScreen, usable, checked -> {
            wallScreen = checked;
            save();
        }));
        list.add(new BemToggle("desk", Text.of("小屏投屏（桌面电脑）"), deskScreen, usable, checked -> {
            deskScreen = checked;
            save();
            render();
        }));
        list.add(new BemChoice("fit", Text.of("小屏画面适配"), fitLabels[fitMode], () -> {
            if (!usable || !deskScreen) return;
            new android.app.AlertDialog.Builder(this).setTitle(Text.of("小屏画面适配"))
                    .setSingleChoiceItems(fitLabels, fitMode, (dialog, which) -> {
                        dialog.dismiss();
                        if (which == fitMode) return;
                        fitMode = which;
                        save();
                        render();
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
                        render();
                    })
                    .setNegativeButton(Text.of("取消"), null).show();
        }));
        if (resolutionPreset == RESOLUTIONS.length) {
            list.add(input("width", Text.of("画布宽度"), widthField, usable));
            list.add(input("height", Text.of("画布高度"), heightField, usable));
        }
        list.add(input("toggle_hotkey", Text.of("启停快捷键"), toggleHotkeyField, usable));
        list.add(input("pause_hotkey", Text.of("暂停／继续快捷键"), pauseHotkeyField, usable));

        list.add(new BemAction("save", Text.of("保存设置"), true, () -> {
            if (save()) Toast.makeText(this, Text.of("媒体屏设置已保存，冷重启游戏后生效"), Toast.LENGTH_SHORT).show();
        }));
        list.add(new BemText("hint", Text.of("注意：修改设置后需彻底强制停止并重新启动游戏。")));
        rows.submit(list);
    }

    private BemRow input(String id, String title, BemField field, boolean usable) {
        return new BemInput(id, title, field, "", value -> {
            if (!usable) return;
            handler.removeCallbacks(saveTask);
            handler.postDelayed(saveTask, 450);
        });
    }

    private void choose() {
        if (busy) return;
        Intent intent = new Intent(Intent.ACTION_OPEN_DOCUMENT).addCategory(Intent.CATEGORY_OPENABLE)
                .setType(sourceMode == 2 ? "video/mp4" : "image/*")
                .putExtra(Intent.EXTRA_ALLOW_MULTIPLE, sourceMode == 1);
        startActivityForResult(intent, PICK);
    }

    static Map<String, String> values(String ini) {
        Map<String, String> values = new HashMap<>();
        if (ini == null) return values;
        for (String line : ini.split("\\n")) {
            int equal = line.indexOf('=');
            if (equal > 0) values.put(line.substring(0, equal), line.substring(equal + 1).trim());
        }
        return values;
    }

    private boolean save() {
        handler.removeCallbacks(saveTask);
        if (loading || busy) return false;
        try {
            double seconds = Double.parseDouble(intervalField.getText()), volume = Double.parseDouble(gainField.getText());
            int outputWidth = Integer.parseInt(widthField.getText()), outputHeight = Integer.parseInt(heightField.getText());
            String destination = targetField.getText().trim();
            if (!Double.isFinite(seconds) || seconds < 1 || seconds > 3600 || !Double.isFinite(volume) || volume < 0 || volume > 2 ||
                    outputWidth < 64 || outputHeight < 64 || outputWidth > 3840 || outputHeight > 3840 || (long) outputWidth * outputHeight > 3840L * 2160 ||
                    destination.isEmpty() || destination.contains("\n") || destination.contains("\r") || destination.indexOf('\0') >= 0)
                throw new IllegalArgumentException(Text.of("设置值无效"));
            String ini = "enabled=" + enabled + "\nsource=" + SOURCE_TYPES[sourceMode] + "\nsource_path=" + selectedPath
                    + "\nimage_paths=" + selectedImages
                    + "\nwall_screen_enabled=" + wallScreen + "\ndesk_screen_enabled=" + deskScreen
                    + "\ndesk_fit_mode=" + FIT_MODES[fitMode]
                    + "\ntarget_object=" + destination + "\naudio_enabled=" + audio + "\nloop=" + loop
                    + "\nslide_interval=" + seconds + "\ngain=" + volume + "\nwidth=" + outputWidth
                    + "\nheight=" + outputHeight + "\nfps=" + captureFps
                    + "\ntoggle_hotkey=" + hotkey(toggleHotkeyField.getText())
                    + "\npause_hotkey=" + hotkey(pauseHotkeyField.getText()) + "\n";
            if (!settings.edit().putString(ModuleSettings.MEDIA_SETTINGS, ini)
                    .putString(ModuleSettings.MEDIA_CONFIGURATION, enabled ? ini : "").commit())
                throw new IOException(Text.of("设置保存失败"));
            refresh();
            return true;
        } catch (Exception error) {
            stateText = error.getMessage() == null ? Text.of("设置值无效") : error.getMessage();
            render();
            return false;
        }
    }

    private void refresh() {
        if (sourceMode == 1) {
            int count = selectedImages.isEmpty() ? 0 : selectedImages.split("\\|").length;
            stateText = count > 0 ? Text.of("已选择 ") + count + Text.of(" 张轮播图片") : Text.of("未选择轮播图片");
        } else if (selectedPath.isEmpty()) {
            stateText = Text.of("未选择媒体文件");
        } else {
            String filename = selectedPath.startsWith("@") ? selectedPath.substring(1) : selectedPath;
            stateText = Text.of("已就绪：") + filename;
        }
    }

    private static String hotkey(String raw) {
        String text = raw.trim().toUpperCase(Locale.ROOT).replace(" ", "");
        if (text.isEmpty() || text.equals("OFF") || text.equals("DISABLED")) return "NONE";
        if (text.equals("+")) text = "PLUS";
        else if (text.endsWith("++")) text = text.substring(0, text.length() - 1) + "PLUS";
        if (!text.matches("NONE|(?:(?:CTRL|ALT|SHIFT|WIN)\\+)*(?:[A-Z0-9]|-|=|PLUS|MINUS|OEM_MINUS|OEM_PLUS|ENTER|NUMPAD_ENTER|SPACE|TAB|ESC|ADD|SUBTRACT|MULTIPLY|DIVIDE|DECIMAL|UP|DOWN|LEFT|RIGHT|NUMPAD[0-9]|F(?:[1-9]|1[0-9]|2[0-4]))"))
            throw new IllegalArgumentException(Text.of("快捷键无效"));
        return text;
    }

    private void setBusy(boolean value) {
        busy = value;
        render();
    }

    @Override public void onPause() {
        save();
        super.onPause();
    }

    @Override protected void onDestroy() {
        handler.removeCallbacksAndMessages(null);
        super.onDestroy();
    }

    @Override protected void onActivityResult(int request, int result, Intent data) {
        super.onActivityResult(request, result, data);
        if (request != PICK || result != RESULT_OK || data == null || busy) return;
        ArrayList<Uri> uris = new ArrayList<>();
        if (data.getClipData() != null) {
            for (int i = 0; i < Math.min(256, data.getClipData().getItemCount()); ++i) {
                uris.add(data.getClipData().getItemAt(i).getUri());
            }
        } else if (data.getData() != null) {
            uris.add(data.getData());
        }
        if (uris.isEmpty()) return;
        int mode = sourceMode;
        setBusy(true);
        stateText = Text.of("导入中...");
        render();
        new Thread(() -> {
            ArrayList<String> tokens = new ArrayList<>();
            ArrayList<File> imported = new ArrayList<>();
            try {
                FrameworkSettings.awaitConnection();
                JSONArray manifest = new JSONArray(settings.getString(MediaScreenFiles.INDEX, "[]"));
                if (manifest.length() + uris.size() > 256) throw new IOException(Text.of("媒体文件数量已达上限"));
                File root = new File(getFilesDir(), "media-screen");
                if (!root.isDirectory() && !root.mkdirs()) throw new IOException(Text.of("无法创建媒体目录"));
                for (Uri uri : uris) {
                    String mime = getContentResolver().getType(uri);
                    String extension = "image/png".equals(mime) ? ".png" : "image/jpeg".equals(mime) ? ".jpg" : "video/mp4".equals(mime) ? ".mp4" : "";
                    if (extension.isEmpty() || (mode == 2) != extension.equals(".mp4")) throw new IOException(Text.of("请选择 PNG、JPEG 或 MP4 文件"));
                    String name = "media-" + UUID.randomUUID() + extension;
                    File file = new File(root, name);
                    imported.add(file);
                    try (InputStream input = getContentResolver().openInputStream(uri); FileOutputStream output = new FileOutputStream(file)) {
                        if (input == null) throw new IOException(Text.of("无法读取所选文件"));
                        byte[] buffer = new byte[65536];
                        long total = 0;
                        int count;
                        long limit = mode == 2 ? 512L * 1024 * 1024 : 32L * 1024 * 1024;
                        while ((count = input.read(buffer)) != -1) {
                            total += count;
                            if (total > limit) throw new IOException(Text.of("文件过大"));
                            output.write(buffer, 0, count);
                        }
                        if (total == 0) throw new IOException(Text.of("文件为空"));
                        output.getFD().sync();
                    }
                    FrameworkSettings.publishMedia(file, name);
                    manifest.put(new JSONObject().put("remote", name).put("bytes", file.length()));
                    tokens.add("@" + name);
                }
                if (!settings.edit().putString(MediaScreenFiles.INDEX, manifest.toString()).commit())
                    throw new IOException(Text.of("媒体索引保存失败"));
                runOnUiThread(() -> {
                    if (mode == 1) selectedImages = String.join("|", tokens);
                    else selectedPath = tokens.get(0);
                    busy = false;
                    if (save()) {
                        stateText = Text.of("导入完成");
                        Toast.makeText(this, Text.of("媒体导入完成并已自动保存"), Toast.LENGTH_SHORT).show();
                    }
                    render();
                });
            } catch (Exception error) {
                for (File file : imported) {
                    FrameworkSettings.removeMedia(file.getName());
                    file.delete();
                }
                runOnUiThread(() -> {
                    busy = false;
                    stateText = Text.of("导入失败：") + error.getMessage();
                    render();
                });
            }
        }, "BetterEndfieldNext-MediaImport").start();
    }
}
