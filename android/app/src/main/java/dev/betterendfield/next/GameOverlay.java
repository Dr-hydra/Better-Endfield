package dev.betterendfield.next;

import android.app.Activity;
import android.app.AlertDialog;
import android.app.Application;
import android.content.Intent;
import android.content.SharedPreferences;
import android.graphics.Color;
import android.os.Build;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.view.Gravity;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewConfiguration;
import android.view.ViewGroup;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.SeekBar;
import android.widget.TextView;
import android.widget.Switch;

import java.util.ArrayList;
import java.util.HashMap;
import java.util.Map;
import java.util.Locale;
import java.util.HashSet;
import java.util.Set;
import java.util.function.Supplier;
import org.json.JSONArray;
import org.json.JSONException;
import org.json.JSONObject;

/** The game keeps the touch, focus and window lifecycle. Only the model viewport is hosted remotely. */
final class GameOverlay extends OverlayUi {
    private static final int QUICK = 0, CAMERA = 1, GLOBAL_FOV = 2, MMD = 3, MODELS = 4, MEDIA = 5;
    private static float savedX = .02f, savedY = .32f;
    private static boolean sessionDismissed, savedLarge;
    private static int savedTab = QUICK;

    private final boolean preview;
    private final Supplier<SharedPreferences> settings;
    private final Handler main = new Handler(Looper.getMainLooper());
    private final FrameLayout host;
    private final ControlIcon handle;
    private final LinearLayout panel, navigation, page, header, body;
    private final ScrollView content, rail;
    private final ArrayList<View> heldControls = new ArrayList<>();
    private final Set<Integer> heldKeys = new HashSet<>();
    private final ArrayList<DragTouch> dragGestures = new ArrayList<>();
    private final ArrayList<Runnable> cancelGestures = new ArrayList<>();
    private final Set<String> expandedModels = new HashSet<>();

    private OverlayMediaPage media;
    private OverlayMmdPage player;
    private OverlaySettingsPage settingsPage;
    private OverlayModelSurface modelSurface;
    private String modelCharacter = "";
    private boolean simpleModels, syncingSwitches;
    private TextView status, summary, frozenNotice, probeCapture, probeFile;
    private int shownProbeLevel;
    private Switch hudSwitch, pauseSwitch, cameraSwitch;
    private CameraSlider speedSlider, fovSlider;
    private float cameraSpeed = 5f, cameraFov = 60f;
    private RuntimeSnapshot snapshot = RuntimeSnapshot.offline();
    private OverlayFeatures shown = OverlayFeatures.off();
    private String shownLanguage = "";
    private boolean resumed, closed, details, bridgeError, movementAllowed, large;
    private int selectedTab;
    private boolean autoSnap, docked;
    private OverlayGeometry.Rect lastSafeArea;
    private float x = savedX, y = savedY;
    private float panelX = Float.NaN, panelY;
    private final Runnable pulse = new Runnable() {
        @Override public void run() {
            if (!resumed || closed) return;
            if (!preview && sessionDismissed) { remove(); return; }
            reconcileHost();
            OverlayFeatures current = readFeatures();
            if (!current.panel() && !preview) { pause(); return; }
            // The model configuration may finish preparing after the panel opens.
            if (!current.equals(shown) || !AppLanguage.tag().equals(shownLanguage) ||
                    (!preview && shownProbeLevel != BemInstalledResources.probeLevel)) rebuild();
            else if (isOpen() || (!preview && OverlaySettingsPage.probePending())) refreshState();
            main.postDelayed(this, 500);
        }
    };

    static void install(Application app, ClassLoader ignored, Supplier<SharedPreferences> settings) {
        // Don't gate Activity lifecycle registration on Unity's lazy class loading.
        app.registerActivityLifecycleCallbacks(new Application.ActivityLifecycleCallbacks() {
            final Map<Activity, GameOverlay> surfaces = new HashMap<>();
            @Override public void onActivityResumed(Activity activity) {
                try {
                    OverlayFeatures current = OverlayFeatures.read(settings.get());
                    GameOverlay deck = surfaces.get(activity);
                    if (current.panel() && !sessionDismissed && deck == null) {
                        deck = new GameOverlay(activity, false, settings);
                        surfaces.put(activity, deck);
                    }
                    if (deck != null) deck.resume(current.panel());
                    if (RuntimeBootstrap.loaded()) NativeCommandBridge.foreground(true);
                } catch (RuntimeException | LinkageError error) {
                    android.util.Log.e("BetterEndfieldNext.Overlay", "resume failed", error);
                }
            }
            @Override public void onActivityPaused(Activity activity) {
                GameOverlay deck = surfaces.get(activity);
                if (deck != null) deck.pause();
                try { if (RuntimeBootstrap.loaded()) NativeCommandBridge.foreground(false); }
                catch (RuntimeException | LinkageError error) { android.util.Log.e("BetterEndfieldNext.Overlay", "suspend bridge failed", error); }
            }
            @Override public void onActivityDestroyed(Activity activity) {
                GameOverlay deck = surfaces.remove(activity);
                if (deck != null) deck.remove();
            }
            @Override public void onActivityCreated(Activity a, Bundle b) { }
            @Override public void onActivityStarted(Activity a) { }
            @Override public void onActivityStopped(Activity a) { }
            @Override public void onActivitySaveInstanceState(Activity a, Bundle b) { }
        });
    }

    GameOverlay(Activity activity, boolean preview) {
        this(activity, preview, () -> FrameworkSettings.open(activity));
        resume(true);
    }
    private GameOverlay(Activity activity, boolean preview, Supplier<SharedPreferences> settings) {
        super(activity, Palette.DARK);
        this.preview = preview;
        this.settings = settings;
        selectedTab = preview ? QUICK : savedTab;
        large = !preview && savedLarge;
        host = new FrameLayout(activity) {
            @Override public void onWindowFocusChanged(boolean focused) {
                super.onWindowFocusChanged(focused);
                if (!focused) releaseHeldKeys();
                // Focus can leave for our diagnostics dialog: release input,
                // but only Activity pause suspends the camera/world state.
            }
            @Override protected void onDetachedFromWindow() {
                releaseHeldKeys();
                super.onDetachedFromWindow();
            }
        };
        host.setClipChildren(true);
        host.setClickable(false); // Outside the deck, touches belong to the game.
        host.setMotionEventSplittingEnabled(true);
        handle = new ControlIcon(activity, ControlIcon.HANDLE, style.accent());
        handle.setBackground(surface(style.tile(), 16, style.line()));
        handle.setElevation(dp(8));
        handle.setPadding(dp(11), dp(11), dp(11), dp(11));
        handle.setImportantForAccessibility(View.IMPORTANT_FOR_ACCESSIBILITY_YES);
        handle.setContentDescription(Text.of("快捷控制，点按展开，拖动移动"));
        handle.setOnClickListener(view -> toggle());
        handle.setOnTouchListener(new DragTouch(true));
        host.addView(handle, new FrameLayout.LayoutParams(dp(48), dp(48)));
        panel = row();
        panel.setGravity(Gravity.TOP);
        panel.setClickable(true);
        panel.setElevation(dp(10));
        panel.setClipToOutline(true);
        rail = new ScrollView(activity);
        rail.setFillViewport(true);
        rail.setVerticalScrollBarEnabled(false);
        navigation = column();
        navigation.setPadding(dp(6), dp(6), dp(6), dp(6));
        rail.addView(navigation);
        panel.addView(rail, new LinearLayout.LayoutParams(dp(72), -1));
        page = column();
        header = row();
        page.addView(header, height(50));
        body = column();
        content = new ScrollView(activity);
        content.setVerticalScrollBarEnabled(true);
        content.setMotionEventSplittingEnabled(true);
        content.addView(body);
        page.addView(content, new LinearLayout.LayoutParams(-1, 0, 1));
        panel.addView(page, new LinearLayout.LayoutParams(0, -1, 1));
        panel.setVisibility(preview ? View.VISIBLE : View.GONE);
        host.addView(panel, new FrameLayout.LayoutParams(dp(560), dp(390)));
        host.setOnApplyWindowInsetsListener((view, insets) -> {
            if (Build.VERSION.SDK_INT >= 30) {
                android.graphics.Insets safe = insets.getInsets(android.view.WindowInsets.Type.systemBars()
                        | android.view.WindowInsets.Type.displayCutout() | android.view.WindowInsets.Type.ime());
                host.setPadding(safe.left, safe.top, safe.right, safe.bottom);
            } else {
                android.view.DisplayCutout cutout = insets.getDisplayCutout();
                host.setPadding(Math.max(insets.getSystemWindowInsetLeft(), cutout == null ? 0 : cutout.getSafeInsetLeft()),
                        Math.max(insets.getSystemWindowInsetTop(), cutout == null ? 0 : cutout.getSafeInsetTop()),
                        Math.max(insets.getSystemWindowInsetRight(), cutout == null ? 0 : cutout.getSafeInsetRight()),
                        Math.max(insets.getSystemWindowInsetBottom(), cutout == null ? 0 : cutout.getSafeInsetBottom()));
            }
            host.post(this::position); return insets;
        });
        host.addOnLayoutChangeListener((v,l,t,r,b,ol,ot,or,ob) -> position());
        if (preview) {
            cameraSpeed = finiteNumber(ModuleSettings.getCameraSpeed(activity), 5f, ModuleSettings.SPEED_MINIMUM, ModuleSettings.SPEED_MAXIMUM);
            cameraFov = finiteNumber(ModuleSettings.getCameraFieldOfView(activity), 60f, ModuleSettings.FOV_MINIMUM, ModuleSettings.FOV_MAXIMUM);
        }
    }

    private boolean isOpen() { return resumed && !closed && panel.getVisibility() == View.VISIBLE; }

    private void resume(boolean visible) {
        if (!visible || closed || (!preview && sessionDismissed)) { pause(); return; }
        resumed = true;
        host.setVisibility(View.VISIBLE);
        main.removeCallbacks(pulse);
        reconcileHost();
        rebuild();
        main.post(pulse);
        OverlaySettingsClient.call(activity, "read_panel_style", null, null, reply -> {
            if (!resumed || closed || !reply.getBoolean("ok")) return;
            Palette next = Palette.from(reply);
            if (!next.equals(style)) {
                style = next;
                rebuild();
            }
        });
    }

    private void pause() {
        resumed = false;
        main.removeCallbacks(pulse);
        clearPage();
        host.setVisibility(View.GONE);
    }
    private void reconcileHost() {
        if (!(activity.getWindow().getDecorView() instanceof ViewGroup)) return;
        ViewGroup root = (ViewGroup) activity.getWindow().getDecorView();
        if (host.getParent() != root) {
            releaseHeldKeys();
            if (host.getParent() instanceof ViewGroup) ((ViewGroup) host.getParent()).removeView(host);
            root.addView(host, new ViewGroup.LayoutParams(-1, -1)); host.requestApplyInsets();
            if (modelSurface != null) rebuild();
        }
        // SDKs can replace Activity content or append their own surface later.
        // This check only runs while resumed, not from an immortal background task.
        if (root.indexOfChild(host) != root.getChildCount() - 1) host.bringToFront();
    }
    private void toggle() {
        panel.animate().cancel();
        if (isOpen()) {
            clearPage();
            panel.setVisibility(View.GONE);
            panel.setAlpha(1f);
            if (autoSnap) snapToEdge();
        } else {
            setDocked(false);
            panel.setVisibility(View.VISIBLE);
            rebuild();
            panel.setAlpha(0f);
            panel.animate().alpha(1f).setDuration(120).start();
        }
        position();
    }

    private void clearPage() {
        releaseHeldKeys();
        if (settingsPage != null) {
            modelCharacter = settingsPage.character();
            settingsPage.close();
            settingsPage = null;
        }
        if (media != null) media.close();
        if (modelSurface != null) {
            modelSurface.close();
            page.removeView(modelSurface);
            modelSurface = null;
        }
        content.setVisibility(View.VISIBLE);
        media = null; player = null;
        speedSlider = fovSlider = null;
        cameraSwitch = hudSwitch = pauseSwitch = null;
        summary = frozenNotice = probeCapture = probeFile = null;
        cancelGestures.clear(); heldControls.clear();
        dragGestures.removeIf(gesture -> !gesture.clickable);
        body.removeAllViews(); header.removeAllViews(); navigation.removeAllViews();
    }

    private void rebuild() {
        clearPage();
        shown = readFeatures();
        shownLanguage = AppLanguage.tag();
        shownProbeLevel = preview ? BemInstalledResources.validProbeLevel(
                FrameworkSettings.open(activity).getInt(BemInstaller.PROBE_LEVEL, 0)) : BemInstalledResources.probeLevel;
        handle.tint(style.accent());
        handle.setBackground(surface(style.tile(), docked ? 7 : 15, style.line()));
        handle.setContentDescription(Text.of("快捷控制，点按展开，拖动移动"));
        panel.setBackground(surface(style.bg(), style.radius() + 6, style.line()));
        if (!isOpen()) return;
        if (!hasTab(selectedTab)) selectedTab = QUICK;
        addNavigation(QUICK, Text.of("快捷控制"), ControlIcon.HANDLE);
        addNavigation(CAMERA, Text.of("自由镜头"), ControlIcon.CAMERA);
        addNavigation(GLOBAL_FOV, Text.of("游戏视野"), ControlIcon.EYE);
        addNavigation(MMD, "MMD", ControlIcon.MMD);
        addNavigation(MODELS, Text.of("模型管理"), ControlIcon.MODELS);
        addNavigation(MEDIA, Text.of("媒体屏"), ControlIcon.MEDIA);
        buildHeader();
        switch (selectedTab) {
            case QUICK -> addQuickControls();
            case CAMERA -> addCameraControls();
            case MMD -> player = new OverlayMmdPage(activity, style, preview, this::canSend, content, body);
            case MEDIA -> media = new OverlayMediaPage(activity, style, preview, this::canSend, body);
            case MODELS, GLOBAL_FOV -> {
                if (selectedTab == MODELS && Build.VERSION.SDK_INT >= 30 && !simpleModels) {
                    content.setVisibility(View.GONE);
                    modelSurface = new OverlayModelSurface(activity, preview, () -> {
                        if (isOpen() && selectedTab == MODELS) { simpleModels = true; rebuild(); }
                    });
                    page.addView(modelSurface, new LinearLayout.LayoutParams(-1, 0, 1));
                } else {
                    settingsPage = new OverlaySettingsPage(activity, style, selectedTab == MODELS, preview, expandedModels, modelCharacter);
                    body.addView(settingsPage.root, stacked(0));
                }
            }
        }
        content.scrollTo(0, 0);
        refreshState();
        host.post(this::position);
    }

    private boolean hasTab(int tab) {
        return switch (tab) {
            case CAMERA -> preview || shown.freeCamera();
            case MMD -> preview || shown.mmd();
            case QUICK, GLOBAL_FOV, MODELS, MEDIA -> true;
            default -> false;
        };
    }

    private void addNavigation(int tab, String label, int kind) {
        if (!hasTab(tab)) return;
        boolean selected = tab == selectedTab;
        LinearLayout item = column();
        item.setGravity(Gravity.CENTER);
        item.setPadding(dp(1), dp(3), dp(1), dp(3));
        item.setBackground(selected ? surface(style.signal(), style.radius(), Color.TRANSPARENT) : buttonBackground());
        item.setSelected(selected);
        item.setContentDescription(label);
        item.setImportantForAccessibility(View.IMPORTANT_FOR_ACCESSIBILITY_YES);
        int color = selected ? style.onSignal() : style.muted();
        item.addView(new ControlIcon(activity, kind, color), new LinearLayout.LayoutParams(dp(21), dp(21)));
        TextView name = text(label, 10, color);
        name.setGravity(Gravity.CENTER); name.setMaxLines(2);
        name.setImportantForAccessibility(View.IMPORTANT_FOR_ACCESSIBILITY_NO);
        item.addView(name, stacked(3));
        item.setOnClickListener(v -> {
            if (selectedTab == tab) return;
            selectedTab = tab;
            if (!preview) savedTab = tab;
            rebuild();
        });
        LinearLayout.LayoutParams params = new LinearLayout.LayoutParams(-1, dp(49), 1);
        if (navigation.getChildCount() > 0) params.topMargin = dp(5);
        navigation.addView(item, params);
        if (selected) item.post(() -> {
            if (item.getParent() != navigation) return;
            if (item.getBottom() > rail.getHeight() + rail.getScrollY()) rail.scrollTo(0, item.getBottom() - rail.getHeight() + dp(5));
            else if (item.getTop() < rail.getScrollY()) rail.scrollTo(0, item.getTop() - dp(5));
        });
    }

    private void buildHeader() {
        String title = switch (selectedTab) {
            case CAMERA -> Text.of("自由镜头");
            case GLOBAL_FOV -> Text.of("游戏视野");
            case MMD -> Text.of("MMD 控制台");
            case MODELS -> Text.of("模型管理");
            case MEDIA -> Text.of("媒体屏");
            default -> Text.of("快捷控制");
        };
        LinearLayout drag = column();
        drag.setGravity(Gravity.CENTER_VERTICAL);
        drag.setContentDescription(Text.of("拖动标题移动悬浮窗"));
        drag.setOnTouchListener(new DragTouch(false));
        TextView name = text(title, 16, style.ink());
        name.setMaxLines(1); name.setEllipsize(android.text.TextUtils.TruncateAt.END);
        drag.addView(name);
        status = text("", 11, style.accent());
        status.setMaxLines(1); status.setEllipsize(android.text.TextUtils.TruncateAt.END);
        drag.addView(status, stacked(1));
        header.addView(drag, new LinearLayout.LayoutParams(0, -1, 1));
        if (selectedTab == MODELS && Build.VERSION.SDK_INT >= 30) {
            TextView simple = action(Text.of(simpleModels ? "卡片" : "简版"), () -> {
                simpleModels = !simpleModels;
                rebuild();
            });
            simple.setMinWidth(dp(46)); simple.setMinimumHeight(dp(38));
            simple.setPadding(dp(8), 0, dp(8), 0);
            header.addView(simple);
        }
        windowAction(large ? ControlIcon.RESTORE : ControlIcon.EXPAND, Text.of(large ? "还原大小" : "放大悬浮窗"), () -> {
            releaseHeldKeys();
            large = !large;
            if (!preview) savedLarge = large;
            header.removeAllViews();
            dragGestures.removeIf(gesture -> !gesture.clickable);
            buildHeader();
            position();
            refreshState();
        });
        if (!preview) windowAction(ControlIcon.COLLAPSE, Text.of("收起悬浮窗"), this::toggle);
        windowAction(preview ? ControlIcon.DONE : ControlIcon.CLOSE,
                Text.of(preview ? "完成" : "本次关闭悬浮窗，保留功能状态，游戏重启后可再次出现"), () -> {
                    if (!preview) sessionDismissed = true;
                    remove();
                });
    }

    private void windowAction(int kind, String label, Runnable action) {
        ControlIcon icon = new ControlIcon(activity, kind, style.ink());
        icon.setImportantForAccessibility(View.IMPORTANT_FOR_ACCESSIBILITY_YES);
        icon.setContentDescription(label);
        icon.setPadding(dp(10), dp(10), dp(10), dp(10));
        icon.setBackground(buttonBackground());
        icon.setOnClickListener(v -> action.run());
        LinearLayout.LayoutParams params = new LinearLayout.LayoutParams(dp(39), dp(39));
        params.leftMargin = dp(5);
        header.addView(icon, params);
    }

    private void addQuickControls() {
        if (preview || shown.hideHud()) {
            hudSwitch = runtimeToggle(Text.of("隐藏 HUD"), Hotkeys.HIDE_HUD);
            body.addView(switchRow(Text.of("隐藏 HUD"), ControlIcon.HUD, hudSwitch), stacked(2));
        }
        if (preview || shown.worldPause()) {
            pauseSwitch = runtimeToggle(Text.of("冻结时间"), Hotkeys.WORLD_PAUSE);
            body.addView(switchRow(Text.of("冻结时间"), ControlIcon.PAUSE, pauseSwitch), stacked(7));
            frozenNotice = text(Text.of("冻结时间可独立使用。关闭悬浮窗会保留冻结状态；请先点按恢复，或在设置中关闭后重启游戏。"),
                    12, style.accent());
            body.addView(frozenNotice, stacked(6));
        }
        if (preview || shown.freeCamera()) {
            cameraSwitch = runtimeToggle(Text.of("自由镜头"), Hotkeys.FREE_CAMERA);
            body.addView(switchRow(Text.of("自由镜头"), ControlIcon.CAMERA, cameraSwitch), stacked(7));
        }
        if (shownProbeLevel > 0) {
            probeCapture = action(probeLabel(), () -> {
                if (preview) { toast(Text.of("预览模式")); return; }
                OverlaySettingsPage.requestProbe(activity);
            });
            body.addView(probeCapture, stacked(7));
            probeFile = action("", () -> OverlaySettingsPage.copyProbePath(activity, snapshot.probeFile()));
            probeFile.setVisibility(View.GONE);
            body.addView(probeFile, stacked(5));
        }
        summary = text("", 13, style.muted());
        summary.setOnLongClickListener(v -> { showDiagnostics(); return true; });
        body.addView(summary, stacked(12));
        body.addView(strip(action(Text.of("增强设置"), this::openSettings),
                action(Text.of("运行状态"), this::showDiagnostics)), stacked(9));
    }

    private String probeLabel() {
        return Text.of("导出在场角色") + " · " + Text.of(switch (shownProbeLevel) {
            case 1 -> "基础信息";
            case 2 -> "渲染详情";
            default -> "完整诊断";
        });
    }

    private Switch runtimeToggle(String title, int key) {
        Switch button = toggle(title);
        button.setOnCheckedChangeListener((v, on) -> {
            if (!syncingSwitches && !preview) send(key, NativeCommandBridge.KEY_PULSE);
        });
        return button;
    }

    private void updateSwitch(Switch view, boolean ready, boolean on) {
        if (view == null || preview) return;
        available(view, ready);
        syncingSwitches = true;
        try { view.setChecked(on); }
        finally { syncingSwitches = false; }
    }

    private OverlayFeatures readFeatures() {
        try {
            SharedPreferences current = settings.get();
            if (current == null) return OverlayFeatures.off();
            AppLanguage.read(current);
            applyAppearance(ModuleSettings.getOverlayAppearance(current));
            return OverlayFeatures.read(current);
        }
        catch (RuntimeException unavailable) { return OverlayFeatures.off(); }
    }
    void refreshAppearance() {
        if (closed) return;
        try { applyAppearance(ModuleSettings.getOverlayAppearance(settings.get())); }
        catch (RuntimeException unavailable) { /* Retain the last usable appearance. */ }
    }
    private void applyAppearance(ModuleSettings.OverlayAppearance appearance) {
        // The host alpha also covers the icon; panel's expand animation remains relative to it.
        host.setAlpha(appearance.alpha());
        boolean enableSnap = appearance.autoSnap() && !autoSnap;
        boolean disableSnap = !appearance.autoSnap() && autoSnap;
        autoSnap = appearance.autoSnap();
        if (enableSnap && !isOpen() && dragGestures.stream().noneMatch(gesture -> gesture.pointer >= 0)) snapToEdge();
        if (disableSnap) { setDocked(false); position(); }
    }
    private void snapToEdge() {
        if (!autoSnap || dragGestures.stream().anyMatch(gesture -> gesture.pointer >= 0)) return;
        releaseHeldKeys();
        savedX = x = OverlayGeometry.nearestHorizontalEdge(x);
        clearPage();
        panel.animate().cancel(); panel.setAlpha(1); panel.setVisibility(View.GONE);
        setDocked(true);
        position();
    }
    private void setDocked(boolean compact) {
        if (docked == compact) return;
        docked = compact;
        // ControlIcon draws within the padding, so the tag's mark scales down to 16dp.
        int horizontal = dp(compact ? 4 : 11), vertical = dp(compact ? 12 : 11);
        handle.setPadding(horizontal, vertical, horizontal, vertical);
        handle.setBackground(surface(style.tile(), compact ? 7 : 15, style.line()));
    }
    private final class DragTouch implements View.OnTouchListener {
        final boolean clickable;
        float downX, downY, originX, originY; boolean moved; int pointer = -1;
        DragTouch(boolean clickable) { this.clickable = clickable; dragGestures.add(this); }
        void cancel() { pointer = -1; }
        void finish(View view, boolean allowClick) {
            boolean click = pointer >= 0 && !moved && clickable && allowClick;
            boolean drag = pointer >= 0 && moved;
            pointer = -1;
            if (view.getParent() != null) view.getParent().requestDisallowInterceptTouchEvent(false);
            if (drag && clickable) snapToEdge();
            if (click) view.performClick();
        }
        @Override public boolean onTouch(View view, MotionEvent event) {
            switch (event.getActionMasked()) {
                case MotionEvent.ACTION_DOWN:
                    pointer = event.getPointerId(0); downX = event.getRawX(); downY = event.getRawY();
                    OverlayGeometry.Rect start = clickable ? geometry().handle() : geometry().panel();
                    originX = start.left(); originY = start.top(); moved = false;
                    view.getParent().requestDisallowInterceptTouchEvent(true); return true;
                case MotionEvent.ACTION_MOVE:
                    if (pointer < 0 || event.findPointerIndex(pointer) != 0) return true;
                    float dx = event.getRawX() - downX, dy = event.getRawY() - downY;
                    if (!moved && Math.hypot(dx, dy) > ViewConfiguration.get(activity).getScaledTouchSlop()) {
                        moved = true;
                        if (docked) {
                            setDocked(false); position();
                            OverlayGeometry.Rect restored = geometry().handle();
                            originX = restored.left(); originY = restored.top();
                        }
                    }
                    if (moved) {
                        OverlayGeometry.Layout geometry = geometry();
                        if (clickable) {
                            panelX = Float.NaN;
                            x = OverlayGeometry.normalized(originX + dx, geometry.safe().left(), geometry.safe().width(), geometry.handle().width());
                            y = OverlayGeometry.normalized(originY + dy, geometry.safe().top(), geometry.safe().height(), geometry.handle().height());
                            savedX = x; savedY = y;
                        } else {
                            panelX = OverlayGeometry.normalized(originX + dx, geometry.safe().left(), geometry.safe().width(), geometry.panel().width());
                            panelY = OverlayGeometry.normalized(originY + dy, geometry.safe().top(), geometry.safe().height(), geometry.panel().height());
                        }
                        position();
                    }
                    return true;
                case MotionEvent.ACTION_POINTER_UP:
                    if (event.getPointerId(event.getActionIndex()) != pointer) return true;
                    finish(view, false); return true;
                case MotionEvent.ACTION_UP:
                    finish(view, true); return true;
                case MotionEvent.ACTION_CANCEL:
                    finish(view, false); return true;
                default: return true;
            }
        }
    }
    private final class CameraSlider extends LinearLayout {
        final SeekBar bar;
        final TextView label;
        final String title, unit;
        final float minimum, maximum;
        final boolean speed;
        boolean tracking;
        CameraSlider(String title, String unit, float minimum, float maximum, boolean speed) {
            super(activity); this.title = title; this.unit = unit; this.minimum = minimum;
            this.maximum = maximum; this.speed = speed;
            setOrientation(VERTICAL); label = text("", 12, style.accent()); addView(label);
            bar = new SeekBar(activity); styleSlider(bar); bar.setMax(1000); bar.setContentDescription(title);
            addView(bar, new LinearLayout.LayoutParams(-1, dp(36)));
            bar.setOnSeekBarChangeListener(new SeekBar.OnSeekBarChangeListener() {
                @Override public void onProgressChanged(SeekBar seekBar, int progress, boolean fromUser) {
                    float value = minimum + (maximum - minimum) * progress / 1000f;
                    label.setText(String.format(Locale.ROOT, "%s  %.1f%s", title, value, unit));
                    if (!fromUser) return;
                    if (speed) cameraSpeed = value; else cameraFov = value;
                    if (!canSend() || !snapshot.cameraAvailable(1)) return;
                    try { NativeCommandBridge.cameraValues(speed ? value : Float.NaN, speed ? Float.NaN : value); }
                    catch (RuntimeException | LinkageError error) { bridgeError = true; }
                }
                @Override public void onStartTrackingTouch(SeekBar seekBar) {
                    tracking = true; seekBar.getParent().requestDisallowInterceptTouchEvent(true);
                }
                @Override public void onStopTrackingTouch(SeekBar seekBar) {
                    tracking = false; seekBar.getParent().requestDisallowInterceptTouchEvent(false);
                }
            });
            update();
        }
        void update() {
            if (!tracking) bar.setProgress(Math.round(((speed ? cameraSpeed : cameraFov) - minimum) / (maximum - minimum) * 1000f));
            boolean available = preview || snapshot.cameraAvailable(1);
            bar.setEnabled(available); setAlpha(available ? 1f : 0.55f);
            // setProgress(0) need not invoke the listener.
            label.setText(String.format(Locale.ROOT, "%s  %.1f%s", title,
                    minimum + (maximum - minimum) * bar.getProgress() / 1000f, unit));
        }
    }
    private static float finiteNumber(String text, float fallback, float min, float max) {
        try { float value = Float.parseFloat(text); return Float.isFinite(value) ? Math.max(min, Math.min(max, value)) : fallback; }
        catch (NumberFormatException | NullPointerException invalid) { return fallback; }
    }
    private void addCameraControls() {
        LinearLayout top = row();
        cameraSwitch = runtimeToggle(Text.of("自由镜头"), Hotkeys.FREE_CAMERA);
        top.addView(switchRow(Text.of("自由镜头"), ControlIcon.CAMERA, cameraSwitch),
                new LinearLayout.LayoutParams(0, -2, 1.85f));
        if (!details) top.addView(cameraAction(Text.of("运镜"), 13), cell(7));
        TextView frames = action(Text.of(details ? "镜头控制" : "关键帧"), () -> { details = !details; rebuild(); });
        top.addView(frames, cell(7));
        body.addView(top);
        speedSlider = new CameraSlider(Text.of("移动速度"), "", ModuleSettings.SPEED_MINIMUM, ModuleSettings.SPEED_MAXIMUM, true);
        fovSlider = new CameraSlider("FOV", "°", ModuleSettings.FOV_MINIMUM, ModuleSettings.FOV_MAXIMUM, false);
        body.addView(strip(speedSlider, fovSlider), stacked(7));
        if (details) {
            body.addView(strip(cameraAction(Text.of("添加帧"), 8), cameraAction(Text.of("播放帧"), 9),
                    cameraAction(Text.of("清空帧"), 10)), stacked(8));
            body.addView(strip(cameraAction(Text.of("保存机位"), 11), cameraAction(Text.of("读取机位"), 12),
                    cameraAction(Text.of("运镜"), 13)), stacked(6));
            body.addView(stopButton(), stacked(6));
            return;
        }
        OverlayCameraPad.Input input = new OverlayCameraPad.Input() {
            @Override public void key(int key, int action) { send(key, action); }
            @Override public void look(int dx, int dy) {
                if (!canSend() || !snapshot.cameraActive(1)) return;
                try { NativeCommandBridge.look(dx, dy); }
                catch (RuntimeException | LinkageError error) { bridgeError = true; }
            }
        };
        LinearLayout pads = row();
        pads.addView(cameraPad(true, input), new LinearLayout.LayoutParams(0, dp(106), 1));
        LinearLayout height = column();
        height.addView(hold(Text.of("升"), Hotkeys.MOVE_UP), height(49));
        LinearLayout.LayoutParams down = height(49); down.topMargin = dp(7);
        height.addView(hold(Text.of("降"), Hotkeys.MOVE_DOWN), down);
        LinearLayout.LayoutParams lift = new LinearLayout.LayoutParams(dp(47), -2);
        lift.leftMargin = lift.rightMargin = dp(7);
        pads.addView(height, lift);
        pads.addView(cameraPad(false, input), new LinearLayout.LayoutParams(0, dp(106), 1));
        body.addView(pads, stacked(4));
        body.addView(strip(hold(Text.of("慢"), 0x11), hold(Text.of("快"), 0x10), stopButton(),
                hold(Text.of("左滚"), 0x67), tap(Text.of("复位"), 0x68), hold(Text.of("右滚"), 0x69)), stacked(7));
    }

    private View cameraPad(boolean move, OverlayCameraPad.Input input) {
        OverlayCameraPad pad = new OverlayCameraPad(activity, style, move, input);
        pad.setBackground(surface(style.field(), style.radius(), style.line()));
        heldControls.add(pad);
        cancelGestures.add(pad::reset);
        return pad;
    }

    private View stopButton() {
        TextView stop = smallButton(Text.of("停")); stop.setOnClickListener(v -> releaseHeldKeys()); heldControls.add(stop); return stop;
    }
    private View tap(String label, int key) {
        TextView view = smallButton(label); view.setOnClickListener(v -> send(key, NativeCommandBridge.KEY_PULSE));
        heldControls.add(view); return view;
    }
    private View hold(String label, int key) {
        TextView view = smallButton(label); view.setContentDescription(label + Text.of("，按住生效")); heldControls.add(view);
        class HoldTouch implements View.OnTouchListener {
            int pointer = -1;
            void cancel() { pointer = -1; view.setPressed(false); if (view.getParent() != null) view.getParent().requestDisallowInterceptTouchEvent(false); }
            @Override public boolean onTouch(View v, MotionEvent event) {
                switch (event.getActionMasked()) {
                    case MotionEvent.ACTION_DOWN:
                        if (!preview && (!canSend() || !snapshot.cameraActive(1))) return false;
                        pointer = event.getPointerId(0); v.setPressed(true);
                        v.getParent().requestDisallowInterceptTouchEvent(true);
                        send(key, NativeCommandBridge.KEY_PRESS); return true;
                    case MotionEvent.ACTION_POINTER_UP:
                        if (event.getPointerId(event.getActionIndex()) != pointer) return true;
                        // The finger owning this button left, even if another remains.
                    case MotionEvent.ACTION_UP:
                    case MotionEvent.ACTION_CANCEL:
                        if (pointer >= 0) send(key, NativeCommandBridge.KEY_RELEASE);
                        cancel(); return true;
                    default: return true;
                }
            }
        }
        HoldTouch touch = new HoldTouch(); view.setOnTouchListener(touch); cancelGestures.add(touch::cancel); return view;
    }

    private void refreshState() {
        if (!isOpen() && (preview || !OverlaySettingsPage.probePending())) return;
        if (!preview && RuntimeBootstrap.loaded()) {
            try { snapshot = RuntimeSnapshot.parse(NativeCommandBridge.runtimeStatus()); bridgeError = false; }
            catch (RuntimeException | LinkageError error) { snapshot = RuntimeSnapshot.offline(); bridgeError = true; }
        } else snapshot = RuntimeSnapshot.offline();
        if (!preview) OverlaySettingsPage.observeProbe(activity, snapshot);
        if (!isOpen()) return;
        if (probeCapture != null) {
            boolean writing = snapshot.probeWriting();
            String title = writing ? Text.of("正在导出场景报告") : probeLabel();
            if (!title.contentEquals(probeCapture.getText())) probeCapture.setText(title);
            available(probeCapture, !writing);
            String file = snapshot.probeFile();
            probeFile.setVisibility(file.isEmpty() ? View.GONE : View.VISIBLE);
            if (!file.isEmpty()) {
                String caption = Text.of("复制报告路径") + "\n" + file;
                if (!caption.contentEquals(probeFile.getText())) probeFile.setText(caption);
            }
        }
        String hint = preview ? Text.of("预览模式") : !snapshot.connected ? Text.of("等待运行时连接") :
                snapshot.cameraActive(8) ? Text.of("冻结中") : Text.of("已连接");
        if (selectedTab == MODELS && !preview) {
            boolean hot = BemHotSwitchUpdater.running && snapshot.ready("betterendfieldnext.custom_model");
            hint = Text.of(hot ? "热切换：已启用" : "热切换：未启用");
        }
        if (!hint.contentEquals(status.getText())) status.setText(hint);
        if (summary != null) summary.setText(preview ? Text.of("预览模式 · 不发送任何游戏指令")
                : bridgeError ? Text.of("控制桥绑定失败 · 请查看日志") : !RuntimeBootstrap.loaded() ? RuntimeBootstrap.failure() : snapshot.summary());
        updateSwitch(hudSwitch, snapshot.ready("betterendfieldnext.ui"), snapshot.hudHidden());
        updateSwitch(cameraSwitch, snapshot.cameraAvailable(1), snapshot.cameraActive(1));
        updateSwitch(pauseSwitch, snapshot.cameraAvailable(8), snapshot.cameraActive(8));
        if (frozenNotice != null) frozenNotice.setVisibility(pauseSwitch.isChecked() ? View.VISIBLE : View.GONE);
        boolean movable = preview || (snapshot.cameraAvailable(1) && snapshot.cameraActive(1));
        if (movementAllowed && !movable) releaseHeldKeys();
        movementAllowed = movable;
        for (View view : heldControls) available(view, movable);
        if (speedSlider != null && !speedSlider.tracking) {
            cameraSpeed = finiteNumber(snapshot.values.get("camera.speed"), cameraSpeed, ModuleSettings.SPEED_MINIMUM, ModuleSettings.SPEED_MAXIMUM);
            speedSlider.update();
        }
        if (fovSlider != null && !fovSlider.tracking) {
            cameraFov = finiteNumber(snapshot.values.get("camera.fov"), cameraFov, ModuleSettings.FOV_MINIMUM, ModuleSettings.FOV_MAXIMUM);
            fovSlider.update();
        }
        if (player != null) player.refresh(snapshot);
        if (media != null) media.refresh();
        if (settingsPage != null) {
            settingsPage.runtime(snapshot);
            settingsPage.refresh();
        }
    }
    private View cameraAction(String label, int type) {
        TextView view = smallButton(label);
        view.setOnClickListener(v -> {
            if (preview) { toast(Text.of("预览模式")); return; }
            if (!canSend() || !snapshot.cameraAvailable(1)) { toast(Text.of("请先启用自由镜头功能")); return; }
            try {
                if (!NativeCommandBridge.mmdCommand(new JSONObject().put("type", type).toString()))
                    toast(Text.of("镜头指令未接受，请查看运行状态"));
            } catch (JSONException | RuntimeException | LinkageError error) { bridgeError = true; }
        });
        heldControls.add(view); return view;
    }
    private boolean canSend() {
        return !preview && isOpen() && !sessionDismissed && host.hasWindowFocus() && RuntimeBootstrap.loaded();
    }
    private void send(int key, int action) {
        if (preview) return;
        if (action == NativeCommandBridge.KEY_RELEASE) {
            if (!heldKeys.remove(key) || !RuntimeBootstrap.loaded()) return;
        } else if (!canSend()) return;
        try {
            if (!NativeCommandBridge.key(key, action)) {
                if (action == NativeCommandBridge.KEY_RELEASE) releaseHeldKeys();
                toast(Text.of("输入队列已满或键位无效"));
            }
            else if (action == NativeCommandBridge.KEY_PRESS) heldKeys.add(key);
        } catch (RuntimeException | LinkageError error) {
            if (action == NativeCommandBridge.KEY_RELEASE) releaseHeldKeys();
            toast(Text.of("控制桥绑定失败，请查看运行日志"));
        }
    }
    private void releaseHeldKeys() {
        if (settingsPage != null) settingsPage.finishGesture();
        for (View view : heldControls) view.setPressed(false);
        for (Runnable cancel : cancelGestures) cancel.run();
        for (DragTouch gesture : dragGestures) gesture.cancel();
        heldKeys.clear();
        if (player != null) player.cancel();
        if (speedSlider != null) speedSlider.tracking = false;
        if (fovSlider != null) fovSlider.tracking = false;
        if (body != null && body.getParent() != null) body.getParent().requestDisallowInterceptTouchEvent(false);
        if (!preview && RuntimeBootstrap.loaded()) {
            try { NativeCommandBridge.releaseKeys(); }
            catch (RuntimeException | LinkageError error) { android.util.Log.e("BetterEndfieldNext.Overlay", "key release bridge failed", error); }
        }
    }
    private void showDiagnostics() {
        releaseHeldKeys();
        StringBuilder text = new StringBuilder();
        if (preview) text.append(Text.of("预览模式，不读取游戏运行状态。"));
        else if (!snapshot.connected) text.append(RuntimeBootstrap.failure());
        else snapshot.values.forEach((key, value) -> text.append(key).append(": ").append(value).append('\n'));
        text.append(Text.of("\n设置只表示配置意图。修改模块开关后需要重新启动游戏。"));
        new AlertDialog.Builder(activity).setTitle(Text.of("运行状态")).setMessage(text).setPositiveButton(Text.of("关闭"), null).show();
    }
    private void openSettings() {
        releaseHeldKeys();
        if (preview) { remove(); return; }
        try { activity.startActivity(new Intent().setClassName(RuntimeBootstrap.MODULE_PACKAGE,
                RuntimeBootstrap.MODULE_PACKAGE + ".MainActivity").putExtra(MainActivity.EXTRA_PAGE, "enhancement")); }
        catch (RuntimeException error) { toast(Text.of("无法打开增强设置")); }
    }
    void remove() {
        closed = true; pause(); panel.animate().cancel();
        if (host.getParent() instanceof ViewGroup) ((ViewGroup) host.getParent()).removeView(host);
    }
    private void position() {
        if (closed || host.getWidth() == 0) return;
        OverlayGeometry.Layout geometry = geometry();
        OverlayGeometry.Rect previousSafeArea = lastSafeArea;
        // Compare the actual viewport, not the margins changed by docking/undocking.
        lastSafeArea = OverlayGeometry.usableArea(host.getWidth(), host.getHeight(),
                host.getPaddingLeft(), host.getPaddingTop(), host.getPaddingRight(), host.getPaddingBottom());
        if (previousSafeArea != null && !previousSafeArea.equals(lastSafeArea)) {
            // A rotation/inset change invalidates pixel drag origins and held input.
            boolean interruptedDrag = dragGestures.stream().anyMatch(gesture -> gesture.clickable && gesture.pointer >= 0 && gesture.moved);
            releaseHeldKeys();
            if (autoSnap && interruptedDrag) {
                savedX = x = OverlayGeometry.nearestHorizontalEdge(x);
                clearPage();
                panel.animate().cancel(); panel.setAlpha(1); panel.setVisibility(View.GONE);
                setDocked(true);
                geometry = geometry();
            }
        }
        place(handle, geometry.handle()); place(panel, geometry.panel());
        LinearLayout.LayoutParams nav = (LinearLayout.LayoutParams) rail.getLayoutParams();
        int railWidth = Math.min(dp(72), geometry.panel().width() / 5);
        if (nav.width != railWidth) { nav.width = railWidth; rail.setLayoutParams(nav); }
        int pad = Math.min(dp(9), Math.max(0, (geometry.panel().width() - railWidth) / 30));
        page.setPadding(pad / 2, 0, pad, pad);
        if (panel.getVisibility() == View.VISIBLE) panel.bringToFront(); else handle.bringToFront();
    }

    private OverlayGeometry.Layout geometry() {
        OverlayGeometry.Layout layout = OverlayGeometry.layout(host.getWidth(), host.getHeight(), host.getPaddingLeft(), host.getPaddingTop(),
                host.getPaddingRight(), host.getPaddingBottom(), dp(8), dp(docked ? 24 : 48),
                dp(docked ? 40 : 48), dp(large ? 744 : 560), dp(large ? 550 : 390), dp(8), x, y, docked);
        if (Float.isNaN(panelX)) return layout;
        OverlayGeometry.Rect area = layout.safe(), box = layout.panel();
        return new OverlayGeometry.Layout(area, layout.handle(), new OverlayGeometry.Rect(
                area.left() + Math.round(panelX * (area.width() - box.width())),
                area.top() + Math.round(panelY * (area.height() - box.height())), box.width(), box.height()));
    }

    private void place(View view, OverlayGeometry.Rect rect) {
        FrameLayout.LayoutParams params = (FrameLayout.LayoutParams) view.getLayoutParams();
        if (params.width != rect.width() || params.height != rect.height()) {
            params.width = rect.width(); params.height = rect.height(); view.setLayoutParams(params);
        }
        // FrameLayout lays its children out at the padded origin. Translation
        // must be relative to that origin, including before the first layout.
        view.setTranslationX(rect.left() - host.getPaddingLeft());
        view.setTranslationY(rect.top() - host.getPaddingTop());
    }
}
