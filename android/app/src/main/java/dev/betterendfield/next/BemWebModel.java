package dev.betterendfield.next;

import org.json.JSONArray;
import org.json.JSONObject;

import java.io.IOException;
import java.util.Iterator;
import java.util.LinkedHashMap;
import java.util.Map;

/** SDK v1 projection of an installed model. The document cannot supply a generation or enabled flag. */
final class BemWebModel {
    private static final String APPEARANCE = "appearance";

    private BemWebModel() {}

    private static LinkedHashMap<String, String> options(JSONObject entry) throws Exception {
        if (BemOptions.usesOptions(entry)) {
            return BemOptions.parse(entry, entry.optString("selected_options", entry.getString("default_options")));
        }
        LinkedHashMap<String, String> result = new LinkedHashMap<>();
        result.put(APPEARANCE, BemOptions.appearance(entry,
                entry.optString("selected_appearance", entry.getString("default_appearance"))));
        return result;
    }

    private static LinkedHashMap<String, Integer> parameters(JSONObject entry) throws Exception {
        return BemParameters.parse(entry,
                entry.optString("selected_parameters", entry.optString("default_parameters", "")));
    }

    private static JSONObject label(String id, String name) throws Exception {
        return new JSONObject().put("id", id).put("name", name);
    }

    static JSONObject snapshot(JSONObject entry, JSONObject metadata, String appearanceLabel) throws Exception {
        JSONArray declared = metadata.optJSONArray("required_capabilities"), required = new JSONArray();
        if (declared != null) for (int i = 0; i < declared.length(); i++)
            if (declared.opt(i) instanceof String) required.put(declared.opt(i));
        JSONObject info = new JSONObject().put("name", entry.getString("name"))
                .put("author", metadata.optString("author")).put("version", metadata.optString("version"))
                .put("targetId", BemOptions.targetId(entry)).put("targetKind", BemOptions.targetKind(entry))
                .put("formatVersion", entry.optInt("bem_major", 1) + "." + entry.optInt("bem_minor", 0))
                .put("platform", "android-arm64").put("requiredCapabilities", required)
                .put("hostCapabilities", new JSONObject().put("options", true).put("parameters", true)
                        .put("liveDrivers", false));
        Map<String, String> selected = options(entry);
        JSONArray groups = new JSONArray(), parameters = new JSONArray();
        JSONArray visible = new JSONArray(), visibleParameters = new JSONArray();
        JSONObject available = new JSONObject();
        if (!BemOptions.usesOptions(entry)) {
            JSONArray source = entry.getJSONArray("appearances"), choices = new JSONArray();
            JSONObject names = metadata.optJSONObject("appearance_names");
            for (int i = 0; i < source.length(); i++) {
                String id = source.getString(i);
                choices.put(label(id, names == null ? id : names.optString(id, id)));
            }
            groups.put(label(APPEARANCE, appearanceLabel).put("choices", choices));
            visible.put(APPEARANCE);
            available.put(APPEARANCE, new JSONArray(source.toString()));
        } else {
            Map<String, String> active = BemOptions.effective(entry, selected);
            JSONArray source = entry.getJSONArray("option_groups");
            for (int i = 0; i < source.length(); i++) {
                JSONObject group = source.getJSONObject(i);
                String id = group.getString("id");
                boolean shown = active.containsKey(id);
                if (shown) visible.put(id);
                JSONArray items = group.getJSONArray("choices"), choices = new JSONArray(), allowed = new JSONArray();
                Map<String, String> candidate = new LinkedHashMap<>(selected);
                for (int n = 0; n < items.length(); n++) {
                    JSONObject choice = items.getJSONObject(n);
                    String key = choice.getString("id");
                    choices.put(label(key, choice.optString("name", key)));
                    candidate.put(id, key);
                    if (shown && BemOptions.valid(entry, candidate)) allowed.put(key);
                }
                groups.put(label(id, group.optString("name", id)).put("choices", choices));
                available.put(id, allowed);
            }
            JSONArray sliders = BemParameters.groups(entry);
            for (int i = 0; i < sliders.length(); i++) {
                JSONObject slider = sliders.getJSONObject(i);
                String id = slider.getString("id");
                if (BemOptions.test(slider.opt("available_when"), active)) visibleParameters.put(id);
                JSONObject schema = label(id, slider.getString("name"));
                for (String field : new String[]{"min", "max", "step", "default", "neutral"})
                    schema.put(field, BemParameters.tick(slider, field));
                parameters.put(schema);
            }
        }
        JSONObject schema = new JSONObject().put("groups", groups).put("parameters", parameters);
        // The manager edits durable settings. Only the running game owns playback.
        JSONObject state = new JSONObject().put("enabled", entry.optBoolean("enabled", true))
                .put("options", new JSONObject(selected)).put("parameters", new JSONObject(parameters(entry)))
                .put("availableGroups", visible).put("availableParameters", visibleParameters)
                .put("availableChoices", available).put("drivers", new JSONArray());
        return new JSONObject().put("info", info).put("schema", schema).put("state", state);
    }

    private static void require(boolean valid) throws IOException {
        if (!valid) throw new IOException("Invalid selection or save failed");
    }

    /** Form one installer edit from the latest index and validate the final combination, not each intermediate step. */
    static JSONObject change(JSONObject entry, String method, JSONObject patch) throws Exception {
        JSONObject result = new JSONObject().put("generation", entry.getString("generation"));
        boolean optionsMode = BemOptions.usesOptions(entry);
        if ("reset".equals(method)) {
            require(patch.length() == 0);
            if (!optionsMode) return result.put(APPEARANCE, entry.getString("default_appearance"));
            if (BemOptions.supportsParameters(entry)) result.put("parameters", entry.optString("default_parameters", ""));
            return result.put("options", entry.getString("default_options"));
        }
        require("apply".equals(method));
        JSONObject changes = patch.has("options") ? patch.getJSONObject("options") : new JSONObject();
        JSONObject ticks = patch.has("parameters") ? patch.getJSONObject("parameters") : new JSONObject();
        require(patch.length() == (patch.has("options") ? 1 : 0) + (patch.has("parameters") ? 1 : 0));
        require(changes.length() + ticks.length() > 0);
        if (!optionsMode) {
            require(ticks.length() == 0 && changes.length() == 1 && changes.get(APPEARANCE) instanceof String);
            return result.put(APPEARANCE, BemOptions.appearance(entry, changes.getString(APPEARANCE)));
        }
        Map<String, String> values = options(entry);
        for (Iterator<String> keys = changes.keys(); keys.hasNext();) {
            String id = keys.next();
            require(values.containsKey(id) && changes.get(id) instanceof String);
            String value = changes.getString(id);
            BemOptions.requireToken(value);
            values.put(id, value);
        }
        if (changes.length() > 0) {
            String encoded = BemOptions.encode(values);
            values = BemOptions.parse(entry, encoded);
            Map<String, String> active = BemOptions.effective(entry, values);
            for (Iterator<String> keys = changes.keys(); keys.hasNext();) require(active.containsKey(keys.next()));
            result.put("options", encoded);
        }
        if (ticks.length() > 0) {
            Map<String, Integer> saved = parameters(entry);
            JSONArray sliders = BemParameters.groups(entry);
            int applied = 0;
            for (int i = 0; i < sliders.length(); i++) {
                JSONObject slider = sliders.getJSONObject(i);
                String id = slider.getString("id");
                if (!ticks.has(id)) continue;
                int value = BemParameters.tick(ticks, id);
                require(BemParameters.available(entry, slider, values) && BemParameters.accepts(slider, value));
                saved.put(id, value);
                applied++;
            }
            require(applied == ticks.length());
            result.put("parameters", BemParameters.encode(saved));
        }
        return result;
    }
}
