package dev.betterendfield.next;

import android.content.Context;
import android.content.SharedPreferences;
import android.content.res.Configuration;

/**
 * Which of the two appearances the app uses.
 *
 * <p>The default follows the system. The native views read {@code values} and
 * {@code values-night}, so the choice is applied by overriding the night mode on
 * the activity context; the Compose pages read the same answer through
 * {@link dev.betterendfield.next.ui.BemAppearance}.</p>
 */
final class AppTheme {
    static final String KEY = "app_appearance";
    static final String SYSTEM = "system";
    static final String DARK = "dark";
    static final String LIGHT = "light";

    private AppTheme() {}

    static String selected(Context context) {
        String value = FrameworkSettings.open(context).getString(KEY, SYSTEM);
        return LIGHT.equals(value) || DARK.equals(value) ? value : SYSTEM;
    }

    static boolean isDark(Context context) {
        String value = selected(context);
        if (DARK.equals(value)) return true;
        if (LIGHT.equals(value)) return false;
        int mode = context.getResources().getConfiguration().uiMode
                & Configuration.UI_MODE_NIGHT_MASK;
        return mode == Configuration.UI_MODE_NIGHT_YES;
    }

    /** The context whose resources resolve to the selected appearance. */
    static Context wrap(Context base) {
        boolean dark = isDark(base);
        Configuration config = new Configuration(base.getResources().getConfiguration());
        config.uiMode = (config.uiMode & ~Configuration.UI_MODE_NIGHT_MASK)
                | (dark ? Configuration.UI_MODE_NIGHT_YES : Configuration.UI_MODE_NIGHT_NO);
        return base.createConfigurationContext(config);
    }

    static void select(Context context, String value) {
        FrameworkSettings.open(context).edit().putString(KEY, value).apply();
    }
}
