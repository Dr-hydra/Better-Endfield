package dev.betterendfield.next;

import android.content.Context;
import android.content.SharedPreferences;

/** Apply the local Unity title-screen preference before Unity loads PlayerPrefs. */
final class TitleScreenPreference {
    static final int CUSTOM = -1;
    private static final String GENDER = "character_gender";
    private static final String PREVIOUS = "previous";
    private static final String APPLIED = "applied";

    private TitleScreenPreference() {}

    static void apply(Context game, int selection) {
        SharedPreferences state = game.getSharedPreferences("betterendfieldnext.title", Context.MODE_PRIVATE);
        int last = state.getInt(APPLIED, CUSTOM);
        boolean enabled = selection >= 0 && selection <= 2;
        if (!enabled && last == CUSTOM) return;

        SharedPreferences prefs = game.getSharedPreferences(
                game.getPackageName() + ".v2.playerprefs", Context.MODE_PRIVATE);
        int current = prefs.getInt(GENDER, CUSTOM);
        // Android can stop a process without an exit callback. Restore our last
        // edit at the next launch only if login hasn't replaced the cached value.
        int previous = last != CUSTOM && current == last ? state.getInt(PREVIOUS, CUSTOM) : current;
        int next = enabled ? selection : previous;
        if (next != previous && !state.edit().putInt(PREVIOUS, previous).putInt(APPLIED, next).commit()) {
            return;
        }
        if (next != current) {
            SharedPreferences.Editor edit = prefs.edit();
            if (next == CUSTOM) edit.remove(GENDER);
            else edit.putInt(GENDER, next);
            if (!edit.commit()) return;
        }
        if (next == previous && last != CUSTOM) state.edit().remove(PREVIOUS).remove(APPLIED).apply();
    }
}
