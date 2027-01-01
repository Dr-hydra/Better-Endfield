package dev.betterendfield.next;

import android.app.Activity;
import android.text.InputType;
import android.view.Gravity;
import android.view.inputmethod.EditorInfo;
import android.view.inputmethod.InputMethodManager;
import android.widget.EditText;
import android.widget.LinearLayout;
import android.widget.TextView;

import java.util.function.BooleanSupplier;

/** Media controls mirror the running screen, including the start/original toggle. */
final class OverlayMediaPage extends OverlayUi {
    private final BooleanSupplier canSend;
    private final boolean preview;
    private final TextView state, source, start, pause, stop, seek;
    private final EditText position;
    private boolean video;

    OverlayMediaPage(Activity activity, Palette style, boolean preview, BooleanSupplier canSend, LinearLayout body) {
        super(activity, style);
        this.preview = preview;
        this.canSend = canSend;
        LinearLayout header = row();
        header.setBackground(surface(style.tile(), style.radius(), style.line()));
        header.setPadding(dp(14), dp(14), dp(14), dp(14));
        header.addView(new ControlIcon(activity, ControlIcon.MEDIA, style.accent()), new LinearLayout.LayoutParams(dp(34), dp(34)));
        source = text(Text.of("会客室媒体屏"), 15, style.ink());
        header.addView(source, cell(12));
        state = text("", 13, style.accent());
        header.addView(state);
        body.addView(header);
        start = action(Text.of("开始"), () -> send(0, 0));
        pause = action(Text.of("暂停"), () -> send(2, 0));
        stop = action(Text.of("停止"), () -> send(1, 0));
        body.addView(strip(start, pause, stop), stacked(9));
        body.addView(title(Text.of("视频定位")), stacked(10));
        LinearLayout line = row();
        position = new EditText(activity);
        position.setSingleLine(true);
        position.setTextSize(14);
        position.setGravity(Gravity.CENTER_VERTICAL);
        position.setHint(Text.of("跳转秒数")); position.setTextColor(style.ink()); position.setHintTextColor(style.muted());
        position.setBackground(surface(style.field(), style.radius(), style.line()));
        position.setPadding(dp(12), 0, dp(8), 0);
        position.setInputType(InputType.TYPE_CLASS_NUMBER | InputType.TYPE_NUMBER_FLAG_DECIMAL);
        position.setImeOptions(EditorInfo.IME_ACTION_GO | EditorInfo.IME_FLAG_NO_EXTRACT_UI);
        position.setOnEditorActionListener((v, action, event) -> {
            if (action != EditorInfo.IME_ACTION_GO) return false;
            seek(); return true;
        });
        line.addView(position, new LinearLayout.LayoutParams(0, dp(44), 2));
        seek = action(Text.of("跳转"), this::seek);
        line.addView(seek, cell(7));
        body.addView(line, stacked(3));
    }

    void close() {
        if (!position.hasFocus()) return;
        activity.getSystemService(InputMethodManager.class).hideSoftInputFromWindow(position.getWindowToken(), 0);
        position.clearFocus();
    }

    private void seek() {
        if (!video || preview) return;
        try {
            double value = Double.parseDouble(position.getText().toString().trim().replace(',', '.'));
            if (!Double.isFinite(value) || value < 0) throw new NumberFormatException();
            send(3, value);
            close();
        } catch (NumberFormatException invalid) { toast(Text.of("请输入有效秒数")); }
    }

    private void send(int action, double value) {
        if (!canSend.getAsBoolean()) return;
        try {
            if (!NativeCommandBridge.mediaScreen(action, value))
                toast(Text.of(action == 3 ? "跳转未执行" : "媒体屏模块未就绪"));
        } catch (RuntimeException | LinkageError error) { toast(Text.of("媒体屏控制不可用")); }
    }

    void refresh() {
        String value = "";
        try {
            if (!preview && RuntimeBootstrap.loaded()) value = NativeCommandBridge.mediaScreenStatus();
        } catch (RuntimeException | LinkageError ignored) { value = null; }
        if (value == null) value = "";
        boolean loading = value.startsWith("loading:"), playing = value.startsWith("playing:");
        boolean paused = value.startsWith("paused:"), ended = value.startsWith("ended:");
        boolean bound = loading || playing || paused || ended;
        boolean muted = value.endsWith(":video:muted");
        boolean videoSource = bound && (value.endsWith(":video") || muted);
        video = preview || (videoSource && !loading);
        source.setText(Text.of(videoSource ? "视频文件" : value.endsWith(":image") ? "单张图片" :
                bound ? "图片轮播" : "会客室媒体屏"));
        state.setText(preview ? Text.of("预览模式") : playing ? Text.of("播放中") : loading ? Text.of("加载中") :
                paused ? Text.of("已暂停") : ended ? Text.of("播放结束") : value.startsWith("error:") ?
                Text.of("操作失败：") + value.substring(6) : value.isEmpty() ? Text.of("控制不可用") : Text.of("空闲"));
        if (!preview && !value.startsWith("error:")) {
            if (!bound && MediaScreenFiles.issue == MediaScreenFiles.Issue.NO_SELECTION)
                state.setText(Text.of("未选择媒体文件"));
            if (!bound && MediaScreenFiles.issue == MediaScreenFiles.Issue.UNAVAILABLE)
                state.setText(Text.of("媒体读取失败，请重新导入"));
            if (MediaScreenFiles.issue == MediaScreenFiles.Issue.PARTIAL_SLIDES)
                state.append(Text.of(" · 已跳过不可用图片"));
        }
        if (muted && !preview) state.append(Text.of(" · 音轨不可用，已静音"));
        start.setText(Text.of(bound ? "恢复原画" : "开始"));
        start.setSelected(!bound);
        available(start, preview || !value.isEmpty());
        available(stop, preview || bound);
        pause.setText(Text.of(paused || ended ? "继续" : "暂停"));
        pause.setSelected(paused);
        available(pause, preview || playing || paused || ended);
        available(position, video);
        available(seek, video);
    }
}
