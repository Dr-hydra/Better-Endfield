package dev.betterendfield.next;

import android.app.Activity;
import android.app.AlertDialog;
import android.widget.Toast;
import android.content.Intent;
import android.net.Uri;
import android.graphics.Color;
import android.graphics.Typeface;
import android.graphics.drawable.ColorDrawable;
import android.graphics.drawable.GradientDrawable;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.text.Editable;
import android.text.TextWatcher;
import android.view.View;
import android.view.ViewGroup;
import android.view.Window;
import android.widget.ArrayAdapter;
import android.widget.Button;
import android.widget.EditText;
import android.widget.LinearLayout;
import android.widget.Spinner;
import android.widget.Switch;
import android.widget.TextView;
import android.text.TextUtils;
import android.util.TypedValue;
import android.view.Gravity;

import java.util.ArrayList;
import java.util.Arrays;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Locale;
import java.util.Map;
import java.util.function.BooleanSupplier;

import androidx.activity.OnBackPressedCallback;
import androidx.activity.ComponentDialog;
import androidx.compose.ui.platform.ComposeView;
import dev.betterendfield.next.ui.BemHome;
import dev.betterendfield.next.ui.BemHomeItem;
import dev.betterendfield.next.ui.BemIndex;
import dev.betterendfield.next.ui.BemIndexItem;
import dev.betterendfield.next.ui.BemAction;
import dev.betterendfield.next.ui.BemTabItem;
import dev.betterendfield.next.ui.BemTabs;
import dev.betterendfield.next.ui.BemTabsState;
import dev.betterendfield.next.ui.BemActionItem;
import dev.betterendfield.next.ui.BemActions;
import dev.betterendfield.next.ui.BemCaption;
import dev.betterendfield.next.ui.BemChoice;
import dev.betterendfield.next.ui.BemVoicePack;
import dev.betterendfield.next.ui.BemEntry;
import dev.betterendfield.next.ui.BemToggle;
import dev.betterendfield.next.ui.BemField;
import dev.betterendfield.next.ui.BemGap;
import dev.betterendfield.next.ui.BemInput;
import dev.betterendfield.next.ui.BemNative;
import dev.betterendfield.next.ui.BemSwatches;
import dev.betterendfield.next.ui.BemPanel;
import dev.betterendfield.next.ui.BemRow;
import dev.betterendfield.next.ui.BemSettings;
import dev.betterendfield.next.ui.BemSettingsState;
import dev.betterendfield.next.ui.BemText;

public final class MainActivity extends ModuleActivity {
    static final String EXTRA_PAGE = "settings_page";
    // The home page is an overview; every settings page lives one level below it.
    private static final int HOME_PAGE = 0;
    private static final int ENHANCEMENT_PAGE = 1;
    private static final int MODEL_PAGE = 2;
    private static final int CUSTOM_MODEL_PAGE = 3;
    private static final int VOICE_PAGE = 4;
    private static final int ABOUT_PAGE = 5;
    private static final int VOICE_PACKAGE_PICK = 7413;
    private static final int[] SUB_PAGE_SECTIONS = {
            R.id.model_section, R.id.custom_model_section, R.id.voice_section
    };
    private static final int[] THEME_COLOR_VIEW_IDS = {
            R.id.theme_color_amber,
            R.id.theme_color_cyan,
            R.id.theme_color_green,
            R.id.theme_color_coral,
            R.id.theme_color_magenta,
            R.id.theme_color_white
    };
    private static final String[] THEME_COLORS = {
            "#FFC928", "#35C8E8", "#41C77A", "#F0645A", "#D866B7", "#F2F2F2"
    };
    private static final String[] LANGUAGE_VALUES = {
            "FollowGlobal", "Chinese", "English", "Japanese", "Korean"
    };
    private String[] voiceLanguageLabels;

    private final Map<String, Spinner> ruleSpinners = new LinkedHashMap<>();
    private final BemField homeQuery = new BemField("");
    private List<Enhancement> enhancements;
    private List<FeatureSearch> homeSearch;
    private boolean initializingRules = true;
    private String lastSavedRules = "";
    private BemSettingsState voiceState;
    private VoiceCatalogIndex voiceIndex;
    private String voicePickCharacter;
    private int voicePickLanguage;
    private List<VoiceReplacementPackageService.VoicePack> voicePacks = List.of();
    private boolean voicePacksBusy;
    private String voiceIndexError = "";
    private String voiceStatus = "";

    private ModelPresetIndex modelIndex;
    private BemSettingsState modelState;
    private static final int[] ORIGINAL_GENDERS = {1, 2, 0};
    private int originalGender = TitleScreenPreference.CUSTOM;
    private String modelCharacterId = "";
    private String modelActionId = "";
    private boolean modelEnabled;
    private boolean modelFinalLoop;
    private boolean modelForceLoop;
    private boolean modelCrossfade;
    private boolean logoEnabled;
    private final BemField modelScaleField = new BemField("");
    private final BemField modelLoopStartField = new BemField("");
    private final BemField modelLoopEndField = new BemField("");
    private final BemField modelCrossfadeField = new BemField("");
    private final BemField logoColorField = new BemField("");
    private String modelLoadError;
    private String modelScaleError = "";
    private String modelLoopError = "";
    private String modelColorError = "";
    private boolean initializingModel = true;
    private final Handler saveHandler = new Handler(Looper.getMainLooper());
    private boolean pendingModelSave;
    private final Runnable debouncedModelSave = () -> {
        pendingModelSave = false;
        saveModelSettings();
    };

    private int currentPage;
    private AboutPage aboutPage;
    private final BemTabsState tabsState = new BemTabsState();
    private BemInstallPage bemPage;
    private android.widget.HorizontalScrollView navigationScroll;
    private boolean resumed;
    private ThemeIntro intro;
    private boolean launcherEntry;

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        Intent entry = getIntent();
        launcherEntry = savedInstanceState == null && !entry.hasExtra(EXTRA_PAGE)
                && (entry.getAction() == null || Intent.ACTION_MAIN.equals(entry.getAction()));
        if (launcherEntry) AppTheme.beginLaunch(this);
        super.onCreate(savedInstanceState);
        // Registered explicitly so the behaviour is the same on the legacy and
        // the predictive back paths: a sub page returns to the overview, and the
        // overview lets the activity finish.
        getOnBackPressedDispatcher().addCallback(this, new OnBackPressedCallback(true) {
            @Override public void handleOnBackPressed() {
                if (intro != null && intro.skip()) return;
                if (currentPage == CUSTOM_MODEL_PAGE && bemPage != null && bemPage.onBackPressed()) return;
                if (currentPage != HOME_PAGE) {
                    goTo(HOME_PAGE);
                    return;
                }
                if (!homeQuery.getText().isEmpty()) {
                    homeQuery.setText("");
                    scrollToTop();
                    return;
                }
                setEnabled(false);
                getOnBackPressedDispatcher().onBackPressed();
                setEnabled(true);
            }
        });
        setContentView(R.layout.activity_main);
        String requestedPage = getIntent().getStringExtra(EXTRA_PAGE);
        currentPage = savedInstanceState == null
                ? ("custom_model".equals(requestedPage) ? CUSTOM_MODEL_PAGE
                        : ("enhancement".equals(requestedPage) ? ENHANCEMENT_PAGE
                                : ("model".equals(requestedPage) ? MODEL_PAGE
                                        : ("voice".equals(requestedPage) ? VOICE_PAGE
                                                : ("about".equals(requestedPage) ? ABOUT_PAGE : HOME_PAGE)))))
                : savedInstanceState.getInt("page", HOME_PAGE);
        // Bound restored navigation to the pages exposed by this product.
        if (currentPage < HOME_PAGE || currentPage > ABOUT_PAGE) currentPage = HOME_PAGE;

        View bemContent = findViewById(R.id.bem_content);
        bemContent.setPadding(0, 0, 0, 0);
        bemPage = new BemInstallPage(this, bemContent, savedInstanceState,
                () -> goTo(ENHANCEMENT_PAGE));
        // Localized labels and actions are stable until the activity is recreated.
        // Read each live switch only when the directory is rendered.
        enhancements = buildEnhancements();
        homeSearch = buildHomeSearch();
        setupPageNavigation();
        setupModelPage();
        setupHomePage();
        setupVoicePage();
        setupEnhancementPage();
        setupAboutPage();
        applyResponsiveShell();
        applyPage();
        if (savedInstanceState == null) {
            checkUpdateOnStartup();
        }
    }

    @Override protected void onPostCreate(Bundle state) {
        super.onPostCreate(state);
        if (launcherEntry && AppTheme.introEnabled(this)) {
            intro = new ThemeIntro(this);
            intro.play(AppTheme.skin(this), AppTheme.baIntro(this), false);
        }
    }

    private void checkUpdateOnStartup() {
        android.content.SharedPreferences prefs = FrameworkSettings.open(this);
        if (!prefs.getBoolean(ModuleSettings.AUTO_CHECK_UPDATES, true)) return;
        boolean missingCore=GameResourceStore.resolveCore(this)==null;
        new Thread(() -> {try {
            DistributionUpdater.update(getApplicationContext(),false);
            if(missingCore && GameResourceStore.resolveCore(this)!=null)runOnUiThread(()->{if(!isFinishing() && !isDestroyed())recreate();});
        }catch(Exception ignored){}},"startup-resource-update").start();
        new Thread(() -> {
            try {
                AppUpdateChecker.Result result = AppUpdateChecker.check();
                if (result.isUpdateAvailable && !isFinishing() && !isDestroyed()) {
                    runOnUiThread(() -> {
                        if (isFinishing() || isDestroyed()) return;
                        showUpdateDialog(result);
                    });
                }
            } catch (Exception ignored) {
                // Background check fails silently without interrupting the user.
            }
        }, "startup-update-check").start();
    }

    private void showUpdateDialog(AppUpdateChecker.Result result) {
        ComponentDialog dialog = new ComponentDialog(this);
        BemSettingsState state = new BemSettingsState();
        state.submit(Arrays.asList(
                new BemText("message", Text.of("Better Endfield Next 有可用更新：\n\n当前版本：")
                        + result.currentVersion + Text.of("\n最新版本：") + result.latestVersion),
                new BemActions("actions", Arrays.asList(
                        new BemActionItem(Text.of("打开下载页"), true, () -> {
                            dialog.dismiss();
                            try {
                                startActivity(new Intent(Intent.ACTION_VIEW, Uri.parse(result.releaseUrl)));
                            } catch (Exception ignored) {
                                Toast.makeText(MainActivity.this, Text.of("无法打开链接"), Toast.LENGTH_SHORT).show();
                            }
                        }),
                        new BemActionItem(Text.of("稍后再说"), false, dialog::dismiss)))));
        ComposeView view = new ComposeView(this);
        BemPanel.bind(view, Text.of("发现新版本"), Text.of("关闭"), dialog::dismiss, state);
        dialog.setContentView(view, new ViewGroup.LayoutParams(-1, -2));
        dialog.show();
        Window window = dialog.getWindow();
        if (window != null) {
            window.setBackgroundDrawable(new ColorDrawable(Color.TRANSPARENT));
            int width = getResources().getDisplayMetrics().widthPixels;
            window.setLayout(Math.min(width - dp(32), dp(420)), ViewGroup.LayoutParams.WRAP_CONTENT);
        }
    }

    @Override protected void onResume() {
        super.onResume();
        resumed = true;
        // Settings pages own their own switches, so the overview is rebuilt from
        // storage every time this activity comes back to the front.
        if (currentPage == HOME_PAGE) setupHomePage();
        // The directory shows the on/off state of every entry, and the feature
        // activities below it change that state, so it is rebuilt on return too.
        if (currentPage == ENHANCEMENT_PAGE) setupEnhancementPage();
        updateBemRefresh();
    }

    @Override protected void onPause() {
        resumed = false;
        if (bemPage != null) bemPage.pause();
        flushModelEdits();
        loadModelSettings();
        renderModelPage();
        super.onPause();
    }

    @Override protected void onDestroy() {
        saveHandler.removeCallbacksAndMessages(null);
        if (aboutPage != null) aboutPage.close();
        if (bemPage != null) bemPage.close();
        super.onDestroy();
    }

    private void updateBemRefresh() {
        if (bemPage == null) return;
        if (resumed && currentPage == CUSTOM_MODEL_PAGE) bemPage.resume();
        else bemPage.pause();
    }

    @Override protected void onActivityResult(int request, int result, Intent data) {
        super.onActivityResult(request, result, data);
        if (request == VOICE_PACKAGE_PICK) {
            if (result == RESULT_OK && data != null && data.getData() != null) {
                importVoiceReplacementPackage(data.getData());
            }
            return;
        }
        if(request==7412 && result==RESULT_OK && data!=null && data.getData()!=null) {
            Uri uri=data.getData();
            if(!DistributionUpdater.busy.compareAndSet(false,true)){Toast.makeText(this,Text.of("资源更新正在进行"),Toast.LENGTH_LONG).show();return;}
            DistributionUpdater.cancelled.set(false);
            new Thread(()->{try {
                String installed;
                try(java.io.InputStream source=new java.io.FilterInputStream(getContentResolver().openInputStream(uri)) {
                    @Override public int read(byte[] b,int offset,int length)throws java.io.IOException {DistributionUpdater.checkCancelled();return super.read(b,offset,length);}
                }) {installed=GameResourceStore.install(this,source);}
                runOnUiThread(()->{Toast.makeText(this,Text.of("资源包已导入：")+installed,Toast.LENGTH_LONG).show();recreate();});
            }catch(Exception error){runOnUiThread(()->Toast.makeText(this,Text.of("资源包导入失败：")+error.getMessage(),Toast.LENGTH_LONG).show());}finally{DistributionUpdater.busy.set(false);}},"resource-import").start();
            return;
        }
        if (bemPage != null && !BemWebActivity.handleResult(bemPage, request, result, data))
            bemPage.onActivityResult(request, result, data);
    }

    private void flushModelEdits() {
        saveHandler.removeCallbacks(debouncedModelSave);
        if (pendingModelSave) debouncedModelSave.run();
    }



    @Override protected void onSaveInstanceState(Bundle state) {
        state.putInt("page", currentPage);
        if (bemPage != null) bemPage.saveState(state);
        super.onSaveInstanceState(state);
    }

    private void setupPageNavigation() {
        // The shell navigation is drawn by the shared components, so the legacy
        // buttons in the layout are no longer wired or shown.
        tabsState.submit(Arrays.asList(
                new BemTabItem(getString(R.string.home_page), () -> goTo(HOME_PAGE)),
                new BemTabItem(getString(R.string.enhancement_page), () -> goTo(ENHANCEMENT_PAGE)),
                new BemTabItem(getString(R.string.about_page), () -> goTo(ABOUT_PAGE)),
                new BemTabItem(getString(R.string.sponsor), () -> SponsorDialog.show(this))));
    }

    private void goTo(int page) {
        if (currentPage == page) {
            if (page == HOME_PAGE) setupHomePage();
            if (page == ENHANCEMENT_PAGE) setupEnhancementPage();
            scrollToTop();
            return;
        }
        flushModelEdits();
        if (currentPage == MODEL_PAGE && page != MODEL_PAGE) {
            loadModelSettings();
            renderModelPage();
        }
        currentPage = page;
        applyPage();
        // In-app pages edit the same settings storage the overview reads, so the
        // list is rebuilt on entry rather than showing the state from before.
        if (page == HOME_PAGE) setupHomePage();
        if (page == ENHANCEMENT_PAGE) setupEnhancementPage();
        updateBemRefresh();
        scrollSelectedNavigation();
        scrollToTop();
    }

    private View[] pageSections() {
        return new View[]{
                findViewById(R.id.home_section),
                findViewById(R.id.enhancement_section),
                findViewById(R.id.model_section),
                findViewById(R.id.custom_model_section),
                findViewById(R.id.voice_section),
                findViewById(R.id.about_section)
        };
    }

    private void applyPage() {
        View[] sections = pageSections();
        for (int index = 0; index < sections.length; ++index) {
            sections[index].setVisibility(index == currentPage ? View.VISIBLE : View.GONE);
        }
        // Pages below the improvement menu keep the menu tab highlighted, so the
        // user can always tell which branch of the app they are in.
        tabsState.select(currentPage == HOME_PAGE ? 0 : (currentPage == ABOUT_PAGE ? 2 : 1));
    }

    private void scrollToTop() {
        android.widget.ScrollView scroll = findViewById(R.id.responsive_scroll);
        if (scroll != null) scroll.post(() -> scroll.smoothScrollTo(0, 0));
    }

    /** A single line on the home overview: what is on, and where it leads. */
    private record HomeItem(String group, String name, String summary, Runnable open) {}

    // Overview grouping. Display only: the features, their order inside a group
    // and their destinations are unchanged.
    private static final String GROUP_MODEL = "model";
    private static final String GROUP_ENHANCE = "enhance";
    private static final String GROUP_MEDIA = "media";

    // Directory grouping on the enhancement page. Display only: the features,
    // their order inside a group and their destinations are unchanged.
    private static final String GROUP_INDEX_MODELS = "models";
    private static final String GROUP_INDEX_GAMEPLAY = "gameplay";
    private static final String GROUP_INDEX_CONTENT = "content";

    /**
     * The home page answers one question: what is currently switched on. Features
     * that are off do not appear at all; their entries live in the improvement
     * menu, so the overview stays short instead of growing a second menu of its
     * own. Only the third-party model list has no on/off state to report and
     * keeps a direct entry here.
     */
    private void setupHomePage() {
        LinearLayout page = findViewById(R.id.home_section);
        if (page == null) return;
        page.removeAllViews();

        List<HomeItem> enabled = new ArrayList<>();
        collectEnabledFeatures(enabled);

        List<BemHomeItem> items = new ArrayList<>();
        for (HomeItem item : enabled) items.add(homeItem(item));
        BemHomeItem entry = homeItem(new HomeItem("", getString(R.string.custom_model_page),
                getString(R.string.home_custom_model), this::openCustomModelPage));

        Map<String, String> groupLabels = new LinkedHashMap<>();
        groupLabels.put(GROUP_MODEL, getString(R.string.home_group_model));
        groupLabels.put(GROUP_ENHANCE, getString(R.string.home_group_enhance));
        groupLabels.put(GROUP_MEDIA, getString(R.string.home_group_media));

        // The overview is drawn in Compose; this activity still owns the data,
        // the strings and the navigation.
        ComposeView overview = new ComposeView(this);
        BemHome.bind(overview, getString(R.string.home_title), enabled.size(),
                getResources().getQuantityString(R.plurals.home_count_unit, enabled.size()), getString(R.string.home_none),
                groupLabels, items, entry, homeSearch, homeQuery);
        page.addView(overview, new LinearLayout.LayoutParams(-1, -2));
    }

    /** A Compose row still flushes pending model edits before it navigates. */
    private BemHomeItem homeItem(HomeItem item) {
        return new BemHomeItem(item.group(), item.name(),
                item.summary() == null ? "" : item.summary(),
                () -> {
                    flushModelEdits();
                    item.open().run();
                });
    }

    private void collectEnabledFeatures(List<HomeItem> enabled) {
        if (ModuleSettings.isModelEnabled(this)) {
            enabled.add(new HomeItem(GROUP_MODEL, getString(R.string.model_title), modelSummary(),
                    this::openModelPage));
        }
        if (ModuleSettings.isLogoEnabled(this)) {
            enabled.add(new HomeItem(GROUP_MODEL, getString(R.string.home_feature_logo),
                    getString(R.string.home_logo_summary, ModuleSettings.getLogoColor(this)),
                    this::openModelPage));
        }
        if (ModuleSettings.isAppearanceEnabled(this)) {
            List<String> parts = new ArrayList<>();
            if (ModuleSettings.isAppearanceReplaceWeapon(this)
                    && ModuleSettings.APPEARANCE_MODE_INK.equals(
                            ModuleSettings.getAppearanceWeaponMode(this))) {
                parts.add(Text.of("水墨武器"));
            }
            if (ModuleSettings.isAppearanceReplaceCharacter(this)) {
                String mode = ModuleSettings.getAppearanceMode(this);
                if (ModuleSettings.APPEARANCE_MODE_INK.equals(mode)) parts.add(Text.of("水墨服装"));
                else if (ModuleSettings.APPEARANCE_MODE_UNMASKED.equals(mode)) parts.add(Text.of("摘面具形态"));
            }
            if (ModuleSettings.isAppearanceReplaceEffects(this)) parts.add(Text.of("水墨剑光"));
            enabled.add(new HomeItem(GROUP_ENHANCE, getString(R.string.home_feature_appearance),
                    parts.isEmpty() ? getString(R.string.home_appearance_off)
                            : String.join(" · ", parts),
                    () -> openEnhancementFeature(EnhancementSettingsActivity.APPEARANCE)));
        }
        String voice = voiceSummary();
        if (!voice.isEmpty()) {
            enabled.add(new HomeItem(GROUP_MEDIA, getString(R.string.voice_page), voice, this::openVoicePage));
        }
        String interfaceState = interfaceState();
        if (interfaceState != null) {
            enabled.add(new HomeItem(GROUP_ENHANCE, getString(R.string.ui_card_title), interfaceState,
                    () -> openEnhancementFeature(EnhancementSettingsActivity.INTERFACE)));
        }
        String cameraState = cameraState();
        if (cameraState != null) {
            enabled.add(new HomeItem(GROUP_ENHANCE, getString(R.string.camera_card_title), cameraState,
                    () -> openEnhancementFeature(EnhancementSettingsActivity.CAMERA)));
        }
        if (ModuleSettings.isSustainedDashEnabled(this)) {
            enabled.add(new HomeItem(GROUP_ENHANCE, getString(R.string.home_feature_dash), dashState(),
                    () -> openEnhancementFeature(EnhancementSettingsActivity.DASH)));
        }
        if (ModuleSettings.isOverlayEnabled(this)) {
            enabled.add(new HomeItem(GROUP_ENHANCE, getString(R.string.overlay_card_title),
                    getString(R.string.home_overlay_summary,
                            Math.round(ModuleSettings.getOverlayTransparency(this))),
                    () -> openEnhancementFeature(EnhancementSettingsActivity.OVERLAY)));
        }
        if (ModuleSettings.isMmdEnabled(this)) {
            enabled.add(new HomeItem(GROUP_MEDIA, getString(R.string.mmd_title),
                    getString(R.string.home_mmd_summary, mmdWorkName()), this::openMmdLibrary));
        }
    }

    private String originalTitleName(int gender) {
        return switch (gender) {
            case 1 -> getString(R.string.model_original_male);
            case 2 -> getString(R.string.model_original_female);
            case 0 -> getString(R.string.model_original_unset);
            default -> "";
        };
    }

    private String modelSummary() {
        String original = originalTitleName(ModuleSettings.getOriginalTitleGender(this));
        if (!original.isEmpty()) return original;
        if (modelIndex == null) return "";
        ModelPresetIndex.Character character = modelIndex.findCharacter(ModuleSettings.getModelCharacter(this));
        if (character == null) return "";
        ModelPresetIndex.Action action = character.findAction(ModuleSettings.getModelAction(this));
        if (action == null) return character.displayName();
        return getString(R.string.home_model_summary, character.displayName(), action.name().title());
    }

    private String interfaceState() {
        List<String> active = new ArrayList<>();
        if (ModuleSettings.isHideUidEnabled(this)) active.add(getString(R.string.ui_hide_uid));
        if (ModuleSettings.isHideHudEnabled(this)) active.add(getString(R.string.ui_hide_hud));
        if (ModuleSettings.isPcUiEnabled(this)) active.add(getString(R.string.ui_pc));
        return active.isEmpty() ? null : String.join(Text.of("、"), active);
    }

    private String cameraState() {
        List<String> active = new ArrayList<>();
        if (ModuleSettings.isDisableDitherEnabled(this)) active.add(getString(R.string.camera_dither));
        if (ModuleSettings.isFreeCameraEnabled(this)) active.add(getString(R.string.camera_free));
        if (ModuleSettings.isCameraFollowCharacter(this)) {
            active.add(getString(R.string.camera_follow_character));
        }
        if (ModuleSettings.isGlobalFovEnabled(this)) {
            active.add(getString(R.string.camera_global_fov_value) + " "
                    + ModuleSettings.getGlobalFieldOfView(this)
                    + getString(R.string.degree_suffix));
        }
        if (ModuleSettings.isWorldPauseEnabled(this)) active.add(getString(R.string.camera_pause));
        return active.isEmpty() ? null : String.join(Text.of("、"), active);
    }

    private String dashState() {
        List<String> active = new ArrayList<>();
        if (ModuleSettings.isDashCharacterEnabled(this, "aglina")) {
            active.add(getString(R.string.dash_aglina));
        }
        if (ModuleSettings.isDashCharacterEnabled(this, "liino")) {
            active.add(getString(R.string.dash_liino));
        }
        if (ModuleSettings.isLiinoCleanDashEnabled(this)) {
            active.add(getString(R.string.dash_liino_clean));
        }
        if (ModuleSettings.isDashCharacterEnabled(this, "jsspsi")) {
            active.add(getString(R.string.dash_jsspsi));
            if (ModuleSettings.isJsspsiQualityEnabled(this)) {
                active.add(getString(R.string.dash_jsspsi_quality));
            }
        }
        return active.isEmpty() ? "" : String.join(Text.of("、"), active);
    }

    private String mmdWorkName() {
        String work = ModuleSettings.getMmdWork(this);
        if (work == null || work.isEmpty()) return getString(R.string.home_mmd_none);
        // The configured value is the work folder; the library index owns the
        // human-readable name shown next to it.
        try {
            org.json.JSONArray entries = MmdInstaller.index(this);
            for (int index = 0; index < entries.length(); ++index) {
                org.json.JSONObject entry = entries.getJSONObject(index);
                if (!work.equals(entry.optString("folder"))) continue;
                String name = entry.optString("name");
                if (!name.isEmpty()) return name;
            }
        } catch (Exception ignored) {
            // An unreadable index falls back to the folder id below.
        }
        int separator = Math.max(work.lastIndexOf('/'), work.lastIndexOf('\\'));
        return separator >= 0 ? work.substring(separator + 1) : work;
    }

    private void openModelPage() { goTo(MODEL_PAGE); }

    private void openCustomModelPage() { goTo(CUSTOM_MODEL_PAGE); }

    private void openVoicePage() { goTo(VOICE_PAGE); }

    private void openEnhancementFeature(String feature) {
        flushModelEdits();
        startActivity(new Intent(this, EnhancementSettingsActivity.class)
                .putExtra(EnhancementSettingsActivity.EXTRA_FEATURE, feature));
    }

    private void openMmdLibrary() {
        flushModelEdits();
        startActivity(new Intent(this, MmdLibraryActivity.class));
    }

    private void openMediaScreen() {
        startActivity(new Intent(this, MediaScreenActivity.class));
    }

    private void openWorkshop() {
        flushModelEdits();
        startActivity(new Intent(this, WorkshopActivity.class));
    }

    private void setupModelPage() {
        LinearLayout page = findViewById(R.id.model_section);
        if (page == null) return;
        page.removeAllViews();
        modelState = new BemSettingsState();
        ComposeView view = new ComposeView(this);
        BemSettings.bind(view, getString(R.string.model_title), Text.of("\u2039"),
                () -> goTo(ENHANCEMENT_PAGE), modelState, false);
        page.addView(view, new LinearLayout.LayoutParams(-1, -2));

        try {
            modelIndex = ModelPresetIndex.load(this);
        } catch (Exception error) {
            modelIndex = null;
            modelLoadError = getString(R.string.model_table_failed, error.getMessage());
        }
        loadModelSettings();
        initializingModel = false;
        renderModelPage();
    }

    private void loadModelSettings() {
        initializingModel = true;
        originalGender = ModuleSettings.getOriginalTitleGender(this);
        modelCharacterId = ModuleSettings.getModelCharacter(this);
        modelActionId = ModuleSettings.getModelAction(this);
        modelEnabled = ModuleSettings.isModelEnabled(this);
        modelFinalLoop = ModuleSettings.isModelFinalLoop(this);
        modelForceLoop = ModuleSettings.isModelForceLoop(this);
        modelCrossfade = ModuleSettings.isModelCrossfade(this);
        if (modelCrossfade) modelFinalLoop = true;
        logoEnabled = ModuleSettings.isLogoEnabled(this);
        modelScaleField.setText(ModuleSettings.getModelScale(this));
        modelLoopStartField.setText(ModuleSettings.getModelLoopStart(this));
        modelLoopEndField.setText(ModuleSettings.getModelLoopEnd(this));
        modelCrossfadeField.setText(ModuleSettings.getModelCrossfadeDuration(this));
        logoColorField.setText(ModuleSettings.getLogoColor(this));
        modelScaleError = "";
        modelLoopError = "";
        modelColorError = "";
        if (modelIndex != null) {
            modelCharacterId = modelIndex.characters()
                    .get(findCharacterPosition(modelCharacterId)).id();
            ModelPresetIndex.Character character = selectedCharacter();
            ModelPresetIndex.Action action = character.findAction(modelActionId);
            modelActionId = action == null ? character.defaultActionId() : action.id();
        }
        initializingModel = false;
    }

    private void renderModelPage() {
        if (modelState == null) return;
        List<BemRow> rows = new ArrayList<>();
        boolean original = originalGender != TitleScreenPreference.CUSTOM;
        boolean ready = modelIndex != null || original;
        if (!ready) rows.add(new BemText("model_error",
                modelLoadError == null ? getString(R.string.model_table_failed, "") : modelLoadError));

        rows.add(new BemToggle("model_enabled", getString(R.string.model_enable), modelEnabled, ready,
                checked -> {
                    modelEnabled = checked;
                    saveModelSettings();
                }));
        ModelPresetIndex.Character character = selectedCharacter();
        rows.add(new BemChoice("model_character", getString(R.string.model_character),
                original ? originalTitleName(originalGender) : character == null ? "" : character.displayName(),
                this::pickModelCharacter, true));
        if (!original && modelIndex != null) addModelMotionRows(rows);

        rows.add(new BemCaption("theme_caption", getString(R.string.model_theme_section)));
        rows.add(new BemToggle("logo_enabled", getString(R.string.logo_enable), logoEnabled, ready,
                checked -> {
                    logoEnabled = checked;
                    saveModelSettings();
                }));
        rows.add(new BemSwatches("logo_palette", getString(R.string.logo_palette_label),
                java.util.Arrays.asList(THEME_COLORS), logoColorField.getText(), color -> {
                    logoColorField.setText(color);
                    saveModelSettings();
                }));
        rows.add(new BemInput("logo_color", getString(R.string.logo_color_label), logoColorField,
                modelColorError, value -> scheduleModelSave()));
        ColorWheelView wheel = new ColorWheelView(this);
        if (logoColorField.getText().matches("#[0-9A-Fa-f]{6}")) {
            wheel.setColor(Color.parseColor(logoColorField.getText()));
        }
        wheel.setOnColorChangedListener((rgb, committed) -> {
            logoColorField.setText(String.format(Locale.ROOT, "#%06X", rgb));
            if (committed) saveModelSettings();
        });
        rows.add(new BemNative("logo_wheel", wheel));

        modelState.submit(rows);
    }

    private void addModelMotionRows(List<BemRow> rows) {
        ModelPresetIndex.Action action = selectedAction();
        rows.add(new BemChoice("model_action", getString(R.string.model_action),
                action == null ? "" : action.name().title(), this::pickModelAction, true));
        rows.add(new BemToggle("model_final_loop", getString(R.string.model_final_loop),
                modelFinalLoop, true, checked -> {
                    modelFinalLoop = checked;
                    if (!checked && modelCrossfade) modelCrossfade = false;
                    saveModelSettings();
                }));
        rows.add(new BemToggle("model_force_loop", getString(R.string.model_force_loop),
                modelForceLoop, true, checked -> {
                    modelForceLoop = checked;
                    saveModelSettings();
                }));
        rows.add(new BemToggle("model_crossfade", getString(R.string.model_crossfade),
                modelCrossfade, true, checked -> {
                    modelCrossfade = checked;
                    if (checked) modelFinalLoop = true;
                    saveModelSettings();
                }));

        rows.add(new BemCaption("loop_caption", Text.of("\u5faa\u73af\u4e0e\u7f29\u653e")));
        rows.add(new BemInput("model_loop_start", getString(R.string.model_loop_start),
                modelLoopStartField, modelLoopError, value -> scheduleModelSave()));
        rows.add(new BemInput("model_loop_end", getString(R.string.model_loop_end),
                modelLoopEndField, modelLoopError, value -> scheduleModelSave()));
        rows.add(new BemInput("model_crossfade_duration",
                getString(R.string.model_crossfade_duration), modelCrossfadeField, modelLoopError,
                value -> scheduleModelSave()));
        rows.add(new BemInput("model_scale", getString(R.string.model_scale), modelScaleField,
                modelScaleError, value -> scheduleModelSave()));
    }

    private void scheduleModelSave() {
        if (initializingModel) return;
        pendingModelSave = true;
        saveHandler.removeCallbacks(debouncedModelSave);
        saveHandler.postDelayed(debouncedModelSave, 450);
    }

    private void pickModelCharacter() {
        List<ModelPresetIndex.Character> characters = modelIndex == null ? List.of() : modelIndex.characters();
        int offset = ORIGINAL_GENDERS.length;
        List<ModelActionNames.Label> names = new ArrayList<>(offset + characters.size());
        int selected = -1;
        for (int gender : ORIGINAL_GENDERS) {
            if (originalGender == gender) selected = names.size();
            names.add(new ModelActionNames.Label(originalTitleName(gender)));
        }
        for (ModelPresetIndex.Character character : characters) {
            if (originalGender == TitleScreenPreference.CUSTOM
                    && character.id().equalsIgnoreCase(modelCharacterId)) selected = names.size();
            names.add(new ModelActionNames.Label(character.displayName()));
        }
        ModelPicker.show(this, R.string.model_character, names, selected, false, which -> {
            if (which < offset) {
                originalGender = ORIGINAL_GENDERS[which];
            } else {
                originalGender = TitleScreenPreference.CUSTOM;
                ModelPresetIndex.Character character = characters.get(which - offset);
                if (!character.id().equalsIgnoreCase(modelCharacterId)) {
                    modelCharacterId = character.id();
                    modelActionId = character.defaultActionId();
                }
            }
            saveModelSettings();
        });
    }

    private void pickModelAction() {
        ModelPresetIndex.Character character = selectedCharacter();
        if (character == null) return;
        List<ModelPresetIndex.Action> actions = character.actions();
        List<ModelActionNames.Label> names = new ArrayList<>(actions.size());
        int selected = -1;
        for (ModelPresetIndex.Action action : actions) {
            if (action.id().equalsIgnoreCase(modelActionId)) selected = names.size();
            names.add(action.name());
        }
        ModelPicker.show(this, R.string.model_action, names, selected, true, which -> {
            modelActionId = actions.get(which).id();
            saveModelSettings();
        });
    }

    private int findCharacterPosition(String id) {
        List<ModelPresetIndex.Character> characters = modelIndex.characters();
        for (int index = 0; index < characters.size(); ++index) {
            if (characters.get(index).id().equalsIgnoreCase(id)) return index;
        }
        for (int index = 0; index < characters.size(); ++index) {
            if ("chr_0013_aglina".equalsIgnoreCase(characters.get(index).id())) return index;
        }
        return 0;
    }

    private ModelPresetIndex.Character selectedCharacter() {
        return modelIndex == null ? null : modelIndex.findCharacter(modelCharacterId);
    }

    private ModelPresetIndex.Action selectedAction() {
        ModelPresetIndex.Character character = selectedCharacter();
        if (character == null || character.actions().isEmpty()) return null;
        ModelPresetIndex.Action action = character.findAction(modelActionId);
        return action == null ? character.actions().get(0) : action;
    }

    private void saveModelSettings() {
        if (initializingModel) return;
        saveHandler.removeCallbacks(debouncedModelSave);
        pendingModelSave = false;
        ModelPresetIndex.Character character = selectedCharacter();
        ModelPresetIndex.Action action = selectedAction();
        boolean custom = modelEnabled && originalGender == TitleScreenPreference.CUSTOM;
        if (custom && (character == null || action == null)) return;

        double scale;
        try {
            scale = Double.parseDouble(modelScaleField.getText().trim());
            if (!Double.isFinite(scale) || scale < 0.05 || scale > 20.0) {
                throw new NumberFormatException(Text.of("\u8303\u56f4 0.05\u201320"));
            }
            modelScaleError = "";
        } catch (NumberFormatException error) {
            modelScaleError = Text.of("\u6a21\u578b\u7f29\u653e\u5e94\u4e3a 0.05\u201320\uff1b\u4fdd\u7559\u4e0a\u6b21\u6709\u6548\u503c");
            scale = ModuleSettings.parse(ModuleSettings.getModelScale(this), 1);
        }

        double loopStart;
        double loopEnd;
        double crossfadeDuration;
        try {
            loopStart = Double.parseDouble(modelLoopStartField.getText().trim());
            loopEnd = Double.parseDouble(modelLoopEndField.getText().trim());
            crossfadeDuration = Double.parseDouble(modelCrossfadeField.getText().trim());
            if (!Double.isFinite(loopStart) || loopStart < 0.0 || loopStart > 30.0 ||
                    !Double.isFinite(loopEnd) || loopEnd < 0.05 || loopEnd > 60.0 ||
                    loopEnd < loopStart + 0.05 ||
                    !Double.isFinite(crossfadeDuration) ||
                    crossfadeDuration < 0.01 || crossfadeDuration > 10.0 ||
                    crossfadeDuration > (loopEnd - loopStart) * 0.5) {
                throw new NumberFormatException();
            }
            modelLoopError = "";
        } catch (NumberFormatException error) {
            modelLoopError = Text.of("\u5faa\u73af\u533a\u95f4\u6216\u6df7\u5408\u65f6\u957f\u65e0\u6548\uff1b\u4fdd\u7559\u4e0a\u6b21\u6709\u6548\u503c");
            loopStart = ModuleSettings.parse(ModuleSettings.getModelLoopStart(this), 0.968);
            loopEnd = ModuleSettings.parse(ModuleSettings.getModelLoopEnd(this), 2.3760002);
            crossfadeDuration = ModuleSettings.parse(
                    ModuleSettings.getModelCrossfadeDuration(this), 0.2);
        }

        String color = logoColorField.getText().trim().toUpperCase(Locale.ROOT);
        if (!color.matches("#[0-9A-F]{6}")) {
            modelColorError = Text.of("\u4e3b\u9898\u8272\u5e94\u4e3a #RRGGBB\uff1b\u4fdd\u7559\u4e0a\u6b21\u6709\u6548\u503c");
            color = ModuleSettings.getLogoColor(this);
        } else {
            modelColorError = "";
        }

        String configuration = custom || logoEnabled
                ? buildModelConfiguration(custom, character, action, scale, color,
                        loopStart, loopEnd, crossfadeDuration)
                : "";
        ModuleSettings.setModelSettings(
                this,
                modelEnabled,
                originalGender,
                modelCharacterId,
                modelActionId,
                modelFinalLoop,
                modelForceLoop,
                modelCrossfade,
                number(loopStart),
                number(loopEnd),
                number(crossfadeDuration),
                number(scale),
                logoEnabled,
                color,
                configuration);
        renderModelPage();
    }

    private String buildModelConfiguration(
            boolean custom,
            ModelPresetIndex.Character character,
            ModelPresetIndex.Action action,
            double scale,
            String color,
            double loopStart,
            double loopEnd,
            double crossfadeDuration) {
        StringBuilder text = new StringBuilder();
        append(text, "schema_version=5");
        append(text, "enabled=true");
        append(text, "model_replacement_enabled=" + custom);
        append(text, "logo_theme_enabled=" + logoEnabled);
        append(text, "logo_theme_color=" + color);
        append(text, "diagnostics=true");
        if (!custom) return text.toString();
        append(text, "character=" + character.id());
        append(text, "final_action=" + action.id());
        append(text, "model_path=" + character.modelPath());
        append(text, "model_path_hash=" + character.modelPathHash());
        append(text, "model_bundle_hash=" + character.modelBundleHash());
        appendAsset(text, "sit_loop", character.sitLoop());
        appendAsset(text, "sit_special", character.sitSpecial());
        appendAsset(text, "sit_to_walk", character.sitToWalk());
        append(text, "final_path=" + action.path());
        append(text, "final_path_hash=" + action.pathHash());
        append(text, "final_label=" + action.id());
        append(text, "final_native_loop=" + action.nativeLoop());
        append(text, "start_yaw=-120");
        append(text, "turn_duration=3.0333335");
        append(text, "scale=" + number(scale));
        append(text, "forward_lean_sample=1");
        append(text, "sit_loop_speed=1");
        append(text, "sit_special_speed=1");
        append(text, "sit_to_walk_speed=1");
        append(text, "final_speed=1");
        append(text, "final_loop=" + modelFinalLoop);
        append(text, "force_loop=" + modelForceLoop);
        append(text, "use_crossfade=" + modelCrossfade);
        append(text, "loop_start=" + number(loopStart));
        append(text, "loop_end=" + number(loopEnd));
        append(text, "crossfade_duration=" + number(crossfadeDuration));
        return text.toString();
    }

    private static void appendAsset(
            StringBuilder text, String prefix, ModelPresetIndex.Asset asset) {
        append(text, prefix + "_path=" + asset.path());
        append(text, prefix + "_path_hash=" + asset.pathHash());
        append(text, prefix + "_label=" + asset.label());
    }

    private static void append(StringBuilder text, String line) {
        text.append(line).append('\n');
    }

    private static String number(double value) {
        String result = String.format(Locale.ROOT, "%.8f", value);
        return result.replaceFirst("0+$", "").replaceFirst("\\.$", "");
    }

    private String voiceSummary() {
        int rules = parseRules(ModuleSettings.getVoiceRules(this)).size();
        int packs = ModuleSettings.getVoiceReplacementPacks(this).size();
        List<String> parts = new ArrayList<>(2);
        if (rules > 0) parts.add(getResources().getQuantityString(R.plurals.home_voice_rules, rules, rules));
        if (packs > 0) parts.add(getResources().getQuantityString(R.plurals.home_voice_packs, packs, packs));
        return String.join(" · ", parts);
    }

    private void setupVoicePage() {
        LinearLayout page = findViewById(R.id.voice_section);
        if (page == null) return;
        page.removeAllViews();
        if (BuildConfig.DEBUG && getIntent().hasExtra("voice_rules")) {
            ModuleSettings.setVoiceRules(this, getIntent().getStringExtra("voice_rules"));
        }
        voiceLanguageLabels = new String[]{
                Text.of("跟随游戏"), Text.of("中文"), "English", Text.of("日本語"), Text.of("한국어")
        };
        voiceState = new BemSettingsState();
        ComposeView view = new ComposeView(this);
        BemSettings.bind(view, getString(R.string.voice_page), Text.of("‹"),
                () -> goTo(ENHANCEMENT_PAGE), voiceState, false);
        page.addView(view, new LinearLayout.LayoutParams(-1, -2));
        updateVoicePacks(null);
    }

    /**
     * Follows the desktop page: pick a character, pick a language, then add or
     * update one rule. The configured rules are listed below with a delete
     * action, instead of a spinner per character on one long screen.
     */
    private void renderVoicePage() {
        if (voiceState == null) return;
        List<BemRow> rows = new ArrayList<>();
        if (voiceIndex != null) {
            rows.add(new BemCaption("pick_caption", Text.of("设置角色语言")));
            rows.add(new BemChoice("pick_character", Text.of("角色"),
                    voicePickCharacter == null ? Text.of("未选择") : voiceCharacterName(),
                    this::pickVoiceCharacter));
            rows.add(new BemChoice("pick_language", Text.of("配音语言"),
                    voiceLanguageLabels[voicePickLanguage], this::pickVoiceLanguage));
            rows.add(new BemAction("add_rule", Text.of("添加或更新规则"), true, this::addVoiceRule));
        } else if (!voiceIndexError.isEmpty()) {
            rows.add(new BemText("voice_error", voiceIndexError));
        }
        rows.add(new BemCaption("replacement_caption", Text.of("自定义语音包")));
        if (voicePacksBusy) {
            rows.add(new BemText("replacement_busy", Text.of("正在更新语音包…")));
        } else {
            rows.add(new BemAction("replacement_import", Text.of("导入语音包"), true,
                    this::pickVoiceReplacementPackage));
        }
        if (!voiceStatus.isEmpty()) rows.add(new BemText("voice_status", voiceStatus));
        if (voicePacks.isEmpty()) {
            if (!voicePacksBusy) rows.add(new BemText("replacement_empty", Text.of("暂无自定义语音包。")));
        } else {
            int enabled = 0;
            for (var pack : voicePacks) if (pack.enabled()) ++enabled;
            rows.add(new BemText("replacement_summary", String.format(Locale.getDefault(),
                    Text.of("已启用 %d/%d · 重复语音以上方为准"), enabled, voicePacks.size())));
            for (int position = 0; position < voicePacks.size(); ++position) {
                var pack = voicePacks.get(position);
                String detail = pack.enabled()
                        ? String.format(Locale.getDefault(), Text.of("生效 %d/%d 条"),
                                pack.effectiveCount(), pack.entryCount())
                        : getResources().getQuantityString(R.plurals.voice_pack_disabled,
                                pack.entryCount(), pack.entryCount());
                rows.add(new BemVoicePack("replacement:" + pack.id(), position + 1, pack.name(),
                        pack.version() + "  ·  " + detail, pack.enabled(), !voicePacksBusy,
                        value -> updateVoicePacks(() ->
                                VoiceReplacementPackageService.setEnabled(this, pack.id(), value)),
                        position + 1 < voicePacks.size(),
                        new BemActionItem(Text.of("上移"), false, () -> updateVoicePacks(() ->
                                VoiceReplacementPackageService.move(this, pack.id(), -1))),
                        new BemActionItem(Text.of("下移"), false, () -> updateVoicePacks(() ->
                                VoiceReplacementPackageService.move(this, pack.id(), 1))),
                        new BemActionItem(Text.of("移除"), false, () -> updateVoicePacks(() ->
                                VoiceReplacementPackageService.remove(this, pack.id())))));
            }
        }
        Map<String, String> rules = parseRules(ModuleSettings.getVoiceRules(this));
        rows.add(new BemCaption("configured_caption", Text.of("已配置角色")));
        if (rules.isEmpty()) {
            rows.add(new BemText("voice_empty",
                    Text.of("尚未配置角色，将全部跟随游戏全局语言。")));
        } else {
            for (Map.Entry<String, String> entry : rules.entrySet()) {
                String speaker = entry.getKey();
                rows.add(new BemEntry("rule:" + speaker, voiceCharacterName(speaker),
                        voiceLanguageLabels[languagePosition(entry.getValue())],
                        Text.of("删除"), () -> removeVoiceRule(speaker)));
            }
        }
        voiceState.submit(rows);
    }

    private String voiceCharacterName() {
        return voicePickCharacter == null ? "" : voiceCharacterName(voicePickCharacter);
    }

    private String voiceCharacterName(String characterId) {
        if (voiceIndex == null) return characterId;
        for (VoiceCatalogIndex.CharacterChoice choice : voiceIndex.characters()) {
            if (choice.characterId().equalsIgnoreCase(characterId)) return choice.displayName();
        }
        return characterId;
    }

    private void pickVoiceCharacter() {
        if (voiceIndex == null) return;
        List<VoiceCatalogIndex.CharacterChoice> characters = voiceIndex.characters();
        String[] names = new String[characters.size()];
        int selected = -1;
        for (int i = 0; i < names.length; i++) {
            names[i] = characters.get(i).displayName();
            if (characters.get(i).characterId().equalsIgnoreCase(voicePickCharacter)) selected = i;
        }
        new AlertDialog.Builder(this)
                .setTitle(Text.of("角色"))
                .setSingleChoiceItems(names, selected, (dialog, which) -> {
                    dialog.dismiss();
                    voicePickCharacter = characters.get(which).characterId();
                    // Opening a character preselects the language it already has,
                    // the way the desktop page does when the combo box changes.
                    voicePickLanguage = languagePosition(parseRules(
                            ModuleSettings.getVoiceRules(this))
                            .getOrDefault(voicePickCharacter, "FollowGlobal"));
                    voiceStatus = "";
                    renderVoicePage();
                })
                .setNegativeButton(android.R.string.cancel, null)
                .show();
    }

    private void pickVoiceLanguage() {
        new AlertDialog.Builder(this)
                .setTitle(Text.of("配音语言"))
                .setSingleChoiceItems(voiceLanguageLabels, voicePickLanguage, (dialog, which) -> {
                    dialog.dismiss();
                    voicePickLanguage = which;
                    voiceStatus = "";
                    renderVoicePage();
                })
                .setNegativeButton(android.R.string.cancel, null)
                .show();
    }

    private void pickVoiceReplacementPackage() {
        startActivityForResult(new Intent(Intent.ACTION_OPEN_DOCUMENT)
                .setType("*/*")
                .putExtra(Intent.EXTRA_TITLE, Text.of("选择 .bevoice 语音包"))
                .addCategory(Intent.CATEGORY_OPENABLE), VOICE_PACKAGE_PICK);
    }

    private void importVoiceReplacementPackage(Uri uri) {
        updateVoicePacks(() -> {
            try (java.io.InputStream input = getContentResolver().openInputStream(uri)) {
                if (input == null) throw new java.io.IOException(Text.of("无法读取语音包"));
                VoiceReplacementPackageService.install(this, this, input);
            }
        });
    }

    private interface VoicePackEdit {
        void apply() throws Exception;
    }

    // Reading the indexes and rebuilding a large catalog both stay off the UI thread.
    private void updateVoicePacks(VoicePackEdit edit) {
        if (voicePacksBusy) return;
        voicePacksBusy = true;
        voiceStatus = "";
        renderVoicePage();
        VoiceCatalogIndex previousIndex = voiceIndex;
        new Thread(() -> {
            VoiceCatalogIndex index = previousIndex;
            String indexError = "";
            String message = "";
            try {
                if (index == null) index = VoiceCatalogIndex.load(this);
            } catch (Exception error) {
                indexError = getString(R.string.voice_table_failed, error.getMessage());
            }
            if (edit != null) {
                try {
                    edit.apply();
                    message = Text.of("已保存，下次启动游戏时生效。");
                } catch (Exception error) {
                    message = Text.of("语音包操作失败：") + error.getMessage();
                }
            }
            var packs = VoiceReplacementPackageService.list(this);
            VoiceCatalogIndex loaded = index;
            String failure = indexError;
            String status = message;
            runOnUiThread(() -> {
                if (isFinishing() || isDestroyed()) return;
                voiceIndex = loaded;
                voiceIndexError = failure;
                voicePacks = packs;
                voicePacksBusy = false;
                if (edit != null) {
                    voiceStatus = status;
                    // Importing or rebuilding a large pack may finish after navigation.
                    if (currentPage == HOME_PAGE) setupHomePage();
                    if (currentPage == ENHANCEMENT_PAGE) setupEnhancementPage();
                    if (currentPage != VOICE_PAGE) Toast.makeText(this, status, Toast.LENGTH_LONG).show();
                }
                renderVoicePage();
            });
        }, "voice-packs").start();
    }

    private void addVoiceRule() {
        if (voicePickCharacter == null) {
            voiceStatus = Text.of("请先选择角色。");
            renderVoicePage();
            return;
        }
        Map<String, String> rules = parseRules(ModuleSettings.getVoiceRules(this));
        if (voicePickLanguage <= 0) {
            // The Android runtime only routes the four real language packs, so
            // "follow the game" is expressed by having no rule at all.
            rules.remove(voicePickCharacter);
            voiceStatus = voiceCharacterName() + Text.of(" 已恢复跟随游戏全局语言。");
        } else {
            rules.put(voicePickCharacter, LANGUAGE_VALUES[voicePickLanguage]);
            voiceStatus = voiceCharacterName() + Text.of(" 将使用 ")
                    + voiceLanguageLabels[voicePickLanguage] + Text.of("。");
        }
        writeVoiceRules(rules);
    }

    private void removeVoiceRule(String speaker) {
        Map<String, String> rules = parseRules(ModuleSettings.getVoiceRules(this));
        rules.remove(speaker);
        voiceStatus = voiceCharacterName(speaker) + Text.of(" 的规则已删除。");
        writeVoiceRules(rules);
    }

    private void writeVoiceRules(Map<String, String> rules) {
        StringBuilder serialized = new StringBuilder();
        for (Map.Entry<String, String> entry : rules.entrySet()) {
            if (serialized.length() > 0) serialized.append(';');
            serialized.append(entry.getKey()).append(':').append(entry.getValue());
        }
        ModuleSettings.setVoiceRules(this, serialized.toString());
        renderVoicePage();
    }

    private static Map<String, String> parseRules(String value) {
        Map<String, String> rules = new LinkedHashMap<>();
        if (value == null || value.isEmpty()) return rules;
        for (String item : value.split(";")) {
            int separator = item.indexOf(':');
            if (separator > 0 && separator + 1 < item.length()) {
                rules.put(item.substring(0, separator), item.substring(separator + 1));
            }
        }
        return rules;
    }

    private static int languagePosition(String value) {
        for (int index = 0; index < LANGUAGE_VALUES.length; ++index) {
            if (LANGUAGE_VALUES[index].equalsIgnoreCase(value)) return index;
        }
        return 0;
    }

    // The directory and search share destinations. Only the directory needs
    // switch values, so searching never republishes settings or reads status.
    private record Enhancement(String group, FeatureSearch target, BooleanSupplier enabled) {}

    private List<Enhancement> buildEnhancements() {
        return List.of(
                new Enhancement(GROUP_INDEX_MODELS, new FeatureSearch(getString(R.string.model_page),
                        labels(R.string.model_character, R.string.model_action, R.string.home_feature_logo),
                        "开屏模型 登录场景 登录模型 登录角色模型替换 动作 强制循环 交叉混合 模型缩放 主题色 logo login model animation loop scale",
                        this::openModelPage), () -> ModuleSettings.isModelEnabled(this)),
                new Enhancement(GROUP_INDEX_MODELS, new FeatureSearch(getString(R.string.custom_model_page),
                        labels(R.string.library_models, R.string.library_favorites, R.string.library_new_group),
                        "第三方模型 模型包 模型预览 动作预览 安装 导入 分组 收藏 自定义模型 mod bem import custom model library favorites preview animation",
                        this::openCustomModelPage), null),
                new Enhancement(GROUP_INDEX_MODELS, new FeatureSearch(getString(R.string.appearance_card_title),
                        labels(R.string.appearance_weapon_section_title, R.string.appearance_character_unmasked,
                                R.string.appearance_effects_section_title),
                        "管理员外观 水墨 武器 宏愿 服装 摘面具 剑光 特效 appearance ink weapon unmasked effects",
                        () -> openEnhancementFeature(EnhancementSettingsActivity.APPEARANCE)),
                        () -> ModuleSettings.isAppearanceEnabled(this)),
                new Enhancement(GROUP_INDEX_GAMEPLAY, new FeatureSearch(getString(R.string.ui_card_title),
                        labels(R.string.ui_hide_uid, R.string.ui_hide_hud, R.string.ui_pc),
                        "界面增强 隐藏UID 去水印 隐藏界面 隐藏HUD PC界面 键鼠 电脑布局 hide uid watermark hud pcui interface",
                        () -> openEnhancementFeature(EnhancementSettingsActivity.INTERFACE)),
                        () -> interfaceState() != null),
                new Enhancement(GROUP_INDEX_GAMEPLAY, new FeatureSearch(Text.of("显示增强"),
                        String.join(" · ", Text.of("帧率上限"), Text.of("渲染分辨率"), Text.of("屏幕方向")),
                        "显示增强 帧率上限 解锁帧率 帧数 分辨率 横屏 竖屏 屏幕方向 display fps framerate resolution orientation",
                        () -> openEnhancementFeature(EnhancementSettingsActivity.DISPLAY)),
                        () -> ModuleSettings.isDisplayEnabled(this)),
                new Enhancement(GROUP_INDEX_GAMEPLAY, new FeatureSearch(getString(R.string.camera_card_title),
                        labels(R.string.camera_free, R.string.camera_global_fov_value, R.string.camera_pause),
                        "相机增强 自由相机 自由视角 自由镜头 角色跟随 移动速度 全局视野 视场角 时间冻结 时停 暂停 反虚化 去虚化 free camera follow speed fov pause freeze dither",
                        () -> openEnhancementFeature(EnhancementSettingsActivity.CAMERA)),
                        () -> cameraState() != null),
                new Enhancement(GROUP_INDEX_GAMEPLAY, new FeatureSearch(getString(R.string.home_feature_dash),
                        labels(R.string.dash_aglina, R.string.dash_liino, R.string.dash_jsspsi),
                        "持续冲刺 奔跑 疾跑 洁尔佩塔 梨诺 祀 sustained dash sprint gilberta reno",
                        () -> openEnhancementFeature(EnhancementSettingsActivity.DASH)),
                        () -> ModuleSettings.isSustainedDashEnabled(this)),
                new Enhancement(GROUP_INDEX_GAMEPLAY, new FeatureSearch(getString(R.string.overlay_card_title),
                        labels(R.string.overlay_auto_snap, R.string.overlay_transparency, R.string.overlay_preview),
                        "悬浮窗 浮窗 悬浮球 透明度 贴边 吸附 预览 overlay floating window transparency snap preview",
                        () -> openEnhancementFeature(EnhancementSettingsActivity.OVERLAY)),
                        () -> ModuleSettings.isOverlayEnabled(this)),
                new Enhancement(GROUP_INDEX_CONTENT, new FeatureSearch(getString(R.string.voice_page),
                        Text.of("设置角色语言") + " · " + Text.of("自定义语音包"),
                        "角色配音 语音包 自定义语音 角色语言 配音语言 voice dubbing language bevoice",
                        this::openVoicePage), () -> !voiceSummary().isEmpty()),
                new Enhancement(GROUP_INDEX_CONTENT, new FeatureSearch(getString(R.string.mmd_title),
                        labels(R.string.mmd_import_label, R.string.mmd_body, R.string.camera_keyframe_loop),
                        "MMD 作品库 导入 舞蹈 动作 循环播放 音乐 音频 音量 表情 地形跟随 运镜 布料 关键帧 vmd dance motion music audio loop camera cloth terrain keyframe",
                        this::openMmdLibrary), () -> ModuleSettings.isMmdEnabled(this)),
                new Enhancement(GROUP_INDEX_CONTENT, new FeatureSearch(Text.of("会客室媒体屏"),
                        Text.of("导入媒体文件") + " · " + Text.of("投屏与适配"),
                        "会客室媒体屏 媒体屏幕 播放视频声音 图片轮播 循环播放 大屏投屏 小屏投屏 音量 输出分辨率 快捷键 guest room media screen video slideshow image audio loop volume hotkey",
                        this::openMediaScreen), null),
                new Enhancement(GROUP_INDEX_CONTENT, new FeatureSearch(Text.of("创意工坊"),
                        getString(R.string.bem_models_title),
                        "创意工坊 创意工场 模型下载 workshop download models", this::openWorkshop), null));
    }

    private String labels(int... ids) {
        List<String> names = new ArrayList<>();
        for (int id : ids) names.add(getString(id));
        return String.join(" · ", names);
    }

    private List<FeatureSearch> buildHomeSearch() {
        List<FeatureSearch> targets = new ArrayList<>();
        for (Enhancement item : enhancements) targets.add(item.target());
        targets.add(new FeatureSearch(getString(R.string.enhancement_page),
                labels(R.string.enhancement_group_models, R.string.enhancement_group_gameplay,
                        R.string.enhancement_group_content),
                "增强功能 功能列表 enhancements", () -> goTo(ENHANCEMENT_PAGE)));
        targets.add(new FeatureSearch(getString(R.string.custom_model_page) + " › " + getString(R.string.library_settings),
                labels(R.string.bem_hot_switch, R.string.bem_storage),
                "第三方模型设置 实验功能 模型热切换 克隆模型 释放旧模型资源 模型加载优化 加载速度 关闭模型校验 强制应用模型修改 存储 本地副本 bem settings experimental hot switch clone loading validation storage",
                () -> {
                    openCustomModelPage();
                    bemPage.showTab(BemLibraryView.SETTINGS);
                }));
        targets.add(new FeatureSearch(getString(R.string.custom_model_page) + " › " + getString(R.string.library_sources),
                labels(R.string.bem_models_quark, R.string.bem_models_baidu),
                "外观下载 获取模型 模型下载 夸克网盘 百度网盘 discord download sources quark baidu",
                () -> {
                    openCustomModelPage();
                    bemPage.showTab(BemLibraryView.SOURCES);
                }));
        targets.add(new FeatureSearch(getString(R.string.personalization),
                labels(R.string.skin_section, R.string.wallpaper_section, R.string.skin_intro),
                "个性化 界面主题 皮肤 壁纸 背景 启动动画 深色 浅色 夜间模式 personalization theme skin wallpaper background intro dark light",
                () -> startActivity(new Intent(this, PersonalizationActivity.class))));
        targets.add(new FeatureSearch(getString(R.string.about_page),
                String.join(" · ", Text.of("界面语言"), Text.of("软件更新"), Text.of("资源更新"), Text.of("诊断日志")),
                "关于 设置 语言 版本 软件更新 检查更新 资源包 诊断日志 导出日志 反馈 about settings language version update resources diagnostics logs github discord",
                () -> goTo(ABOUT_PAGE)));
        targets.add(new FeatureSearch(getString(R.string.sponsor), "",
                "赞助 支持作者 捐赠 sponsor donate", () -> SponsorDialog.show(this)));
        return targets;
    }

    private void setupEnhancementPage() {
        ModuleSettings.republishConfigurations(this);
        LinearLayout page = findViewById(R.id.enhancement_section);
        if (page == null) return;
        page.removeAllViews();

        List<BemIndexItem> items = new ArrayList<>();
        for (Enhancement item : enhancements) {
            FeatureSearch target = item.target();
            indexItem(items, item.group(), target.title,
                    item.enabled() == null ? null : item.enabled().getAsBoolean(), target.open);
        }

        Map<String, String> groupLabels = new LinkedHashMap<>();
        groupLabels.put(GROUP_INDEX_MODELS, getString(R.string.enhancement_group_models));
        groupLabels.put(GROUP_INDEX_GAMEPLAY, getString(R.string.enhancement_group_gameplay));
        groupLabels.put(GROUP_INDEX_CONTENT, getString(R.string.enhancement_group_content));

        // The directory is drawn in Compose; this activity still owns the data,
        // the strings and the navigation.
        ComposeView directory = new ComposeView(this);
        BemIndex.bind(directory, getString(R.string.enhancement_page), groupLabels, items);
        page.addView(directory, new LinearLayout.LayoutParams(-1, -2));
    }

    /**
     * Adds one directory row. A null state means the entry has no on/off of its
     * own, so no state tag is drawn.
     */
    private void indexItem(List<BemIndexItem> items, String group, String name,
            Boolean on, Runnable action) {
        String state = on == null ? ""
                : getString(on ? R.string.index_state_on : R.string.index_state_off);
        items.add(new BemIndexItem(group, name, state, on != null && on, () -> {
            flushModelEdits();
            action.run();
        }));
    }

    private Button enhancementButton(String title) {
        Button button = new Button(this);
        button.setText(title);
        button.setTextSize(15);
        button.setAllCaps(false);
        button.setMinHeight(0);
        button.setMinimumHeight(dp(56));
        button.setPadding(dp(16), dp(12), dp(16), dp(12));
        button.setGravity(android.view.Gravity.START | android.view.Gravity.CENTER_VERTICAL);
        button.setTextColor(AppTheme.color(this, R.color.text_primary));
        button.setBackgroundResource(R.drawable.bg_ghost_button);
        return button;
    }

    private void setupAboutPage() {
        LinearLayout page = findViewById(R.id.about_section);
        if (page == null) return;
        page.removeAllViews();

        // One page, one ComposeView, one scroll area. A second ComposeView below
        // the About content measures to zero height inside the unbounded scroll
        // shell, so resource updates are rows of this page instead.
        ComposeView view = new ComposeView(this);
        page.addView(view, new LinearLayout.LayoutParams(-1, -2));
        aboutPage = new AboutPage(this, view);
    }

    private void applyResponsiveShell() {
        android.widget.ScrollView scroll = findViewById(R.id.responsive_scroll);
        LinearLayout content = findViewById(R.id.responsive_content);
        LinearLayout navigation = findViewById(R.id.page_navigation);

        // The legacy tab buttons are dropped from the shell; the bar is drawn by
        // the shared components so it follows the same palette as the pages.
        content.removeView(navigation);
        ((ViewGroup) scroll.getParent()).removeView(scroll);
        LinearLayout shell = new LinearLayout(this);
        boolean wide = AppTheme.hasRail(this);
        shell.setOrientation(wide ? LinearLayout.HORIZONTAL : LinearLayout.VERTICAL);
        ComposeView tabs = new ComposeView(this);
        BemTabs.bind(tabs, tabsState, wide);
        if (wide) {
            LinearLayout rail = new LinearLayout(this);
            rail.setOrientation(LinearLayout.VERTICAL);
            rail.setPadding(dp(12), dp(16), dp(12), dp(12));
            if (AppTheme.skin(this) == UiSkin.BA) {
                android.widget.ImageView mark = new android.widget.ImageView(this);
                mark.setImageResource(R.drawable.ba_wordmark);
                mark.setContentDescription(getString(R.string.app_name));
                mark.setScaleType(android.widget.ImageView.ScaleType.FIT_CENTER);
                mark.setPadding(dp(4), 0, dp(4), dp(8));
                rail.addView(mark, new LinearLayout.LayoutParams(-1, dp(59)));
            } else {
                TextView title = new TextView(this);
                title.setText(R.string.app_name);
                title.setTextSize(TypedValue.COMPLEX_UNIT_SP, 18);
                title.setTextColor(AppTheme.color(this, R.color.text_primary));
                title.setTypeface(Typeface.create("sans-serif-medium", Typeface.NORMAL));
                title.setPadding(dp(8), dp(8), dp(8), dp(16));
                rail.addView(title);
            }
            rail.addView(tabs, new LinearLayout.LayoutParams(-1, 0, 1f));
            shell.addView(rail, new LinearLayout.LayoutParams(dp(240), -1));
            shell.addView(scroll, new LinearLayout.LayoutParams(0, -1, 1));
        } else {
            shell.addView(scroll, new LinearLayout.LayoutParams(
                    ViewGroup.LayoutParams.MATCH_PARENT, 0, 1.0f));
            LinearLayout.LayoutParams navParams = new LinearLayout.LayoutParams(
                    ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
            navParams.setMargins(dp(12), dp(4), dp(12), dp(8));
            shell.addView(tabs, navParams);
        }
        setContentView(shell);
        shell.setOnApplyWindowInsetsListener((view, insets) -> {
            view.setPadding(insets.getSystemWindowInsetLeft(), insets.getSystemWindowInsetTop(),
                    insets.getSystemWindowInsetRight(), insets.getSystemWindowInsetBottom());
            return insets;
        });
        shell.requestApplyInsets();
        scrollSelectedNavigation();
        scroll.addOnLayoutChangeListener((v,l,t,r,b,ol,ot,or,ob) -> {
            int maxWidth = Math.min(r-l, dp(860));
            android.widget.FrameLayout.LayoutParams p = (android.widget.FrameLayout.LayoutParams) content.getLayoutParams();
            if (p.width != maxWidth) {
                p.width = maxWidth; p.gravity = android.view.Gravity.CENTER_HORIZONTAL;
                content.setLayoutParams(p);
            }
        });
    }

    private int dp(int value) {
        return Math.round(value * getResources().getDisplayMetrics().density);
    }
    private void scrollSelectedNavigation() {
        // The Compose tab bar always fits, so there is nothing to scroll.
    }
}
