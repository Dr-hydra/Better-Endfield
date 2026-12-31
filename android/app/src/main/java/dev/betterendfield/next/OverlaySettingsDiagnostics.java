package dev.betterendfield.next;

import android.content.Context;

/** Reject arbitrary request and preference content before logging status. */
final class OverlaySettingsDiagnostics {
    private OverlaySettingsDiagnostics() {}
    static void record(Context context, String status) {
        if (context == null || status == null || status.length() > 512
                || !status.matches("[A-Za-z0-9_.= :;,-]*")) return;
        AppLog.d("ui", status);
    }
}
