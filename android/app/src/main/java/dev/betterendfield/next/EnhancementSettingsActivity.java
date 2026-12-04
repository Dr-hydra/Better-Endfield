package dev.betterendfield.next;

import android.os.Bundle;

import androidx.compose.ui.platform.ComposeView;

import java.util.ArrayList;
import java.util.List;
import java.util.Locale;

import dev.betterendfield.next.ui.BemAction;
import dev.betterendfield.next.ui.BemCaption;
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

    private String feature;
    private String title = "";
    private final BemSettingsState state = new BemSettingsState();
    private GameOverlay overlayPreview;

    @Override protected void onCreate(Bundle saved) {
        super.onCreate(saved);
        feature = getIntent().getStringExtra(EXTRA_FEATURE);
        if (!INTERFACE.equals(feature) && !CAMERA.equals(feature)
                && !DASH.equals(feature) && !OVERLAY.equals(feature)
                && !APPEARANCE.equals(feature)) {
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
        // The page reads storage on every return, so a change made elsewhere is
        // never shown stale.
        render();
    }

    @Override protected void onPause() {
        removeOverlayPreview();
        super.onPause();
    }

    @Override protected void onDestroy() {
        removeOverlayPreview();
        super.onDestroy();
    }

    private String title() {
        if (APPEARANCE.equals(feature)) return getString(R.string.appearance_card_title);
        if (INTERFACE.equals(feature)) return getString(R.string.ui_card_title);
        if (CAMERA.equals(feature)) return getString(R.string.camera_card_title);
        if (OVERLAY.equals(feature)) return getString(R.string.overlay_card_title);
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
        else overlay(rows);
        state.submit(rows);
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
        slider(rows, "camera_speed", getString(R.string.camera_speed_label), "",
                ModuleSettings.SPEED_MINIMUM, ModuleSettings.SPEED_MAXIMUM,
                ModuleSettings.parse(ModuleSettings.getCameraSpeed(this), 5), free,
                value -> saveCameraSetting(R.string.camera_speed_label, false, value));
        slider(rows, "camera_fov", getString(R.string.camera_fov_label),
                getString(R.string.degree_suffix),
                ModuleSettings.FOV_MINIMUM, ModuleSettings.FOV_MAXIMUM,
                ModuleSettings.parse(ModuleSettings.getCameraFieldOfView(this), 60), free,
                value -> saveCameraSetting(R.string.camera_fov_label, false, value));
        slider(rows, "camera_global_fov_value", getString(R.string.camera_global_fov_value),
                getString(R.string.degree_suffix), 5, 150,
                ModuleSettings.parse(ModuleSettings.getGlobalFieldOfView(this), 60), globalFov,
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
                checked -> {
                    ModuleSettings.setOverlayEnabled(this, checked);
                    refreshOverlayPreview();
                });
        toggle(rows, "overlay_auto_snap", getString(R.string.overlay_auto_snap),
                ModuleSettings.isOverlayAutoSnap(this),
                checked -> {
                    ModuleSettings.setOverlayAutoSnap(this, checked);
                    refreshOverlayPreview();
                });
        slider(rows, "overlay_transparency", getString(R.string.overlay_transparency), "%",
                0, ModuleSettings.OVERLAY_TRANSPARENCY_MAXIMUM,
                ModuleSettings.getOverlayTransparency(this), true,
                value -> {
                    ModuleSettings.setOverlayTransparency(this, value.floatValue());
                    refreshOverlayPreview();
                });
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
            java.util.function.Consumer<Boolean> changed) {
        toggle(rows, id, name, checked, true, changed);
    }

    private void toggle(List<BemRow> rows, String id, String name, boolean checked,
            boolean available, java.util.function.Consumer<Boolean> changed) {
        rows.add(new BemToggle(id, name, checked, available, value -> {
            changed.accept(value);
            render();
        }));
    }

    private void slider(List<BemRow> rows, String id, String name, String unit,
            float minimum, float maximum, double current, boolean available,
            java.util.function.Consumer<Double> changed) {
        float clamped = (float) Math.max(minimum, Math.min(maximum, current));
        float fraction = (clamped - minimum) / (maximum - minimum);
        String text = clamped >= 10f
                ? String.format(Locale.ROOT, "%.0f%s", clamped, unit)
                : String.format(Locale.ROOT, "%.1f%s", clamped, unit);
        rows.add(new BemSlider(id, name, text, fraction, available, value -> {
            changed.accept(minimum + (maximum - minimum) * (double) value);
            render();
        }));
    }

    private void saveAppearanceSetting(int option, boolean checked) {
        ModuleSettings.setAppearanceSettings(this,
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
    private void saveInterfaceSetting(int option, boolean checked) {
        ModuleSettings.setInterfaceSettings(this,
                option == R.string.ui_hide_uid ? checked : ModuleSettings.isHideUidEnabled(this),
                option == R.string.ui_hide_hud ? checked : ModuleSettings.isHideHudEnabled(this));
    }

    private void saveCameraSetting(int option, boolean checked, double value) {
        if (option == R.string.camera_global_fov_value) {
            ModuleSettings.setGlobalFieldOfView(this, value);
            return;
        }
        ModuleSettings.setCameraSettings(this,
                option == R.string.camera_dither ? checked : ModuleSettings.isDisableDitherEnabled(this),
                option == R.string.camera_free ? checked : ModuleSettings.isFreeCameraEnabled(this),
                option == R.string.camera_pause ? checked : ModuleSettings.isWorldPauseEnabled(this),
                option == R.string.camera_speed_label ? value
                        : ModuleSettings.parse(ModuleSettings.getCameraSpeed(this), 5),
                option == R.string.camera_fov_label ? value
                        : ModuleSettings.parse(ModuleSettings.getCameraFieldOfView(this), 60));
    }

    private void saveDashSetting(int option, boolean checked) {
        ModuleSettings.setSustainedDashSettings(this,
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

    private void refreshOverlayPreview() {
        if (overlayPreview != null) overlayPreview.refreshAppearance();
    }
}
