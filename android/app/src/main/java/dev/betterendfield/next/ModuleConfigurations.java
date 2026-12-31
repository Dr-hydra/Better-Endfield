package dev.betterendfield.next;

import java.util.Map;

/**
 * The boot-time module configurations, as the game process sees them.
 *
 * The application and the background preparation worker consume one coherent
 * preference snapshot. Runtime updates use their own framework subscriptions.
 *
 * An empty string means "do not start this module at all", which is how the
 * native runtime keeps an unselected feature out of the game process entirely.
 */
record ModuleConfigurations(
        String voice, String model, String ui, String camera, String actions, String mediaScreen,
        String appearance, String display, String voiceRevision) {
    static ModuleConfigurations read(Map<String, ?> settings) {
        String voice = VoiceCatalogMaterializer.normalizedRules(string(settings, ModuleSettings.VOICE_RULES));
        String revision = VoiceReplacementPackageService.revision(settings);
        if (voice.isEmpty() && !revision.isEmpty()) {
            voice = "__custom_voice_replacements__";
        }
        return new ModuleConfigurations(
                voice,
                string(settings, ModuleSettings.MODEL_CONFIGURATION),
                string(settings, ModuleSettings.UI_CONFIGURATION),
                string(settings, ModuleSettings.CAMERA_CONFIGURATION),
                string(settings, ModuleSettings.ACTIONS_CONFIGURATION),
                string(settings, ModuleSettings.MEDIA_CONFIGURATION),
                string(settings, ModuleSettings.APPEARANCE_CONFIGURATION),
                string(settings, ModuleSettings.DISPLAY_CONFIGURATION), revision);
    }

    boolean none() {
        return voice.isEmpty() && model.isEmpty() && ui.isEmpty()
                && camera.isEmpty() && actions.isEmpty() && mediaScreen.isEmpty()
                && appearance.isEmpty() && display.isEmpty();
    }

    /**
     * The sustained-dash module always drives its loop from the bundled bone-pose
     * banks, so they are materialized whenever that module is configured at all.
     */
    boolean needsActionPoses() {
        return !actions.isEmpty();
    }

    boolean pcMouse() { return enabled(ui, "pc_ui_enabled"); }
    boolean mmdEnabled() { return enabled(camera, "mmd_enabled"); }

    private static boolean enabled(String ini, String key) {
        for (String line : ini.split("\\r?\\n")) {
            if (line.equals(key + "=true") || line.equals(key + "=1")) return true;
        }
        return false;
    }

    String summary() {
        return "voice=" + !voice.isEmpty() + " model=" + !model.isEmpty()
                + " ui=" + !ui.isEmpty() + " camera=" + !camera.isEmpty()
                + " actions=" + !actions.isEmpty() + " media=" + !mediaScreen.isEmpty()
                + " appearance=" + !appearance.isEmpty()
                + " display=" + !display.isEmpty();
    }

    private static String string(Map<String, ?> settings, String key) {
        return settings.get(key) instanceof String value ? value : "";
    }
}
