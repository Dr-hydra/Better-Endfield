package dev.betterendfield.next;

import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.widget.Toast;

import androidx.compose.ui.platform.ComposeView;

import java.util.ArrayList;
import java.util.List;
import java.util.Locale;
import java.util.function.DoublePredicate;
import java.util.function.IntPredicate;
import java.util.function.Predicate;

import dev.betterendfield.next.ui.BemAction;
import dev.betterendfield.next.ui.BemCaption;
import dev.betterendfield.next.ui.BemChoice;
import dev.betterendfield.next.ui.BemField;
import dev.betterendfield.next.ui.BemInput;
import dev.betterendfield.next.ui.BemRow;
import dev.betterendfield.next.ui.BemSettings;
import dev.betterendfield.next.ui.BemSettingsState;
import dev.betterendfield.next.ui.BemSlider;
import dev.betterendfield.next.ui.BemToggle;

/** Each feature edits only its own settings; the main page is a navigation menu. */
public final class EnhancementSettingsActivity extends ModuleActivity {
    static final String EXTRA_FEATURE = "enhancement_feature";
    static final String INTERFACE = "interface";
    static final String CAMERA = "camera";
    static final String DASH = "dash";
    static final String OVERLAY = "overlay";
    static final String APPEARANCE = "appearance";
    static final String DISPLAY = "display";

    private static final String[] ORIENTATION_VALUES = {
            ModuleSettings.DISPLAY_OFF,
            ModuleSettings.DISPLAY_ORIENTATION_LANDSCAPE,
            ModuleSettings.DISPLAY_ORIENTATION_REVERSE,
            ModuleSettings.DISPLAY_ORIENTATION_PORTRAIT};
    private static final String[] ORIENTATION_LABELS = {
            Text.of("不干预"), Text.of("横屏"), Text.of("反向横屏"), Text.of("竖屏")};
    private static final String[] RESOLUTION_PRESETS =
            {"off", "0.75", "0.9", "1.0", "1.25", "1.5", "2.0"};
    private static final String[] FRAME_RATE_PRESETS = {"off", "30", "45", "60", "90", "120"};

    private String feature;
    private String title = "";
    private final BemSettingsState state = new BemSettingsState();
    private GameOverlay overlayPreview;

    // The display page owns its three fields, so rebuilding the page after a
    // change never moves the caret or drops what the user is typing.
    private final BemField resolutionWidth = new BemField("");
    private final BemField resolutionHeight = new BemField("");
    private final BemField frameRate = new BemField("");
    private final Handler displayCommit = new Handler(Looper.getMainLooper());
    private Runnable pendingResolution;
    private Runnable pendingFrameRate;
    private String resolutionError = "", frameRateError = "";

    @Override protected void onCreate(Bundle saved) {
        super.onCreate(saved);
        feature = getIntent().getStringExtra(EXTRA_FEATURE);
        if (!INTERFACE.equals(feature) && !CAMERA.equals(feature)
                && !DASH.equals(feature) && !OVERLAY.equals(feature)
                && !APPEARANCE.equals(feature) && !DISPLAY.equals(feature)) {
            finish();
            return;
        }
        title = title();
        setTitle(title);

        ComposeView page = new ComposeView(this);
        BemSettings.bind(page, title, Text.of("‹"), this::finish, this.state, true);
        setContentView(page);
        render();
    }

    @Override protected void onResume() {
        super.onResume();
        // Reload text controls as well when returning from another page.
        if (DISPLAY.equals(feature)) {
            syncResolutionFields();
            syncFrameRateField();
        }
        render();
    }

    @Override protected void onPause() {
        if (pendingResolution != null) {
            displayCommit.removeCallbacks(pendingResolution);
            pendingResolution.run();
        }
        if (pendingFrameRate != null) {
            displayCommit.removeCallbacks(pendingFrameRate);
            pendingFrameRate.run();
        }
        removeOverlayPreview();
        super.onPause();
    }

    @Override protected void onDestroy() {
        removeOverlayPreview();
        displayCommit.removeCallbacksAndMessages(null);
        super.onDestroy();
    }

    private String title() {
        if (APPEARANCE.equals(feature)) return getString(R.string.appearance_card_title);
        if (INTERFACE.equals(feature)) return getString(R.string.ui_card_title);
        if (CAMERA.equals(feature)) return getString(R.string.camera_card_title);
        if (OVERLAY.equals(feature)) return getString(R.string.overlay_card_title);
        if (DISPLAY.equals(feature)) return Text.of("显示增强");
        return Text.of("持续冲刺");
    }

    /**
     * Rebuilds the whole page from storage. Taps write the setting and call this
     * again, so there is never a row showing a value the storage does not hold.
     */
    private void render() {
        List<BemRow> rows = new ArrayList<>();
        if (APPEARANCE.equals(feature)) appearance(rows);
        else if (INTERFACE.equals(feature)) interfaceRows(rows);
        else if (CAMERA.equals(feature)) camera(rows);
        else if (DASH.equals(feature)) dash(rows);
        else if (DISPLAY.equals(feature)) display(rows);
        else overlay(rows);
        state.submit(rows);
    }

    /**
     * Render resolution, frame-rate ceiling and orientation. The two sizes are
     * exact pixels; the preset only fills them in, and nothing is clamped.
     */
    private void display(List<BemRow> rows) {
        boolean enabled = ModuleSettings.isDisplayEnabled(this);
        toggle(rows, "display_enabled", Text.of("启用显示增强"), enabled, true,
                checked -> ModuleSettings.setDisplayEnabled(this, checked));

        rows.add(new BemChoice("display_orientation", Text.of("屏幕方向"),
                labelFor(ORIENTATION_LABELS, ORIENTATION_VALUES,
                        ModuleSettings.getDisplayOrientation(this)),
                () -> pickDisplayOption(Text.of("屏幕方向"), ORIENTATION_LABELS,
                        indexOf(ORIENTATION_VALUES, ModuleSettings.getDisplayOrientation(this)),
                        index -> {
                            boolean saved = ModuleSettings.setDisplayOrientation(this, ORIENTATION_VALUES[index]);
                            if (pendingResolution == null && resolutionError.isEmpty()) syncResolutionFields();
                            return saved;
                        })));

        rows.add(new BemCaption("resolution_caption", Text.of("渲染分辨率")));
        rows.add(new BemChoice("resolution_preset", Text.of("按比例预设"),
                resolutionText(), () -> pickDisplayOption(Text.of("渲染分辨率"),
                        RESOLUTION_PRESETS, presetIndex(RESOLUTION_PRESETS,
                                ModuleSettings.getDisplayResolution(this)),
                        index -> applyResolutionPreset(RESOLUTION_PRESETS[index]))));
        rows.add(new BemInput("resolution_width", Text.of("宽（像素）"), resolutionWidth, "",
                value -> scheduleResolutionCommit()));
        rows.add(new BemInput("resolution_height", Text.of("高（像素）"), resolutionHeight, resolutionError,
                value -> scheduleResolutionCommit()));

        rows.add(new BemCaption("frame_rate_caption", Text.of("帧率上限")));
        rows.add(new BemChoice("frame_rate_preset", Text.of("按数值预设"),
                ModuleSettings.DISPLAY_OFF.equals(ModuleSettings.getDisplayFrameRate(this))
                        ? Text.of("不干预") : ModuleSettings.getDisplayFrameRate(this),
                () -> pickDisplayOption(Text.of("帧率上限"), FRAME_RATE_PRESETS,
                        presetIndex(FRAME_RATE_PRESETS, ModuleSettings.getDisplayFrameRate(this)),
                        index -> {
                            if (pendingFrameRate != null) displayCommit.removeCallbacks(pendingFrameRate);
                            pendingFrameRate = null;
                            boolean saved = ModuleSettings.setDisplayFrameRate(this, FRAME_RATE_PRESETS[index]);
                            syncFrameRateField();
                            return saved;
                        })));
        rows.add(new BemInput("frame_rate", Text.of("上限（留空为不干预）"), frameRate, frameRateError,
                value -> scheduleFrameRateCommit()));
    }

    private String resolutionText() {
        int[] pixels = ModuleSettings.displayPixels(this, ModuleSettings.getDisplayResolution(this));
        return pixels[0] > 0 ? pixels[0] + " × " + pixels[1] : Text.of("不干预");
    }

    private boolean applyResolutionPreset(String preset) {
        if (pendingResolution != null) displayCommit.removeCallbacks(pendingResolution);
        pendingResolution = null;
        boolean saved = ModuleSettings.setDisplayResolution(this, resolutionFor(preset));
        syncResolutionFields();
        return saved;
    }

    private String resolutionFor(String preset) {
        if (ModuleSettings.DISPLAY_OFF.equals(preset)) return preset;
        int[] size = ModuleSettings.displaySize(this,
                ModuleSettings.DISPLAY_ORIENTATION_PORTRAIT.equals(
                        ModuleSettings.getDisplayOrientation(this)));
        double scale = ModuleSettings.parse(preset, 1);
        int width = (int) Math.round(size[0] * scale);
        int height = (int) Math.round(size[1] * scale);
        return width + "x" + height;
    }

    /** Saves only after the typing settles, so one edit is one disk write. */
    private void scheduleResolutionCommit() {
        if (pendingResolution != null) displayCommit.removeCallbacks(pendingResolution);
        pendingResolution = () -> {
            pendingResolution = null;
            String width = resolutionWidth.getText().trim();
            String height = resolutionHeight.getText().trim();
            String resolution = ModuleSettings.DISPLAY_OFF;
            if (!width.isEmpty() || !height.isEmpty()) {
                long parsedWidth = Math.round(ModuleSettings.parse(width, 0));
                long parsedHeight = Math.round(ModuleSettings.parse(height, 0));
                if (parsedWidth <= 0 || parsedHeight <= 0 || parsedWidth > Integer.MAX_VALUE || parsedHeight > Integer.MAX_VALUE) {
                    resolutionError = Text.of("设置值无效");
                    render();
                    return;
                }
                resolution = parsedWidth + "x" + parsedHeight;
            }
            resolutionError = "";
            boolean saved = ModuleSettings.setDisplayResolution(this, resolution);
            if (!saved) syncResolutionFields();
            afterSave(saved);
        };
        displayCommit.postDelayed(pendingResolution, 400);
    }

    private void scheduleFrameRateCommit() {
        if (pendingFrameRate != null) displayCommit.removeCallbacks(pendingFrameRate);
        pendingFrameRate = () -> {
            pendingFrameRate = null;
            String value = frameRate.getText().trim();
            double rate = ModuleSettings.parse(value, -1);
            if (!value.isEmpty() && (rate < 0 || rate > Integer.MAX_VALUE)) {
                frameRateError = Text.of("设置值无效");
                render();
                return;
            }
            frameRateError = "";
            boolean saved = ModuleSettings.setDisplayFrameRate(this,
                    value.isEmpty() ? ModuleSettings.DISPLAY_OFF : value);
            if (!saved) syncFrameRateField();
            afterSave(saved);
        };
        displayCommit.postDelayed(pendingFrameRate, 400);
    }

    private void syncResolutionFields() {
        resolutionError = "";
        int[] pixels = ModuleSettings.displayPixels(this, ModuleSettings.getDisplayResolution(this));
        resolutionWidth.setText(pixels[0] > 0 ? String.valueOf(pixels[0]) : "");
        resolutionHeight.setText(pixels[0] > 0 ? String.valueOf(pixels[1]) : "");
    }

    private void syncFrameRateField() {
        frameRateError = "";
        String rate = ModuleSettings.getDisplayFrameRate(this);
        frameRate.setText(ModuleSettings.DISPLAY_OFF.equals(rate) ? "" : rate);
    }

    private void pickDisplayOption(String title, String[] labels, int selected,
            IntPredicate picked) {
        new android.app.AlertDialog.Builder(this)
                .setTitle(title)
                .setSingleChoiceItems(labels, selected, (dialog, which) -> {
                    dialog.dismiss();
                    afterSave(picked.test(which));
                })
                .setNegativeButton(android.R.string.cancel, null)
                .show();
    }

    private static int indexOf(String[] values, String current) {
        for (int index = 0; index < values.length; index++) {
            if (values[index].equals(current)) return index;
        }
        return 0;
    }

    /**
     * The row to tick in a preset list, or -1 for none. A preset only fills the
     * fields in, so a stored value that is not itself a preset — exact pixels, or
     * a frame rate typed by hand — must not leave the first entry looking chosen.
     */
    private static int presetIndex(String[] presets, String current) {
        for (int index = 0; index < presets.length; index++) {
            if (presets[index].equals(current)) return index;
        }
        return -1;
    }

    private static String labelFor(String[] labels, String[] values, String current) {
        return labels[indexOf(values, current)];
    }

    private void interfaceRows(List<BemRow> rows) {
        toggle(rows, "ui_hide_uid", getString(R.string.ui_hide_uid),
                ModuleSettings.isHideUidEnabled(this),
                checked -> saveInterfaceSetting(R.string.ui_hide_uid, checked));
        toggle(rows, "ui_hide_hud", getString(R.string.ui_hide_hud),
                ModuleSettings.isHideHudEnabled(this),
                checked -> saveInterfaceSetting(R.string.ui_hide_hud, checked));
        toggle(rows, "ui_pc", getString(R.string.ui_pc),
                ModuleSettings.isPcUiEnabled(this),
                checked -> ModuleSettings.setPcUiEnabled(this, checked));
    }

    private void camera(List<BemRow> rows) {
        toggle(rows, "camera_dither", getString(R.string.camera_dither),
                ModuleSettings.isDisableDitherEnabled(this),
                checked -> saveCameraSetting(R.string.camera_dither, checked, 0));
        boolean free = ModuleSettings.isFreeCameraEnabled(this);
        toggle(rows, "camera_free", getString(R.string.camera_free), free,
                checked -> saveCameraSetting(R.string.camera_free, checked, 0));
        toggle(rows, "camera_follow_character", getString(R.string.camera_follow_character),
                ModuleSettings.isCameraFollowCharacter(this),
                checked -> ModuleSettings.setCameraFollowCharacter(this, checked));
        boolean globalFov = ModuleSettings.isGlobalFovEnabled(this);
        toggle(rows, "camera_global_fov", getString(R.string.camera_global_fov), globalFov,
                checked -> ModuleSettings.setGlobalFovEnabled(this, checked));
        toggle(rows, "camera_pause", getString(R.string.camera_pause),
                ModuleSettings.isWorldPauseEnabled(this),
                checked -> saveCameraSetting(R.string.camera_pause, checked, 0));
        // These are preferences. Only their switches start the corresponding camera features.
        slider(rows, "camera_speed", getString(R.string.camera_speed_label), "",
                ModuleSettings.SPEED_MINIMUM, ModuleSettings.SPEED_MAXIMUM,
                ModuleSettings.parse(ModuleSettings.getCameraSpeed(this), 5),
                value -> saveCameraSetting(R.string.camera_speed_label, false, value));
        slider(rows, "camera_fov", getString(R.string.camera_fov_label),
                getString(R.string.degree_suffix),
                ModuleSettings.FOV_MINIMUM, ModuleSettings.FOV_MAXIMUM,
                ModuleSettings.parse(ModuleSettings.getCameraFieldOfView(this), 60),
                value -> saveCameraSetting(R.string.camera_fov_label, false, value));
        slider(rows, "camera_global_fov_value", getString(R.string.camera_global_fov_value),
                getString(R.string.degree_suffix), 5, 150,
                ModuleSettings.parse(ModuleSettings.getGlobalFieldOfView(this), 60),
                value -> ModuleSettings.setGlobalFieldOfView(this, value));
    }

    private void dash(List<BemRow> rows) {
        boolean dash = ModuleSettings.isSustainedDashEnabled(this);
        boolean liino = ModuleSettings.isDashCharacterEnabled(this, "liino");
        boolean jsspsi = ModuleSettings.isDashCharacterEnabled(this, "jsspsi");
        toggle(rows, "dash_enable", getString(R.string.dash_enable), dash,
                checked -> saveDashSetting(R.string.dash_enable, checked));
        toggle(rows, "dash_aglina", getString(R.string.dash_aglina),
                ModuleSettings.isDashCharacterEnabled(this, "aglina"), dash,
                checked -> saveDashSetting(R.string.dash_aglina, checked));
        toggle(rows, "dash_liino", getString(R.string.dash_liino), liino, dash,
                checked -> saveDashSetting(R.string.dash_liino, checked));
        toggle(rows, "dash_liino_clean", getString(R.string.dash_liino_clean),
                ModuleSettings.isLiinoCleanDashEnabled(this), dash && liino,
                checked -> saveDashSetting(R.string.dash_liino_clean, checked));
        toggle(rows, "dash_jsspsi", getString(R.string.dash_jsspsi), jsspsi, dash,
                checked -> saveDashSetting(R.string.dash_jsspsi, checked));
        toggle(rows, "dash_jsspsi_quality", getString(R.string.dash_jsspsi_quality),
                ModuleSettings.isJsspsiQualityEnabled(this), dash && jsspsi,
                checked -> saveDashSetting(R.string.dash_jsspsi_quality, checked));
    }

    private void overlay(List<BemRow> rows) {
        toggle(rows, "overlay_enable", getString(R.string.overlay_enable),
                ModuleSettings.isOverlayEnabled(this),
                checked -> ModuleSettings.setOverlayEnabled(this, checked));
        toggle(rows, "overlay_auto_snap", getString(R.string.overlay_auto_snap),
                ModuleSettings.isOverlayAutoSnap(this),
                checked -> ModuleSettings.setOverlayAutoSnap(this, checked));
        slider(rows, "overlay_transparency", getString(R.string.overlay_transparency), "%",
                0, ModuleSettings.OVERLAY_TRANSPARENCY_MAXIMUM,
                ModuleSettings.getOverlayTransparency(this),
                value -> ModuleSettings.setOverlayTransparency(this, (float) value));
        rows.add(new BemAction("overlay_preview", getString(R.string.overlay_preview), false,
                () -> {
                    removeOverlayPreview();
                    overlayPreview = new GameOverlay(this, true);
                }));
    }

    /** Mirrors the desktop WeaponAppearancePage: master switch, then weapon,
     * character and effects, each with its own toggle and style rows. */
    private void appearance(List<BemRow> rows) {
        boolean enabled = ModuleSettings.isAppearanceEnabled(this);
        boolean weapon = enabled && ModuleSettings.isAppearanceReplaceWeapon(this);
        boolean character = enabled && ModuleSettings.isAppearanceReplaceCharacter(this);

        toggle(rows, "appearance_enable", getString(R.string.appearance_enable), enabled, true,
                checked -> saveAppearanceSetting(R.string.appearance_enable, checked));

        rows.add(new BemCaption("weapon_caption", getString(R.string.appearance_weapon_section_title)));
        toggle(rows, "appearance_weapon_toggle", getString(R.string.appearance_weapon_toggle),
                ModuleSettings.isAppearanceReplaceWeapon(this), enabled,
                checked -> saveAppearanceSetting(R.string.appearance_weapon_toggle, checked));
        toggle(rows, "appearance_weapon_mode_ink", getString(R.string.appearance_weapon_mode_ink),
                ModuleSettings.APPEARANCE_MODE_INK.equals(ModuleSettings.getAppearanceWeaponMode(this)),
                weapon,
                checked -> saveAppearanceSetting(R.string.appearance_weapon_mode_ink, checked));
        toggle(rows, "appearance_weapon_mode_default",
                getString(R.string.appearance_weapon_mode_default),
                ModuleSettings.APPEARANCE_MODE_DEFAULT.equals(
                        ModuleSettings.getAppearanceWeaponMode(this)),
                weapon,
                checked -> saveAppearanceSetting(R.string.appearance_weapon_mode_default, checked));

        rows.add(new BemCaption("character_caption",
                getString(R.string.appearance_character_section_title)));
        toggle(rows, "appearance_character_toggle",
                getString(R.string.appearance_character_toggle),
                ModuleSettings.isAppearanceReplaceCharacter(this), enabled,
                checked -> saveAppearanceSetting(R.string.appearance_character_toggle, checked));
        toggle(rows, "appearance_character_ink", getString(R.string.appearance_character_ink),
                ModuleSettings.APPEARANCE_MODE_INK.equals(ModuleSettings.getAppearanceMode(this)),
                character,
                checked -> saveAppearanceSetting(R.string.appearance_character_ink, checked));
        toggle(rows, "appearance_character_unmasked",
                getString(R.string.appearance_character_unmasked),
                ModuleSettings.APPEARANCE_MODE_UNMASKED.equals(ModuleSettings.getAppearanceMode(this)),
                character,
                checked -> saveAppearanceSetting(R.string.appearance_character_unmasked, checked));
        toggle(rows, "appearance_character_default",
                getString(R.string.appearance_character_default),
                ModuleSettings.APPEARANCE_MODE_DEFAULT.equals(ModuleSettings.getAppearanceMode(this)),
                character,
                checked -> saveAppearanceSetting(R.string.appearance_character_default, checked));

        rows.add(new BemCaption("effects_caption",
                getString(R.string.appearance_effects_section_title)));
        toggle(rows, "appearance_effects_toggle", getString(R.string.appearance_effects_toggle),
                ModuleSettings.isAppearanceReplaceEffects(this), enabled,
                checked -> saveAppearanceSetting(R.string.appearance_effects_toggle, checked));
    }

    private void toggle(List<BemRow> rows, String id, String name, boolean checked,
            Predicate<Boolean> changed) {
        toggle(rows, id, name, checked, true, changed);
    }

    private void toggle(List<BemRow> rows, String id, String name, boolean checked,
            boolean available, Predicate<Boolean> changed) {
        rows.add(new BemToggle(id, name, checked, available, value -> afterSave(changed.test(value))));
    }

    private void slider(List<BemRow> rows, String id, String name, String unit,
            float minimum, float maximum, double current,
            DoublePredicate changed) {
        float clamped = (float) Math.max(minimum, Math.min(maximum, current));
        float fraction = (clamped - minimum) / (maximum - minimum);
        String text = clamped >= 10f
                ? String.format(Locale.ROOT, "%.0f%s", clamped, unit)
                : String.format(Locale.ROOT, "%.1f%s", clamped, unit);
        rows.add(new BemSlider(id, name, text, fraction, true,
                value -> afterSave(changed.test(minimum + (maximum - minimum) * (double) value))));
    }

    private void afterSave(boolean saved) {
        if (!saved) Toast.makeText(this, Text.of("设置保存失败"), Toast.LENGTH_SHORT).show();
        if (overlayPreview != null) overlayPreview.refreshAppearance();
        render();
    }

    private boolean saveAppearanceSetting(int option, boolean checked) {
        return ModuleSettings.setAppearanceSettings(this,
                option == R.string.appearance_enable ? checked
                        : ModuleSettings.isAppearanceEnabled(this),
                option == R.string.appearance_weapon_toggle ? checked
                        : ModuleSettings.isAppearanceReplaceWeapon(this),
                option == R.string.appearance_weapon_mode_ink ? ModuleSettings.APPEARANCE_MODE_INK
                        : option == R.string.appearance_weapon_mode_default ? ModuleSettings.APPEARANCE_MODE_DEFAULT
                        : ModuleSettings.getAppearanceWeaponMode(this),
                option == R.string.appearance_character_toggle ? checked
                        : ModuleSettings.isAppearanceReplaceCharacter(this),
                option == R.string.appearance_character_ink ? ModuleSettings.APPEARANCE_MODE_INK
                        : option == R.string.appearance_character_unmasked ? ModuleSettings.APPEARANCE_MODE_UNMASKED
                        : option == R.string.appearance_character_default ? ModuleSettings.APPEARANCE_MODE_DEFAULT
                        : ModuleSettings.getAppearanceMode(this),
                option == R.string.appearance_effects_toggle ? checked
                        : ModuleSettings.isAppearanceReplaceEffects(this));
    }

    // Read the latest group immediately before saving. Never serialize untouched
    // sliders from their rounded UI values, or copy stale switches back to storage.
    private boolean saveInterfaceSetting(int option, boolean checked) {
        return ModuleSettings.setInterfaceSettings(this,
                option == R.string.ui_hide_uid ? checked : ModuleSettings.isHideUidEnabled(this),
                option == R.string.ui_hide_hud ? checked : ModuleSettings.isHideHudEnabled(this));
    }

    private boolean saveCameraSetting(int option, boolean checked, double value) {
        return ModuleSettings.setCameraSettings(this,
                option == R.string.camera_dither ? checked : ModuleSettings.isDisableDitherEnabled(this),
                option == R.string.camera_free ? checked : ModuleSettings.isFreeCameraEnabled(this),
                option == R.string.camera_pause ? checked : ModuleSettings.isWorldPauseEnabled(this),
                option == R.string.camera_speed_label ? value
                        : ModuleSettings.parse(ModuleSettings.getCameraSpeed(this), 5),
                option == R.string.camera_fov_label ? value
                        : ModuleSettings.parse(ModuleSettings.getCameraFieldOfView(this), 60));
    }

    private boolean saveDashSetting(int option, boolean checked) {
        return ModuleSettings.setSustainedDashSettings(this,
                option == R.string.dash_enable ? checked : ModuleSettings.isSustainedDashEnabled(this),
                option == R.string.dash_liino_clean ? checked : ModuleSettings.isLiinoCleanDashEnabled(this),
                option == R.string.dash_aglina ? checked : ModuleSettings.isDashCharacterEnabled(this, "aglina"),
                option == R.string.dash_liino ? checked : ModuleSettings.isDashCharacterEnabled(this, "liino"),
                option == R.string.dash_jsspsi ? checked : ModuleSettings.isDashCharacterEnabled(this, "jsspsi"),
                option == R.string.dash_jsspsi_quality ? checked : ModuleSettings.isJsspsiQualityEnabled(this));
    }

    private void removeOverlayPreview() {
        if (overlayPreview == null) return;
        overlayPreview.remove();
        overlayPreview = null;
    }
}
