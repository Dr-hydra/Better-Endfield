package dev.betterendfield.next;

import android.content.Context;

import org.json.JSONObject;

import java.io.FileInputStream;
import java.io.IOException;
import java.io.InputStream;

/** Optional artwork, with the same aliases and relative names as the desktop library. */
final class BemCardIcon {
    private BemCardIcon() {}

    static InputStream open(Context context, JSONObject entry) {
        String id = entry.optString("target_id", entry.optString("character_id"));
        if (id.equals("chr_0002_endminm") || id.equals("chr_0003_endminf")) id = "chr_9000_endmin";
        if (!id.matches("[a-zA-Z0-9_]+")) return null;
        String path = (id.startsWith("wpn_") ? "icons/items/" : "icons/avatars/") + id + ".png";
        // The installer has already staged the core. Don't reverify every file for every tile.
        GameResourceStore.Snapshot core = GameResourceStore.resolve(context, "core");
        if (core != null) {
            try {
                if (core.manifest().getJSONObject("files").has(path)) return new FileInputStream(core.file(path));
            } catch (Exception ignored) { /* Incomplete or concurrently replaced pack. */ }
        }
        try { return context.getAssets().open(path); }
        catch (IOException missingArt) { return null; }
    }
}
