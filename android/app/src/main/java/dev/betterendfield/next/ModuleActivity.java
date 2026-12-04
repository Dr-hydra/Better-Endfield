package dev.betterendfield.next;

import android.content.Context;

import androidx.activity.ComponentActivity;

import dev.betterendfield.next.ui.BemAppearance;

/**
 * Applies the module locale and appearance without changing the game's
 * process-wide Locale or night mode.
 *
 * ComponentActivity (not plain Activity) because the rebuilt pages host Compose
 * through ComposeView, which requires a ViewTreeLifecycleOwner and a
 * ViewTreeSavedStateRegistryOwner on the window.
 */
abstract class ModuleActivity extends ComponentActivity {
    private String displayedLanguage;
    private boolean displayedDark;

    @Override protected void attachBaseContext(Context base) {
        Context localized = AppLanguage.wrap(base);
        Context themed = AppTheme.wrap(localized);
        displayedLanguage = AppLanguage.tag();
        // The Compose pages read this before their first composition.
        BemAppearance.setDark(AppTheme.isDark(base));
        displayedDark = BemAppearance.getDark();
        super.attachBaseContext(themed);
    }

    @Override protected void onResume() {
        super.onResume();
        if (!AppLanguage.tag().equals(displayedLanguage)
                || AppTheme.isDark(this) != displayedDark) recreate();
    }
}
