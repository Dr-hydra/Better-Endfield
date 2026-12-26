package dev.betterendfield.next;

import android.content.Context;
import android.content.SharedPreferences;
import android.content.res.Configuration;
import android.util.TypedValue;

import java.util.ArrayList;
import java.util.Collections;
import java.util.HashSet;
import java.util.LinkedHashSet;
import java.util.List;
import java.util.Set;

/** The launcher owns its artwork and rotation state. Never publish these to the game. */
public final class AppTheme {
    static final String KEY = "app_appearance";
    static final String SYSTEM = "system";
    static final String DARK = "dark";
    static final String LIGHT = "light";
    private static final String SKIN = "skin";
    private static final String ROTATE = "rotate";
    private static final String QUEUE = "queue";
    private static final String USED = "used";
    private static final String INTRO = "intro";
    private static final String BA_INTRO = "ba_intro";

    private AppTheme() {}

    public static SharedPreferences preferences(Context context) {
        return context.getSharedPreferences("launcher_appearance", Context.MODE_PRIVATE);
    }

    public static UiSkin skin(Context context) {
        return UiSkin.from(preferences(context).getString(SKIN, null));
    }

    public static boolean hasRail(Context context) {
        Configuration config = context.getResources().getConfiguration();
        return config.screenWidthDp >= 720 && config.fontScale < 1.5f;
    }

    static void choose(Context context, UiSkin skin) {
        if (skin == skin(context)) return;
        preferences(context).edit().putString(SKIN, skin.key).apply();
        ThemeBackgrounds.advance(context, skin);
    }

    static boolean rotating(Context context) {
        return preferences(context).getBoolean(ROTATE, true);
    }

    static void setRotating(Context context, boolean enabled) {
        preferences(context).edit().putBoolean(ROTATE, enabled).apply();
    }

    static Set<String> queue(Context context) {
        Set<String> included = preferences(context).getStringSet(QUEUE, null);
        Set<String> result = new LinkedHashSet<>();
        for (UiSkin skin : UiSkin.values()) {
            if (included == null || included.contains(skin.key)) result.add(skin.key);
        }
        return result;
    }

    static void setQueue(Context context, Set<String> selection) {
        preferences(context).edit().putStringSet(QUEUE, new HashSet<>(selection)).remove(USED).apply();
    }

    /** Called once on a fresh launcher entry, never on recreation or internal navigation. */
    static void beginLaunch(Context context) {
        SharedPreferences prefs = preferences(context);
        UiSkin current = skin(context);
        if (rotating(context)) {
            List<String> pool = new ArrayList<>(queue(context));
            if (!pool.isEmpty()) {
                Set<String> used = new HashSet<>(prefs.getStringSet(USED, Collections.emptySet()));
                String next = ThemeShuffle.next(pool, prefs.getString(SKIN, null), used, null);
                prefs.edit().putString(SKIN, next).putStringSet(USED, used).apply();
                current = UiSkin.from(next);
            }
        }
        ThemeBackgrounds.advance(context, current);
    }

    static boolean introEnabled(Context context) {
        return preferences(context).getBoolean(INTRO, true);
    }

    static void setIntroEnabled(Context context, boolean enabled) {
        preferences(context).edit().putBoolean(INTRO, enabled).apply();
    }

    static String baIntro(Context context) {
        return preferences(context).getString(BA_INTRO, "random");
    }

    static void setBaIntro(Context context, String variant) {
        preferences(context).edit().putString(BA_INTRO, variant).apply();
    }

    static String selected(Context context) {
        String value = FrameworkSettings.open(context).getString(KEY, SYSTEM);
        return LIGHT.equals(value) || DARK.equals(value) ? value : SYSTEM;
    }

    private static boolean originalDark(Context context) {
        String value = selected(context);
        if (DARK.equals(value)) return true;
        if (LIGHT.equals(value)) return false;
        int mode = context.getResources().getConfiguration().uiMode
                & Configuration.UI_MODE_NIGHT_MASK;
        return mode == Configuration.UI_MODE_NIGHT_YES;
    }

    public static boolean isDark(Context context) {
        return skin(context) == UiSkin.DEFAULT && originalDark(context);
    }

    /** Keep the original palette preference when switching to an illustrated skin. */
    static Context wrap(Context base) {
        boolean dark = originalDark(base);
        Configuration config = new Configuration(base.getResources().getConfiguration());
        config.uiMode = (config.uiMode & ~Configuration.UI_MODE_NIGHT_MASK)
                | (dark ? Configuration.UI_MODE_NIGHT_YES : Configuration.UI_MODE_NIGHT_NO);
        return base.createConfigurationContext(config);
    }

    static void select(Context context, String value) {
        FrameworkSettings.open(context).edit().putString(KEY, value).apply();
    }

    public static int color(Context context, int colorId) {
        int attr = attribute(colorId);
        TypedValue value = new TypedValue();
        if (attr != 0 && context.getTheme().resolveAttribute(attr, value, true)
                && value.type >= TypedValue.TYPE_FIRST_COLOR_INT && value.type <= TypedValue.TYPE_LAST_COLOR_INT) {
            return value.data;
        }
        return context.getColor(colorId);
    }

    public static int signal(Context context) {
        TypedValue value = new TypedValue();
        if (context.getTheme().resolveAttribute(R.attr.bemSignal, value, true)) return value.data;
        return context.getColor(R.color.accent);
    }

    private static int attribute(int colorId) {
        if (colorId == R.color.app_background) return R.attr.bemAppBackground;
        if (colorId == R.color.surface) return R.attr.bemSurface;
        if (colorId == R.color.surface_high) return R.attr.bemSurfaceHigh;
        if (colorId == R.color.surface_row) return R.attr.bemSurfaceRow;
        if (colorId == R.color.surface_border) return R.attr.bemSurfaceBorder;
        if (colorId == R.color.surface_border_soft) return R.attr.bemSurfaceBorderSoft;
        if (colorId == R.color.accent) return R.attr.bemAccent;
        if (colorId == R.color.accent_dark) return R.attr.bemAccentDark;
        if (colorId == R.color.accent_soft) return R.attr.bemAccentSoft;
        if (colorId == R.color.accent_ink) return R.attr.bemAccentInk;
        if (colorId == R.color.text_primary) return R.attr.bemTextPrimary;
        if (colorId == R.color.text_secondary) return R.attr.bemTextSecondary;
        if (colorId == R.color.text_muted) return R.attr.bemTextMuted;
        if (colorId == R.color.input_background) return R.attr.bemInputBackground;
        if (colorId == R.color.icon_background) return R.attr.bemIconBackground;
        if (colorId == R.color.slider_track) return R.attr.bemSliderTrack;
        if (colorId == R.color.switch_thumb_off) return R.attr.bemSwitchThumbOff;
        if (colorId == R.color.switch_track_on) return R.attr.bemSwitchTrackOn;
        if (colorId == R.color.switch_track_off) return R.attr.bemSwitchTrackOff;
        return 0;
    }
}
