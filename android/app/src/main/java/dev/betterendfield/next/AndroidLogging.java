package dev.betterendfield.next;

import android.content.Context;
import android.content.SharedPreferences;
import android.util.Log;

/** Keep the remote listener strongly reachable. Some framework connections
 * replace the preference object on resume, so rebind when that happens. */
final class AndroidLogging {
    private static SharedPreferences observed;
    private static String applied = "";
    private static final SharedPreferences.OnSharedPreferenceChangeListener listener = (prefs, key) -> {
        if (key == null || LogSettings.KEY.equals(key)) update(prefs);
    };
    private AndroidLogging() {}

    static synchronized void start(Context context, SharedPreferences prefs, boolean game) {
        try {
            applied = prefs.getString(LogSettings.KEY, "");
            AppLog.start(context.getCacheDir(), game, applied, android.os.Process::myTid,
                    (priority, line) -> Log.println(priority, "BetterEndfieldNext", line));
            if (game) observe(prefs);
        } catch (RuntimeException ignored) { /* A log directory cannot block startup. */ }
    }

    static synchronized void observe(SharedPreferences prefs) {
        if (prefs == null) return;
        if (prefs != observed) {
            try {
                if (observed != null) observed.unregisterOnSharedPreferenceChangeListener(listener);
                prefs.registerOnSharedPreferenceChangeListener(listener);
                observed = prefs;
            } catch (RuntimeException unsupported) { /* Refresh from the next live snapshot. */ }
        }
        update(prefs);
    }

    private static synchronized void update(SharedPreferences prefs) {
        try {
            String current = prefs.getString(LogSettings.KEY, "");
            if (current.equals(applied)) return;
            AppLog.configure(current);
            if (RuntimeBootstrap.loaded()) NativeCommandBridge.updateLogging(current);
            applied = current;
        } catch (RuntimeException | LinkageError unavailable) { /* Retry on the next snapshot. */ }
    }
}
