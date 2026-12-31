package dev.betterendfield.next;

import android.content.SharedPreferences;
import java.io.IOException;
import java.util.HashMap;
import java.util.Map;

/** The manager remembers all three choices. Only the active source enters the game. */
record MediaScreenSettings(boolean enabled, int mode, String options, String toggle, String pause) {
    static final String[] SOURCES = {"image", "slideshow", "video"};

    static Map<String, String> values(String ini) {
        Map<String, String> values = new HashMap<>();
        if (ini != null) for (String line : ini.split("\\n")) {
            int equal = line.indexOf('=');
            if (equal > 0) values.put(line.substring(0, equal), line.substring(equal + 1).trim());
        }
        return values;
    }

    static String current(SharedPreferences prefs) {
        return prefs.getString(ModuleSettings.MEDIA_SETTINGS, prefs.getString(ModuleSettings.MEDIA_CONFIGURATION, ""));
    }

    static void disable(SharedPreferences prefs) throws IOException {
        String previous = current(prefs).replaceAll("(?m)^enabled=.*\\n?", "");
        if (!FrameworkSettings.commit(prefs, Map.of(ModuleSettings.MEDIA_SETTINGS, "enabled=false\n" + previous,
                ModuleSettings.MEDIA_CONFIGURATION, ""))) throw new IOException(Text.of("设置保存失败"));
    }

    Map<String, String> changes(MediaScreenFiles.Selection selection) {
        String base = "enabled=" + enabled + "\nsource=" + SOURCES[mode] + "\n" + options;
        // Keep legacy choices in the manager. Android's panel dispatches media
        // commands directly and does not own the shared virtual keyboard.
        String saved = base + selection.savedPaths(mode) + "toggle_hotkey=" + toggle + "\npause_hotkey=" + pause + "\n";
        String active = base + selection.activePaths(mode) + "toggle_hotkey=NONE\npause_hotkey=NONE\ncontrol_hotkey=NONE\n";
        return Map.of(ModuleSettings.MEDIA_SETTINGS, saved, ModuleSettings.MEDIA_CONFIGURATION, enabled ? active : "");
    }

    static String target(String text, boolean required, String previous) {
        String path = text.trim();
        if (!path.isEmpty() && path.indexOf('\0') < 0 && !path.contains("\r") && !path.contains("\n")) return path;
        if (required) throw new IllegalArgumentException(Text.of("设置值无效"));
        return previous == null ? "ReceptionRoomImagePoster" : target(previous, false, null);
    }

    static double number(String raw, double minimum, double maximum, boolean required, String previous, double fallback) {
        try {
            double value = Double.parseDouble(raw);
            if (Double.isFinite(value) && value >= minimum && value <= maximum) return value;
        } catch (NumberFormatException ignored) {}
        if (required) throw new IllegalArgumentException(Text.of("设置值无效"));
        if (previous != null) return number(previous, minimum, maximum, false, null, fallback);
        return fallback;
    }
}
