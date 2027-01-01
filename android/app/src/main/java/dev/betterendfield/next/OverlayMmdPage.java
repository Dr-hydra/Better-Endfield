package dev.betterendfield.next;

import android.app.Activity;
import android.view.Gravity;
import android.view.MotionEvent;
import android.view.View;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.SeekBar;
import android.widget.TextView;
import org.json.JSONArray;
import org.json.JSONException;
import org.json.JSONObject;

import java.util.ArrayList;
import java.util.Locale;
import java.util.function.BooleanSupplier;

/** Transport, library and keyframes share a single live MMD snapshot. */
final class OverlayMmdPage extends OverlayUi {
    private final boolean preview;
    private final BooleanSupplier canSend;
    private final ArrayList<MmdButton> mmdButtons = new ArrayList<>();
    private final ArrayList<String> workFolders = new ArrayList<>();
    private final ArrayList<TextView> workRows = new ArrayList<>();
    private final TextView mmdSummary, currentWork, mmdTime, mmdMessage, mmdKeys;
    private final SeekBar timeline;
    private final LinearLayout tabs, player, library, keys, choices;
    private final ScrollView viewport;
    private JSONObject mmd = new JSONObject();
    private boolean mmdConnected, seeking;
    private String librarySignature = "";

    OverlayMmdPage(Activity activity, Palette style, boolean preview, BooleanSupplier canSend,
                   ScrollView viewport, LinearLayout body, double seekSeconds) {
        super(activity, style);
        this.preview = preview;
        this.canSend = canSend;
        this.viewport = viewport;
        tabs = strip(action(Text.of("播放器"), () -> select(0)), action(Text.of("作品库"), () -> select(1)),
                     action(Text.of("关键帧"), () -> select(2)));
        body.addView(tabs);
        player = column();
        choices = column();
        keys = column();
        body.addView(player, stacked(7));
        body.addView(choices, stacked(7));
        body.addView(keys, stacked(7));

        LinearLayout header = row();
        currentWork = text("", 14, style.ink());
        currentWork.setSingleLine(); currentWork.setEllipsize(android.text.TextUtils.TruncateAt.END);
        currentWork.setOnClickListener(v -> select(1));
        header.addView(currentWork, weighted(0));
        mmdSummary = text("", 12, style.accent());
        header.addView(mmdSummary);
        player.addView(header, stacked(6));
        LinearLayout clock = row();
        timeline = new SeekBar(activity);
        styleSlider(timeline); timeline.setMax(1000); timeline.setContentDescription(Text.of("MMD 播放进度"));
        clock.addView(timeline, new LinearLayout.LayoutParams(0, dp(44), 1));
        mmdTime = text("00:00 / 00:00", 12, style.muted());
        clock.addView(mmdTime);
        player.addView(clock);
        timeline.setOnTouchListener((view, event) -> {
            if (event.getActionMasked() == MotionEvent.ACTION_CANCEL) seeking = false;
            return false;
        });
        timeline.setOnSeekBarChangeListener(new SeekBar.OnSeekBarChangeListener() {
            @Override public void onProgressChanged(SeekBar bar, int progress, boolean fromUser) {
                if (fromUser) mmdTime.setText(time(duration() * progress / 1000d) + " / " + time(duration()));
                // Accessibility edits don't produce a tracking gesture.
                if (fromUser && !seeking && activeMmd()) sendMmd(4, 0, duration() * progress / 1000d, "");
            }
            @Override public void onStartTrackingTouch(SeekBar bar) {
                seeking = true; bar.getParent().requestDisallowInterceptTouchEvent(true);
            }
            @Override public void onStopTrackingTouch(SeekBar bar) {
                boolean commit = seeking; seeking = false;
                bar.getParent().requestDisallowInterceptTouchEvent(false);
                if (commit && activeMmd()) sendMmd(4, 0, duration() * bar.getProgress() / 1000d, "");
            }
        });
        String step = ModuleSettings.number(seekSeconds) + " " + Text.of("秒");
        player.addView(strip(
                mmdButton("−" + step, 3, 0, -seekSeconds, "", this::activeMmd),
                mmdButton(Text.of("播放"), 1, 0, 0, "", () -> mmd.optInt("state") != 1),
                mmdButton("+" + step, 3, 0, seekSeconds, "", this::activeMmd),
                mmdButton(Text.of("停止"), 2, 0, 0, "", () -> mmd.optInt("state") != 0),
                mmdButton(Text.of("循环"), 7, 0, 0, "", () -> true)));
        player.addView(title(Text.of("镜头模式")), stacked(6));
        player.addView(strip(mmdButton("VMD", 5, 0, 0, "", () -> true),
                mmdButton(Text.of("自由"), 5, 1, 0, "", () -> (mmd.optInt("available") & 8) != 0),
                mmdButton(Text.of("游戏"), 5, 2, 0, "", () -> true)), stacked(4));

        choices.addView(mmdButton(Text.of("不选作品"), 6, 0, 0, "", () -> !mmd.optString("work").isEmpty()));
        library = column();
        choices.addView(library);
        mmdKeys = title("");
        keys.addView(mmdKeys);
        keys.addView(strip(mmdButton(Text.of("记录"), 8, 0, 0, "", this::freeMmd),
                mmdButton(Text.of("播放"), 9, 0, 0, "", () -> freeMmd() && mmd.optInt("keyframe_count") > 0),
                mmdButton(Text.of("清空"), 10, 0, 0, "", () -> freeMmd() && mmd.optInt("keyframe_count") > 0)), stacked(5));
        keys.addView(strip(mmdButton(Text.of("保存"), 11, 0, 0, "", () -> mmd.optInt("keyframe_count") > 0),
                mmdButton(Text.of("读取"), 12, 0, 0, "", () -> true),
                mmdButton(Text.of("运镜"), 13, 0, 0, "", this::freeMmd)), stacked(6));
        keys.addView(mmdButton(Text.of("自由视角"), 14, 0, 0, "", () -> (mmd.optInt("available") & 8) != 0), stacked(6));
        mmdMessage = text("", 12, style.muted());
        body.addView(mmdMessage, stacked(7));
        select(0);
    }

    private void select(int tab) {
        cancel();
        for (int i = 0; i < tabs.getChildCount(); i++) tabs.getChildAt(i).setSelected(tab == i);
        player.setVisibility(tab == 0 ? View.VISIBLE : View.GONE);
        choices.setVisibility(tab == 1 ? View.VISIBLE : View.GONE);
        keys.setVisibility(tab == 2 ? View.VISIBLE : View.GONE);
        viewport.scrollTo(0, 0);
    }

    void cancel() {
        seeking = false;
        timeline.getParent().requestDisallowInterceptTouchEvent(false);
    }

    private final class MmdButton {
        final TextView view; final int type, argument; final BooleanSupplier allowed;
        MmdButton(TextView view, int type, int argument, BooleanSupplier allowed) {
            this.view = view; this.type = type; this.argument = argument; this.allowed = allowed;
        }
        void update() {
            boolean enabled = preview || (mmdConnected && allowed.getAsBoolean());
            available(view, enabled);
            boolean selected = (type == 5 && mmd.optInt("camera_mode") == argument)
                    || (type == 7 && flag(mmd, "loop")) || (type == 14 && freeMmd())
                    || (type == 1 && mmd.optInt("state") == 2);
            view.setSelected(!preview && mmdConnected && selected);
            if (type == 1) view.setText(mmd.optInt("state") == 2 ? Text.of("暂停") : Text.of("播放"));
            if (type == 14) view.setText(freeMmd() ? Text.of("退出自由视角") : Text.of("自由视角"));
        }
    }
    private TextView mmdButton(String title, int type, int argument, double value, String work, BooleanSupplier allowed) {
        TextView button = smallButton(title);
        mmdButtons.add(new MmdButton(button, type, argument, allowed));
        button.setOnClickListener(v -> { if (preview || (mmdConnected && allowed.getAsBoolean())) sendMmd(type, argument, value, work); });
        return button;
    }
    private boolean activeMmd() { return mmd.optInt("state") == 2 || mmd.optInt("state") == 3; }
    private boolean freeMmd() { return flag(mmd, "free_camera_active"); }
    private double duration() { return finiteNumber(mmd.optString("duration"), 0f, 0f, Float.MAX_VALUE); }
    private static boolean flag(JSONObject value, String key) { return value.optBoolean(key, false) || value.optInt(key, 0) != 0; }
    private static String time(double seconds) {
        long value = (long) Math.max(0d, seconds);
        return String.format(Locale.ROOT, "%02d:%02d", value / 60, value % 60);
    }
    private void sendMmd(int type, int argument, double value, String work) {
        if (!canSend.getAsBoolean() || !mmdConnected) return;
        try {
            JSONObject command = new JSONObject().put("type", type).put("argument", argument)
                    .put("value", value).put("text", work);
            if (!NativeCommandBridge.mmdCommand(command.toString())) toast(Text.of("MMD 指令被拒绝或队列已满"));
        } catch (JSONException | RuntimeException | LinkageError error) { toast(Text.of("MMD 控制桥不可用")); }
    }
    void refresh(RuntimeSnapshot snapshot) {
        mmdConnected = false;
        if (!preview && RuntimeBootstrap.loaded()) {
            try {
                String json = NativeCommandBridge.mmdStatus();
                if (json != null && json.length() <= 1048576) {
                    JSONObject next = new JSONObject(json);
                    if (next.has("state")) { mmd = next; mmdConnected = snapshot.ready("betterendfieldnext.camera"); }
                }
            } catch (JSONException | RuntimeException | LinkageError error) { /* Disabled until the next valid observation. */ }
        }
        if (!mmdConnected) mmd = new JSONObject();
        int state = mmd.optInt("state");
        String stateText = state == 1 ? Text.of("加载中") : state == 2 ? Text.of("播放中") : state == 3 ? Text.of("已暂停") : Text.of("空闲");
        mmdSummary.setText(preview ? Text.of("预览模式") : mmdConnected ? stateText : Text.of("等待 MMD 运行状态"));
        JSONArray works = mmd.optJSONArray("library");
        String signature = (preview ? "preview:" : mmdConnected ? "connected:" : "waiting:")
                + (works == null ? "[]" : works.toString());
        if (!signature.equals(librarySignature)) {
            librarySignature = signature; library.removeAllViews(); workRows.clear(); workFolders.clear();
            if (works != null) for (int i = 0; i < works.length(); i++) {
                JSONObject work = works.optJSONObject(i); if (work == null) continue;
                String folder = work.optString("folder"); if (folder.isEmpty()) continue;
                TextView item = smallButton(work.optString("name", folder)); item.setPadding(dp(6), dp(4), dp(6), dp(4));
                item.setGravity(Gravity.CENTER_VERTICAL); item.setContentDescription(Text.of("选择作品 ") + work.optString("name", folder));
                item.setOnClickListener(v -> { sendMmd(6, 0, 0, folder); select(0); });
                library.addView(item, stacked(4)); workRows.add(item); workFolders.add(folder);
            }
            if (workRows.isEmpty()) library.addView(text(preview ? Text.of("预览不读取作品库。") : mmdConnected
                    ? Text.of("还没有作品。请在管理器的 MMD 作品库中导入。") : Text.of("连接后显示已安装作品。"), 12, style.muted()), stacked(8));
        }
        String selected = Text.of("未选择作品");
        for (int i = 0; i < workRows.size(); i++) {
            boolean current = workFolders.get(i).equals(mmd.optString("work"));
            workRows.get(i).setSelected(current);
            workRows.get(i).setEnabled(mmdConnected);
            if (current) selected = workRows.get(i).getText().toString();
        }
        currentWork.setText(selected);
        double seconds = finiteNumber(mmd.optString("seconds"), 0f, 0f, (float) duration());
        if (!seeking) {
            timeline.setProgress(duration() <= 0 ? 0 : (int) Math.round(seconds / duration() * 1000));
            mmdTime.setText(time(seconds) + " / " + time(duration()));
        }
        boolean canSeek = preview || (mmdConnected && activeMmd() && duration() > 0);
        if (!canSeek && seeking) { seeking = false; timeline.getParent().requestDisallowInterceptTouchEvent(false); }
        available(timeline, canSeek);
        mmdKeys.setText(Text.of("机位 · ") + mmd.optInt("keyframe_count") + Text.of(" 个"));
        String message = mmdMessage();
        if (activeMmd() && mmd.optBoolean("terrain_requested") && !mmd.optBoolean("terrain_available"))
            message += Text.of("\n地形跟随未启用 · ") + mmd.optString("terrain_reason", Text.of("接口不可用，继续普通动作播放"));
        mmdMessage.setVisibility(message.isEmpty() ? View.GONE : View.VISIBLE);
        mmdMessage.setText(message);
        for (MmdButton button : mmdButtons) button.update();
    }
    private String mmdMessage() {
        String[] messages = {"", Text.of("正在加载"), Text.of("开始播放"), Text.of("已暂停"), Text.of("已停止"), Text.of("播放完成"), Text.of("请先选择作品"), Text.of("作品配置无法读取"),
                Text.of("没有可播放的内容，请检查动作 / 镜头 / 音乐开关"), Text.of("动作加载失败"), Text.of("镜头加载失败"), Text.of("音乐加载失败"),
                Text.of("音乐模块未加载"), Text.of("自由镜头未启用"), Text.of("角色动作未启用"), Text.of("已切换镜头模式"), Text.of("已选择作品"), Text.of("已切换循环"),
                Text.of("独立表情不可用，继续播放身体动作")};
        int code = mmd.optInt("message_code"); String detail = mmd.optString("message");
        String message = code >= 0 && code < messages.length ? messages[code] : "";
        return detail.isEmpty() ? message : message.isEmpty() ? detail : message + " · " + detail;
    }
    private static float finiteNumber(String text, float fallback, float min, float max) {
        try { float value = Float.parseFloat(text); return Float.isFinite(value) ? Math.max(min, Math.min(max, value)) : fallback; }
        catch (NumberFormatException | NullPointerException invalid) { return fallback; }
    }
}
