package dev.betterendfield.next;

import android.content.SharedPreferences;

/**
 * The boot-time module configurations, as the game process sees them.
 *
 * The settings Activity writes each string once, when the user changes something;
 * the injected side only reads. Keeping them in one value means both framework
 * adapters read the same keys and {@link RuntimeBootstrap} does not grow a
 * parameter per module.
 *
 * An empty string means "do not start this module at all", which is how the
 * native runtime keeps an unselected feature out of the game process entirely.
 */
record ModuleConfigurations(
        String voice, String model, String ui, String camera, String actions, String mediaScreen,
        String appearance, String display) {
    ModuleConfigurations(String voice, String model, String ui, String camera, String actions) {
        this(voice, model, ui, camera, actions, "", "", "");
    }

    ModuleConfigurations(String voice, String model, String ui, String camera, String actions,
            String mediaScreen) {
        this(voice, model, ui, camera, actions, mediaScreen, "", "");
    }

    static ModuleConfigurations read(SharedPreferences settings) {
        String voice = string(settings, ModuleSettings.VOICE_RULES);
        String packs = settings.getString("voice_replacement_packs", "");
        if (voice.isEmpty() && packs != null && !packs.isEmpty()) {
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
                string(settings, ModuleSettings.DISPLAY_CONFIGURATION));
    }

    static ModuleConfigurations empty() {
        return new ModuleConfigurations("", "", "", "", "", "", "", "");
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

    String summary() {
        return "voice=" + !voice.isEmpty() + " model=" + !model.isEmpty()
                + " ui=" + !ui.isEmpty() + " camera=" + !camera.isEmpty()
                + " actions=" + !actions.isEmpty() + " media=" + !mediaScreen.isEmpty()
                + " appearance=" + !appearance.isEmpty()
                + " display=" + !display.isEmpty();
    }

    private static String string(SharedPreferences settings, String key) {
        String value = settings.getString(key, "");
        return value == null ? "" : value;
    }
}
