package dev.betterendfield.next;

import android.content.Context;

import org.json.JSONArray;
import org.json.JSONObject;

import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.Collections;
import java.util.List;
import java.util.Map;
import java.util.TreeMap;

final class VoiceCatalogIndex {
    record CharacterChoice(String characterId, String displayName, int languages) {}

    private final List<CharacterChoice> characters;
    private final int catalogCount;

    private VoiceCatalogIndex(List<CharacterChoice> characters, int catalogCount) {
        this.characters = characters;
        this.catalogCount = catalogCount;
    }

    List<CharacterChoice> characters() {
        return characters;
    }

    int catalogCount() {
        return catalogCount;
    }

    boolean hasLanguage(String characterId, int language) {
        for (CharacterChoice choice : characters) {
            if (choice.characterId().equalsIgnoreCase(characterId))
                return (choice.languages() & (1 << language)) != 0;
        }
        return false;
    }

    static VoiceCatalogIndex load(Context context) throws Exception {
        JSONObject names;
        try {
            names = new JSONObject(readAsset(context, "character-names.json"));
        } catch (IOException | org.json.JSONException error) {
            AppLog.w("BetterEndfieldNext.Voice", "Character names unavailable, using IDs", error);
            names = new JSONObject();
        }
        return parse(names, new JSONObject(readAsset(context, "voice-catalog-index.json")));
    }

    static VoiceCatalogIndex parse(JSONObject names, JSONObject root) throws IOException, org.json.JSONException {
        if (!VoiceCatalogRouteDecoder.supports(root.optInt("schemaVersion")) ||
                !"betterendfield-voice-catalog-index".equals(root.optString("kind"))) {
            throw new IOException(Text.of("当前语音索引版本不受支持。"));
        }

        JSONArray catalogs = root.getJSONArray("catalogs");
        Map<String, Integer> coverage = new TreeMap<>();
        for (int index = 0; index < catalogs.length(); ++index) {
            JSONObject catalog = catalogs.optJSONObject(index);
            if (catalog == null) continue;
            String characterId = catalog.optString("characterId", "");
            int language = catalog.optInt("language", -1);
            if (("*".equals(characterId) || characterId.matches("(?i)chr_[a-z0-9_]+")) && language >= 0 && language < 4) {
                coverage.merge(characterId, 1 << language, (left, right) -> left | right);
            }
        }

        List<CharacterChoice> choices = new ArrayList<>();
        for (Map.Entry<String, Integer> entry : coverage.entrySet()) {
            String id = entry.getKey();
            if ("*".equals(id)) continue;
            String name = names.optString(id, "");
            choices.add(new CharacterChoice(id, name.isBlank() ? id : Text.of(name) + "  ·  " + id, entry.getValue()));
        }
        choices.add(new CharacterChoice("*", Text.of("其他角色（默认规则）"), coverage.getOrDefault("*", 0)));
        return new VoiceCatalogIndex(
                Collections.unmodifiableList(choices), catalogs.length());
    }

    private static String readAsset(Context context, String name) throws IOException {
        try (InputStream input = GameResourceStore.openCore(context,name);
             ByteArrayOutputStream output = new ByteArrayOutputStream()) {
            byte[] buffer = new byte[8192];
            int count;
            while ((count = input.read(buffer)) >= 0) {
                output.write(buffer, 0, count);
            }
            return new String(output.toByteArray(), StandardCharsets.UTF_8);
        }
    }
}
