package dev.betterendfield.next;

import android.content.Context;

import org.json.JSONArray;
import org.json.JSONObject;

import java.io.IOException;
import java.io.InputStream;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.ArrayList;
import java.util.Collections;
import java.util.HashMap;
import java.util.List;
import java.util.Map;

final class ModelPresetIndex {
    record Asset(String path, String pathHash, String label) {}

    record Action(
            String id,
            ModelActionNames.Label name,
            String path,
            String pathHash,
            boolean nativeLoop) {
        @Override
        public String toString() {
            return name.title();
        }
    }

    record Character(
            String id,
            String displayName,
            String modelPath,
            String modelPathHash,
            String modelBundleHash,
            Asset sitLoop,
            Asset sitSpecial,
            Asset sitToWalk,
            String defaultActionId,
            List<Action> actions) {
        Action findAction(String actionId) {
            for (Action action : actions) {
                if (action.id().equalsIgnoreCase(actionId)) return action;
            }
            return null;
        }

        @Override
        public String toString() {
            return displayName;
        }
    }

    private final List<Character> characters;
    private final int actionCount;

    private ModelPresetIndex(List<Character> characters, int actionCount) {
        this.characters = characters;
        this.actionCount = actionCount;
    }

    List<Character> characters() {
        return characters;
    }

    int actionCount() {
        return actionCount;
    }

    Character findCharacter(String id) {
        for (Character character : characters) {
            if (character.id().equalsIgnoreCase(id)) return character;
        }
        return null;
    }

    static ModelPresetIndex load(Context context) throws Exception {
        // Read the names and presets from the same installed revision.
        GameResourceStore.ensureBundledCore(context);
        GameResourceStore.Snapshot core = GameResourceStore.resolve(context, "core");
        if (core == null) throw new IOException("Missing Android core resource pack");
        boolean english = AppLanguage.isEnglish();
        JSONObject names = GameResourceStore.json(core.file("model/character-names.json"));
        JSONObject englishNames = english ? englishNames(context, core) : null;
        ModelActionNames terms = new ModelActionNames(context.getAssets().open("model/ActionTerms.tsv"), english);
        JSONObject root = new JSONObject(new String(Files.readAllBytes(
                core.file("model/character-presets.json").toPath()), StandardCharsets.UTF_8));
        if (root.optInt("schemaVersion") != 1) {
            throw new IOException(Text.of("桌面模型预设表版本不受支持"));
        }
        JSONArray encodedCharacters = root.getJSONArray("characters");
        List<Character> characters = new ArrayList<>();
        int actionCount = 0;
        for (int index = 0; index < encodedCharacters.length(); ++index) {
            JSONObject item = encodedCharacters.getJSONObject(index);
            String id = item.getString("id");
            JSONObject model = item.getJSONObject("model");
            JSONArray encodedActions = item.getJSONArray("actions");
            List<Action> actions = new ArrayList<>(encodedActions.length());
            Map<String, Integer> occurrences = new HashMap<>();
            for (int actionIndex = 0; actionIndex < encodedActions.length(); ++actionIndex) {
                JSONObject action = encodedActions.getJSONObject(actionIndex);
                String actionId = action.getString("id");
                actions.add(new Action(
                        actionId,
                        terms.label(action.optString("displayName", ""), actionId, occurrences),
                        action.getString("path"),
                        action.getString("pathHash"),
                        action.optBoolean("nativeLoop", false)));
            }
            actionCount += actions.size();
            String name = names.optString(id, id);
            if (englishNames != null) name = englishNames.optString(id, name);
            characters.add(new Character(
                    id,
                    name,
                    model.getString("path"),
                    model.getString("pathHash"),
                    model.optString("bundleHash", ""),
                    readAsset(item.getJSONObject("sitLoop")),
                    readAsset(item.getJSONObject("sitSpecial")),
                    readAsset(item.getJSONObject("sitToWalk")),
                    item.getString("defaultActionId"),
                    Collections.unmodifiableList(actions)));
        }
        if (characters.isEmpty()) {
            throw new IOException(Text.of("桌面模型预设表为空"));
        }
        return new ModelPresetIndex(Collections.unmodifiableList(characters), actionCount);
    }

    private static Asset readAsset(JSONObject value) throws Exception {
        return new Asset(
                value.getString("path"),
                value.getString("pathHash"),
                value.optString("displayName", ""));
    }

    private static JSONObject englishNames(Context context, GameResourceStore.Snapshot core) {
        String path = "model/character-names-en.json";
        try {
            if (core.manifest().getJSONObject("files").has(path)) {
                return GameResourceStore.json(core.file(path));
            }
            try (InputStream input = context.getAssets().open(path);
                 java.io.BufferedReader reader = new java.io.BufferedReader(
                         new java.io.InputStreamReader(input, StandardCharsets.UTF_8))) {
                StringBuilder text = new StringBuilder();
                String line;
                while ((line = reader.readLine()) != null) text.append(line);
                return new JSONObject(text.toString());
            }
        } catch (Exception ignored) {
            // An older pack without translations can still use the Chinese names.
            return null;
        }
    }
}
