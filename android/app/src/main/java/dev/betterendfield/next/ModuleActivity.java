package dev.betterendfield.next;

import android.content.Context;
import android.os.Bundle;

import androidx.activity.ComponentActivity;

import dev.betterendfield.next.ui.BemAppearance;

/** Applies UI preferences only to settings activities, never to the game's context. */
abstract class ModuleActivity extends ComponentActivity {
    private String displayedLanguage;
    private String displayedAppearance;
    private UiSkin displayedSkin;

    @Override protected void attachBaseContext(Context base) {
        Context localized = AppLanguage.wrap(base);
        displayedLanguage = AppLanguage.tag();
        displayedAppearance = AppTheme.selected(base);
        super.attachBaseContext(AppTheme.wrap(localized));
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
        if (!(this instanceof FrameworkBootstrapActivity)) ThemeBackgrounds.attach(this);
    }

    @Override protected void onResume() {
        super.onResume();
        if (!(this instanceof FrameworkBootstrapActivity) &&
                (!AppLanguage.tag().equals(displayedLanguage)
                || AppTheme.skin(this) != displayedSkin
                || !AppTheme.selected(this).equals(displayedAppearance))) {
            recreate();
        }
    }
}
