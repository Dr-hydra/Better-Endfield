package dev.betterendfield.next;

import android.content.Context;
import android.content.res.Configuration;
import android.os.Bundle;

import androidx.activity.ComponentActivity;

import dev.betterendfield.next.ui.BemAppearance;

/** Applies UI preferences only to settings activities, never to the game's context. */
abstract class ModuleActivity extends ComponentActivity {
    private String displayedLanguage;
    private String displayedAppearance;
    private UiSkin displayedSkin;

    /** A full-screen host may own its background and update its controls in place. */
    protected boolean handlesAppearanceChanges() { return false; }

    @Override protected void attachBaseContext(Context base) {
        Context localized = AppLanguage.wrap(base);
        displayedLanguage = AppLanguage.tag();
        displayedAppearance = AppTheme.selected(base);
        if (handlesAppearanceChanges()) {
            // Only override the locale. Pinning uiMode here would mask subsequent night-mode changes.
            Configuration language = new Configuration();
            language.setLocales(localized.getResources().getConfiguration().getLocales());
            super.attachBaseContext(base.createConfigurationContext(language));
        } else {
            super.attachBaseContext(AppTheme.wrap(localized));
        }
    }

    @Override protected void onCreate(Bundle state) {
        displayedSkin = AppTheme.skin(this);
        if (!(this instanceof FrameworkBootstrapActivity)) {
            setTheme(displayedSkin.style);
            BemAppearance.setDark(AppTheme.isDark(this));
        }
        super.onCreate(state);
    }

    @Override protected void onPostCreate(Bundle state) {
        super.onPostCreate(state);
        // MainActivity builds its phone/tablet shell after inflating the legacy page roots.
        if (!(this instanceof FrameworkBootstrapActivity) && !handlesAppearanceChanges()) ThemeBackgrounds.attach(this);
    }

    @Override protected void onResume() {
        super.onResume();
        if (this instanceof FrameworkBootstrapActivity) return;
        if (!AppLanguage.tag().equals(displayedLanguage) || (!handlesAppearanceChanges() &&
                (AppTheme.skin(this) != displayedSkin || !AppTheme.selected(this).equals(displayedAppearance)))) {
            recreate();
        }
    }
}
