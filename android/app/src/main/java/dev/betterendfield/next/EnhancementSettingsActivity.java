package dev.betterendfield.next;

import android.app.Activity;
import android.content.res.Configuration;
import android.graphics.Insets;
import android.graphics.Typeface;
import android.os.Build;
import android.os.Bundle;
import android.text.InputType;
import android.view.Gravity;
import android.view.WindowInsets;
import android.widget.PopupMenu;
import android.widget.Button;
import android.widget.EditText;
import android.widget.FrameLayout;
import android.widget.HorizontalScrollView;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;

import java.util.LinkedHashMap;
import java.util.Map;
import java.util.function.BooleanSupplier;
import java.util.function.Consumer;
import java.util.function.DoubleSupplier;

/** Each feature edits only its own settings; the main page is a navigation menu. */
public final class EnhancementSettingsActivity extends ModuleActivity {
    static final String EXTRA_FEATURE = "enhancement_feature";
    static final String INTERFACE = "interface";
    static final String CAMERA = "camera";
    static final String DASH = "dash";
    static final String OVERLAY = "overlay";
    static final String APPEARANCE = "appearance";
    static final String DISPLAY = "display";

    private final Map<Integer, SettingRow> rows = new LinkedHashMap<>();
    private final Map<Integer, BooleanSupplier> rowValues = new LinkedHashMap<>();
    private final Map<Integer, ValueSlider> sliders = new LinkedHashMap<>();
    private final Map<Integer, DoubleSupplier> sliderValues = new LinkedHashMap<>();
    private String feature;
    private ScrollView scroll;
    private boolean syncingDisplayInput;
    private EditText displayResolutionInput;
    private EditText displayResolutionHeightInput;
    private EditText displayFrameRateInput;
    private GameOverlay overlayPreview;
    private int portraitScrollY = -1;
    private int landscapeScrollY = -1;

    @Override protected void onCreate(Bundle state) {
        super.onCreate(state);
        feature = getIntent().getStringExtra(EXTRA_FEATURE);
        if (!INTERFACE.equals(feature) && !CAMERA.equals(feature)
                && !DASH.equals(feature) && !OVERLAY.equals(feature)
                && !APPEARANCE.equals(feature) && !DISPLAY.equals(feature)) {
            finish();
            return;
        }

        scroll = new ScrollView(this);
        scroll.setFillViewport(true);
        scroll.setBackgroundColor(getColor(R.color.app_background));
        LinearLayout page = new LinearLayout(this);
        page.setOrientation(LinearLayout.VERTICAL);
        page.setPadding(dp(16), dp(16), dp(16), dp(24));
        scroll.addView(page, new FrameLayout.LayoutParams(-1, -2, Gravity.CENTER_HORIZONTAL));

        Button back = button(Text.of("‹ 返回"));
        back.setOnClickListener(view -> finish());
        page.addView(back, SectionCard.stacked(this, 0));

        if (APPEARANCE.equals(feature)) {
            buildAppearanceCards(page);
        } else {
            SectionCard card;
            if (INTERFACE.equals(feature)) card = buildInterfaceCard();
            else if (DISPLAY.equals(feature)) card = buildDisplayCard();
            else if (CAMERA.equals(feature)) card = buildCameraCard();
            else if (DASH.equals(feature)) card = buildDashCard();
            else card = buildOverlayCard();
            page.addView(card, SectionCard.stacked(this, 12));
        }
        setContentView(scroll);

        scroll.setOnApplyWindowInsetsListener((view, insets) -> {
            if (Build.VERSION.SDK_INT >= 30) {
                Insets safe = insets.getInsets(WindowInsets.Type.systemBars()
                        | WindowInsets.Type.displayCutout() | WindowInsets.Type.ime());
                view.setPadding(safe.left, safe.top, safe.right, safe.bottom);
            } else {
                view.setPadding(insets.getSystemWindowInsetLeft(), insets.getSystemWindowInsetTop(),
                        insets.getSystemWindowInsetRight(), insets.getSystemWindowInsetBottom());
            }
            return insets;
        });
        if (state != null) {
            portraitScrollY = state.getInt("portrait_scroll_y", -1);
            landscapeScrollY = state.getInt("landscape_scroll_y", -1);
        }
        int orientationY = isLandscape() ? landscapeScrollY : portraitScrollY;
        int restoredY = orientationY >= 0 ? orientationY
                : (state == null ? 0 : state.getInt("scroll_y", 0));
        scroll.addOnLayoutChangeListener((view, left, top, right, bottom,
                oldLeft, oldTop, oldRight, oldBottom) -> {
            int width = Math.max(0, right - left - scroll.getPaddingLeft() - scroll.getPaddingRight());
            FrameLayout.LayoutParams params = (FrameLayout.LayoutParams) page.getLayoutParams();
            int contentWidth = Math.min(width, dp(860));
            if (params.width != contentWidth) {
                params.width = contentWidth;
                page.setLayoutParams(params);
            }
        });
        // Wait until the bounded content has been measured, including after rotation.
        scroll.post(() -> scroll.post(() -> scroll.scrollTo(0, restoredY)));
        scroll.requestApplyInsets();
    }

    @Override protected void onResume() {
        super.onResume();
        refreshControls();
    }

    @Override protected void onPause() {
        removeOverlayPreview();
        super.onPause();
    }

    @Override protected void onDestroy() {
        removeOverlayPreview();
        super.onDestroy();
    }

    @Override protected void onSaveInstanceState(Bundle state) {
        if (scroll != null) {
            int y = scroll.getScrollY();
            if (isLandscape()) landscapeScrollY = y;
            else portraitScrollY = y;
            state.putInt("scroll_y", y);
        }
        state.putInt("portrait_scroll_y", portraitScrollY);
        state.putInt("landscape_scroll_y", landscapeScrollY);
        super.onSaveInstanceState(state);
    }

    private boolean isLandscape() {
        return getResources().getConfiguration().orientation == Configuration.ORIENTATION_LANDSCAPE;
    }

    private SectionCard buildInterfaceCard() {
        SectionCard card = card(getString(R.string.ui_card_title));
        addToggle(card, R.string.ui_hide_uid, () -> ModuleSettings.isHideUidEnabled(this),
                checked -> saveInterfaceSetting(R.string.ui_hide_uid, checked));
        addToggle(card, R.string.ui_hide_hud, () -> ModuleSettings.isHideHudEnabled(this),
                checked -> saveInterfaceSetting(R.string.ui_hide_hud, checked));
        addToggle(card, R.string.ui_pc, () -> ModuleSettings.isPcUiEnabled(this),
                checked -> ModuleSettings.setPcUiEnabled(this, checked));
        return card;
    }

    /** Render resolution, frame-rate ceiling and orientation. The two sizes are
     * exact pixels; the dropdown only fills them, and nothing is clamped. */
    private SectionCard buildDisplayCard() {
        SectionCard card = card(Text.of("显示增强"));

        SettingRow master = new SettingRow(this, Text.of("启用显示增强"), "", null);
        master.initialize(ModuleSettings.isDisplayEnabled(this));
        master.onChanged((button, checked) -> {
            ModuleSettings.setDisplayEnabled(this, checked);
            refreshControls();
        });
        card.add(master);

        addDisplayChoice(card, Text.of("屏幕方向"),
                new String[]{Text.of("不干预"), Text.of("横屏"), Text.of("反向横屏"), Text.of("竖屏")},
                new String[]{ModuleSettings.DISPLAY_OFF, ModuleSettings.DISPLAY_ORIENTATION_LANDSCAPE,
                        ModuleSettings.DISPLAY_ORIENTATION_REVERSE,
                        ModuleSettings.DISPLAY_ORIENTATION_PORTRAIT},
                ModuleSettings.getDisplayOrientation(this),
                value -> ModuleSettings.setDisplayOrientation(this, value));

        addResolutionRow(card);
        addFrameRateRow(card);
        return card;
    }

    /** Label, the current choice in the accent colour, options in a popup. */
    private void addDisplayChoice(SectionCard card, String title, String[] labels, String[] values,
            String current, Consumer<String> save) {
        LinearLayout row = new LinearLayout(this);
        row.setOrientation(LinearLayout.HORIZONTAL);
        row.setGravity(Gravity.CENTER_VERTICAL);
        row.setPadding(dp(4), dp(14), dp(4), dp(14));

        TextView label = new TextView(this);
        label.setText(title);
        label.setTextSize(14);
        label.setTextColor(getColor(R.color.text_primary));
        row.addView(label, new LinearLayout.LayoutParams(0, -2, 1f));

        TextView value = new TextView(this);
        value.setTextSize(14);
        value.setTextColor(getColor(R.color.accent));
        value.setTypeface(Typeface.create("sans-serif-medium", Typeface.NORMAL));
        value.setText(labelFor(labels, values, current));
        row.addView(value);

        TextView chevron = new TextView(this);
        chevron.setText(" \u25be");
        chevron.setTextSize(14);
        chevron.setTextColor(getColor(R.color.text_muted));
        row.addView(chevron);

        row.setOnClickListener(view -> {
            PopupMenu popup = new PopupMenu(this, row);
            for (int index = 0; index < labels.length; index++) {
                popup.getMenu().add(0, index, index, labels[index]);
            }
            popup.setOnMenuItemClickListener(item -> {
                int index = item.getItemId();
                save.accept(values[index]);
                value.setText(labels[index]);
                return true;
            });
            popup.show();
        });
        card.add(row);
    }

    private String labelFor(String[] labels, String[] values, String current) {
        for (int index = 0; index < values.length; index++) {
            if (values[index].equals(current)) return labels[index];
        }
        return labels[0];
    }

    private static final String[] RESOLUTION_PRESETS =
            {"off", "0.75", "0.9", "1.0", "1.25", "1.5", "2.0"};

    /** Exact width and height in pixels, both editable, presets on the arrow. */
    private void addResolutionRow(SectionCard card) {
        LinearLayout row = new LinearLayout(this);
        row.setOrientation(LinearLayout.HORIZONTAL);
        row.setGravity(Gravity.CENTER_VERTICAL);
        row.setPadding(dp(4), dp(8), dp(4), dp(8));

        TextView label = new TextView(this);
        label.setText(Text.of("渲染分辨率"));
        label.setTextSize(14);
        label.setTextColor(getColor(R.color.text_primary));
        row.addView(label, new LinearLayout.LayoutParams(0, -2, 1f));

        int[] pixels = ModuleSettings.displayPixels(this, ModuleSettings.getDisplayResolution(this));
        EditText width = numberInput(pixels[0] > 0 ? String.valueOf(pixels[0]) : "", "宽");
        EditText height = numberInput(pixels[0] > 0 ? String.valueOf(pixels[1]) : "", "高");
        row.addView(width, new LinearLayout.LayoutParams(dp(74), -2));

        TextView times = new TextView(this);
        times.setText(" \u00d7 ");
        times.setTextSize(13);
        times.setTextColor(getColor(R.color.text_muted));
        row.addView(times);

        row.addView(height, new LinearLayout.LayoutParams(dp(74), -2));

        TextView arrow = new TextView(this);
        arrow.setText(" \u25be");
        arrow.setTextSize(14);
        arrow.setTextColor(getColor(R.color.text_muted));
        arrow.setPadding(dp(6), dp(8), dp(2), dp(8));
        row.addView(arrow);

        Runnable commit = () -> {
            String widthText = width.getText().toString().trim();
            String heightText = height.getText().toString().trim();
            if (widthText.isEmpty() && heightText.isEmpty()) {
                ModuleSettings.setDisplayResolution(this, ModuleSettings.DISPLAY_OFF);
                return;
            }
            int parsedWidth = (int) Math.round(ModuleSettings.parse(widthText, 0));
            int parsedHeight = (int) Math.round(ModuleSettings.parse(heightText, 0));
            if (parsedWidth > 0 && parsedHeight > 0) {
                ModuleSettings.setDisplayResolution(this,
                        parsedWidth + "x" + parsedHeight);
            }
        };
        debounce(width, commit);
        debounce(height, commit);

        arrow.setOnClickListener(view -> {
            PopupMenu popup = new PopupMenu(this, arrow);
            for (int index = 0; index < RESOLUTION_PRESETS.length; index++) {
                popup.getMenu().add(0, index, index, RESOLUTION_PRESETS[index]);
            }
            popup.setOnMenuItemClickListener(item -> {
                String preset = RESOLUTION_PRESETS[item.getItemId()];
                if (ModuleSettings.DISPLAY_OFF.equals(preset)) {
                    syncingDisplayInput = true;
                    width.setText("");
                    height.setText("");
                    syncingDisplayInput = false;
                    ModuleSettings.setDisplayResolution(this, ModuleSettings.DISPLAY_OFF);
                    return true;
                }
                int[] size = ModuleSettings.displaySize(this,
                        ModuleSettings.DISPLAY_ORIENTATION_PORTRAIT.equals(
                                ModuleSettings.getDisplayOrientation(this)));
                double scale = ModuleSettings.parse(preset, 1);
                int targetWidth = (int) Math.round(size[0] * scale);
                int targetHeight = (int) Math.round(size[1] * scale);
                syncingDisplayInput = true;
                width.setText(String.valueOf(targetWidth));
                height.setText(String.valueOf(targetHeight));
                syncingDisplayInput = false;
                ModuleSettings.setDisplayResolution(this, targetWidth + "x" + targetHeight);
                return true;
            });
            popup.show();
        });
        label.setOnClickListener(view -> arrow.performClick());

        card.add(row);
        displayResolutionInput = width;
        displayResolutionHeightInput = height;
    }

    private void addFrameRateRow(SectionCard card) {
        LinearLayout row = new LinearLayout(this);
        row.setOrientation(LinearLayout.HORIZONTAL);
        row.setGravity(Gravity.CENTER_VERTICAL);
        row.setPadding(dp(4), dp(8), dp(4), dp(8));

        TextView label = new TextView(this);
        label.setText(Text.of("帧率上限"));
        label.setTextSize(14);
        label.setTextColor(getColor(R.color.text_primary));
        row.addView(label, new LinearLayout.LayoutParams(0, -2, 1f));

        String current = ModuleSettings.getDisplayFrameRate(this);
        EditText input = numberInput(
                ModuleSettings.DISPLAY_OFF.equals(current) ? "" : current, "off");
        row.addView(input, new LinearLayout.LayoutParams(dp(96), -2));

        TextView arrow = new TextView(this);
        arrow.setText(" \u25be");
        arrow.setTextSize(14);
        arrow.setTextColor(getColor(R.color.text_muted));
        arrow.setPadding(dp(6), dp(8), dp(2), dp(8));
        row.addView(arrow);

        Runnable commit = () -> {
            String text = input.getText().toString().trim();
            ModuleSettings.setDisplayFrameRate(this,
                    text.isEmpty() ? ModuleSettings.DISPLAY_OFF : text);
        };
        debounce(input, commit);

        arrow.setOnClickListener(view -> {
            PopupMenu popup = new PopupMenu(this, arrow);
            String[] presets = {"off", "30", "45", "60", "90", "120"};
            for (int index = 0; index < presets.length; index++) {
                popup.getMenu().add(0, index, index, presets[index]);
            }
            popup.setOnMenuItemClickListener(item -> {
                String preset = presets[item.getItemId()];
                String value = ModuleSettings.DISPLAY_OFF.equals(preset) ? "" : preset;
                syncingDisplayInput = true;
                input.setText(value);
                syncingDisplayInput = false;
                ModuleSettings.setDisplayFrameRate(this, preset);
                return true;
            });
            popup.show();
        });
        label.setOnClickListener(view -> arrow.performClick());

        card.add(row);
        displayFrameRateInput = input;
    }

    private EditText numberInput(String value, String hint) {
        EditText input = new EditText(this);
        input.setSingleLine(true);
        input.setTextSize(14);
        input.setHint(hint);
        input.setTextColor(getColor(R.color.accent));
        input.setHintTextColor(getColor(R.color.text_muted));
        input.setGravity(Gravity.END | Gravity.CENTER_VERTICAL);
        input.setBackgroundColor(getColor(R.color.input_background));
        input.setPadding(dp(10), dp(8), dp(10), dp(8));
        input.setInputType(InputType.TYPE_CLASS_NUMBER);
        input.setText(value);
        return input;
    }

    /** Saves only after the typing settles, so one edit is one disk write. */
    private void debounce(EditText input, Runnable commit) {
        final Runnable[] pending = new Runnable[1];
        input.addTextChangedListener(new android.text.TextWatcher() {
            @Override public void beforeTextChanged(CharSequence text, int start, int count, int after) {}
            @Override public void onTextChanged(CharSequence text, int start, int before, int count) {}
            @Override public void afterTextChanged(android.text.Editable text) {
                if (syncingDisplayInput) return;
                if (pending[0] != null) input.removeCallbacks(pending[0]);
                pending[0] = commit;
                input.postDelayed(pending[0], 400);
            }
        });
        input.setOnEditorActionListener((view, action, event) -> {
            if (pending[0] != null) input.removeCallbacks(pending[0]);
            commit.run();
            return false;
        });
    }

    private void syncDisplayInputs() {
        if (displayResolutionInput != null && !displayResolutionInput.hasFocus()) {
            int[] pixels =
                    ModuleSettings.displayPixels(this, ModuleSettings.getDisplayResolution(this));
            String text = pixels[0] > 0 ? String.valueOf(pixels[0]) : "";
            if (!text.equals(displayResolutionInput.getText().toString())) {
                syncingDisplayInput = true;
                displayResolutionInput.setText(text);
                syncingDisplayInput = false;
            }
            if (displayResolutionHeightInput != null
                    && !displayResolutionHeightInput.hasFocus()) {
                String heightText = pixels[0] > 0 ? String.valueOf(pixels[1]) : "";
                if (!heightText.equals(displayResolutionHeightInput.getText().toString())) {
                    syncingDisplayInput = true;
                    displayResolutionHeightInput.setText(heightText);
                    syncingDisplayInput = false;
                }
            }
        }
        if (displayFrameRateInput != null && !displayFrameRateInput.hasFocus()) {
            String value = ModuleSettings.getDisplayFrameRate(this);
            String text = ModuleSettings.DISPLAY_OFF.equals(value) ? "" : value;
            if (!text.equals(displayFrameRateInput.getText().toString())) {
                syncingDisplayInput = true;
                displayFrameRateInput.setText(text);
                syncingDisplayInput = false;
            }
        }
    }

    private SectionCard buildCameraCard() {
        SectionCard card = card(getString(R.string.camera_card_title));
        addCameraToggle(card, R.string.camera_dither, () -> ModuleSettings.isDisableDitherEnabled(this));
        addCameraToggle(card, R.string.camera_free, () -> ModuleSettings.isFreeCameraEnabled(this));
        addToggle(card, R.string.camera_follow_character,
                () -> ModuleSettings.isCameraFollowCharacter(this),
                checked -> ModuleSettings.setCameraFollowCharacter(this, checked));
        addToggle(card, R.string.camera_global_fov,
                () -> ModuleSettings.isGlobalFovEnabled(this),
                checked -> ModuleSettings.setGlobalFovEnabled(this, checked));
        addCameraToggle(card, R.string.camera_pause, () -> ModuleSettings.isWorldPauseEnabled(this));
        addCameraSlider(card, R.string.camera_speed_label, "",
                ModuleSettings.SPEED_MINIMUM, ModuleSettings.SPEED_MAXIMUM,
                () -> ModuleSettings.parse(ModuleSettings.getCameraSpeed(this), 5));
        addCameraSlider(card, R.string.camera_fov_label, getString(R.string.degree_suffix),
                ModuleSettings.FOV_MINIMUM, ModuleSettings.FOV_MAXIMUM,
                () -> ModuleSettings.parse(ModuleSettings.getCameraFieldOfView(this), 60));
        addCameraSlider(card, R.string.camera_global_fov_value, getString(R.string.degree_suffix),
                5, 150, () -> ModuleSettings.parse(ModuleSettings.getGlobalFieldOfView(this), 60));
        return card;
    }

    private SectionCard buildDashCard() {
        SectionCard card = card(Text.of("持续冲刺"));
        addDashToggle(card, R.string.dash_enable, () -> ModuleSettings.isSustainedDashEnabled(this));
        addDashToggle(card, R.string.dash_aglina, () -> ModuleSettings.isDashCharacterEnabled(this, "aglina"));
        addDashToggle(card, R.string.dash_liino, () -> ModuleSettings.isDashCharacterEnabled(this, "liino"));
        addDashToggle(card, R.string.dash_liino_clean, () -> ModuleSettings.isLiinoCleanDashEnabled(this));
        addDashToggle(card, R.string.dash_jsspsi, () -> ModuleSettings.isDashCharacterEnabled(this, "jsspsi"));
        addDashToggle(card, R.string.dash_jsspsi_quality, () -> ModuleSettings.isJsspsiQualityEnabled(this));
        return card;
    }

    /** Mirrors the desktop WeaponAppearancePage: master switch card plus weapon,
     * character and effects section cards, each with its own toggle and style rows. */
    private void buildAppearanceCards(LinearLayout page) {
        setTitle(getString(R.string.appearance_card_title));

        SectionCard masterCard = new SectionCard(this, "", getString(R.string.appearance_card_title), "");
        addToggle(masterCard, R.string.appearance_enable,
                () -> ModuleSettings.isAppearanceEnabled(this),
                checked -> saveAppearanceSetting(R.string.appearance_enable, checked));
        page.addView(masterCard, SectionCard.stacked(this, 12));

        SectionCard weaponCard = new SectionCard(this, "", getString(R.string.appearance_weapon_section_title), "");
        addToggle(weaponCard, R.string.appearance_weapon_toggle,
                () -> ModuleSettings.isAppearanceReplaceWeapon(this),
                checked -> saveAppearanceSetting(R.string.appearance_weapon_toggle, checked));
        weaponCard.addGroupLabel(getString(R.string.appearance_weapon_mode_label));
        addToggle(weaponCard, R.string.appearance_weapon_mode_ink,
                () -> ModuleSettings.APPEARANCE_MODE_INK.equals(
                        ModuleSettings.getAppearanceWeaponMode(this)),
                checked -> saveAppearanceSetting(R.string.appearance_weapon_mode_ink, checked));
        addToggle(weaponCard, R.string.appearance_weapon_mode_default,
                () -> ModuleSettings.APPEARANCE_MODE_DEFAULT.equals(
                        ModuleSettings.getAppearanceWeaponMode(this)),
                checked -> saveAppearanceSetting(R.string.appearance_weapon_mode_default, checked));
        page.addView(weaponCard, SectionCard.stacked(this, 12));

        SectionCard characterCard = new SectionCard(this, "", getString(R.string.appearance_character_section_title), "");
        addToggle(characterCard, R.string.appearance_character_toggle,
                () -> ModuleSettings.isAppearanceReplaceCharacter(this),
                checked -> saveAppearanceSetting(R.string.appearance_character_toggle, checked));
        characterCard.addGroupLabel(getString(R.string.appearance_character_mode_label));
        // The style rows are radio groups: tapping either row selects it.
        addToggle(characterCard, R.string.appearance_character_ink,
                () -> ModuleSettings.APPEARANCE_MODE_INK.equals(
                        ModuleSettings.getAppearanceMode(this)),
                checked -> saveAppearanceSetting(R.string.appearance_character_ink, checked));
        addToggle(characterCard, R.string.appearance_character_unmasked,
                () -> ModuleSettings.APPEARANCE_MODE_UNMASKED.equals(
                        ModuleSettings.getAppearanceMode(this)),
                checked -> saveAppearanceSetting(R.string.appearance_character_unmasked, checked));
        addToggle(characterCard, R.string.appearance_character_default,
                () -> ModuleSettings.APPEARANCE_MODE_DEFAULT.equals(
                        ModuleSettings.getAppearanceMode(this)),
                checked -> saveAppearanceSetting(R.string.appearance_character_default, checked));
        page.addView(characterCard, SectionCard.stacked(this, 12));

        SectionCard effectsCard = new SectionCard(this, "", getString(R.string.appearance_effects_section_title), "");
        addToggle(effectsCard, R.string.appearance_effects_toggle,
                () -> ModuleSettings.isAppearanceReplaceEffects(this),
                checked -> saveAppearanceSetting(R.string.appearance_effects_toggle, checked));
        page.addView(effectsCard, SectionCard.stacked(this, 12));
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

    private SectionCard buildOverlayCard() {
        SectionCard card = card(getString(R.string.overlay_card_title));
        addToggle(card, R.string.overlay_enable, () -> ModuleSettings.isOverlayEnabled(this),
                checked -> ModuleSettings.setOverlayEnabled(this, checked));
        addToggle(card, R.string.overlay_auto_snap, () -> ModuleSettings.isOverlayAutoSnap(this),
                checked -> {
                    ModuleSettings.setOverlayAutoSnap(this, checked);
                    refreshOverlayPreview();
                });
        ValueSlider transparency = new ValueSlider(this, getString(R.string.overlay_transparency),
                "%", 0, ModuleSettings.OVERLAY_TRANSPARENCY_MAXIMUM);
        transparency.setValue(ModuleSettings.getOverlayTransparency(this));
        transparency.onChanged(() -> {
            ModuleSettings.setOverlayTransparency(this, transparency.getValue());
            refreshOverlayPreview();
        });
        sliders.put(R.string.overlay_transparency, transparency);
        sliderValues.put(R.string.overlay_transparency, () -> ModuleSettings.getOverlayTransparency(this));
        card.add(transparency);
        Button preview = button(getString(R.string.overlay_preview));
        preview.setOnClickListener(view -> {
            removeOverlayPreview();
            overlayPreview = new GameOverlay(this, true);
        });
        card.add(preview);
        return card;
    }

    private SectionCard card(String title) {
        setTitle(title);
        return new SectionCard(this, "", title, "");
    }

    private Button button(String title) {
        Button button = new Button(this);
        button.setText(title);
        button.setTextSize(15);
        button.setAllCaps(false);
        button.setMinHeight(0);
        button.setMinimumHeight(dp(52));
        button.setPadding(dp(14), dp(12), dp(14), dp(12));
        button.setTextColor(getColor(R.color.text_primary));
        button.setBackgroundResource(R.drawable.bg_ghost_button);
        return button;
    }

    private void addToggle(SectionCard card, int title, BooleanSupplier current,
            Consumer<Boolean> changed) {
        SettingRow row = new SettingRow(this, getString(title), "", null);
        row.initialize(current.getAsBoolean());
        row.onChanged((button, checked) -> {
            changed.accept(checked);
            refreshControls();
        });
        rows.put(title, row);
        rowValues.put(title, current);
        card.add(row);
    }

    private void addCameraToggle(SectionCard card, int title, BooleanSupplier current) {
        addToggle(card, title, current, checked -> saveCameraSetting(title, checked, 0));
    }

    private void addDashToggle(SectionCard card, int title, BooleanSupplier current) {
        addToggle(card, title, current, checked -> saveDashSetting(title, checked));
    }

    private void addCameraSlider(SectionCard card, int title, String unit, float minimum,
            float maximum, DoubleSupplier current) {
        ValueSlider slider = new ValueSlider(this, getString(title), unit, minimum, maximum);
        slider.setValue((float) current.getAsDouble());
        slider.onChanged(() -> {
            saveCameraSetting(title, false, slider.getValue());
            refreshControls();
        });
        sliders.put(title, slider);
        sliderValues.put(title, current);
        card.add(slider);
    }

    private void refreshControls() {
        for (Map.Entry<Integer, SettingRow> entry : rows.entrySet()) {
            entry.getValue().initialize(rowValues.get(entry.getKey()).getAsBoolean());
        }
        for (Map.Entry<Integer, ValueSlider> entry : sliders.entrySet()) {
            entry.getValue().setValue((float) sliderValues.get(entry.getKey()).getAsDouble());
        }
        if (DISPLAY.equals(feature)) syncDisplayInputs();
        if (CAMERA.equals(feature)) {
            boolean free = ModuleSettings.isFreeCameraEnabled(this);
            sliders.get(R.string.camera_speed_label).setAvailable(free);
            sliders.get(R.string.camera_fov_label).setAvailable(free);
            // Pausing the world remains independent of free camera.
        } else if (DASH.equals(feature)) {
            boolean dash = ModuleSettings.isSustainedDashEnabled(this);
            rows.get(R.string.dash_aglina).setAvailable(dash);
            rows.get(R.string.dash_liino).setAvailable(dash);
            rows.get(R.string.dash_jsspsi).setAvailable(dash);
            rows.get(R.string.dash_liino_clean).setAvailable(
                    dash && ModuleSettings.isDashCharacterEnabled(this, "liino"));
            rows.get(R.string.dash_jsspsi_quality).setAvailable(
                    dash && ModuleSettings.isDashCharacterEnabled(this, "jsspsi"));
        } else if (APPEARANCE.equals(feature)) {
            boolean enabled = ModuleSettings.isAppearanceEnabled(this);
            boolean weapon = enabled && ModuleSettings.isAppearanceReplaceWeapon(this);
            boolean character = enabled && ModuleSettings.isAppearanceReplaceCharacter(this);
            rows.get(R.string.appearance_weapon_toggle).setAvailable(enabled);
            rows.get(R.string.appearance_weapon_mode_ink).setAvailable(weapon);
            rows.get(R.string.appearance_weapon_mode_default).setAvailable(weapon);
            rows.get(R.string.appearance_character_toggle).setAvailable(enabled);
            rows.get(R.string.appearance_character_ink).setAvailable(character);
            rows.get(R.string.appearance_character_unmasked).setAvailable(character);
            rows.get(R.string.appearance_character_default).setAvailable(character);
            rows.get(R.string.appearance_effects_toggle).setAvailable(enabled);
        }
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

    private int dp(int value) {
        return Math.round(value * getResources().getDisplayMetrics().density);
    }
}
