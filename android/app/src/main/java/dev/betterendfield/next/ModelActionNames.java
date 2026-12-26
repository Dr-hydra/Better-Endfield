package dev.betterendfield.next;

import java.io.BufferedReader;
import java.io.IOException;
import java.io.InputStream;
import java.io.InputStreamReader;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.HashMap;
import java.util.Locale;
import java.util.Map;
import java.util.regex.Pattern;

/** Same clip grammar and bilingual terms as WPF's ActionNames. IDs stay in the preset. */
final class ModelActionNames {
    record Label(String title, String clip) {
        Label(String title) { this(title, ""); }

        boolean matches(String[] words) {
            for (String word : words) {
                if (!inOrder(word, title) && !inOrder(word, clip)) return false;
            }
            return true;
        }

        private static boolean inOrder(String word, String text) {
            int at = 0;
            for (int i = 0; i < text.length() && at < word.length(); i++) {
                if (Character.toLowerCase(text.charAt(i)) == Character.toLowerCase(word.charAt(at))) at++;
            }
            return at == word.length();
        }
    }

    private static final Pattern SUFFIX = Pattern.compile("(?i)(?:\\.fbx|@0x[0-9a-f]+)$");
    private static final Pattern ACTOR = Pattern.compile("^[as]_actor_[^_]+_");
    private final Map<String, String> terms = new HashMap<>();
    private final Map<String, String> titles = new HashMap<>();

    ModelActionNames(InputStream source, boolean english) throws IOException {
        try (BufferedReader input = new BufferedReader(new InputStreamReader(source, StandardCharsets.UTF_8))) {
            String line;
            while ((line = input.readLine()) != null) {
                String[] columns = line.split("\t", -1);
                if (columns.length == 3) terms.put(columns[0].toLowerCase(Locale.ROOT), columns[english ? 2 : 1]);
            }
        }
    }

    Label label(String display, String id, Map<String, Integer> occurrences) {
        String raw = display == null || display.trim().isEmpty() ? id : display;
        int marker = raw.lastIndexOf("##");
        if (marker >= 0) raw = raw.substring(marker + 2);
        int slash = Math.max(raw.lastIndexOf('/'), raw.lastIndexOf('\\'));
        String clip = SUFFIX.matcher(raw.substring(slash + 1)).replaceFirst("");
        String body = ACTOR.matcher(clip.toLowerCase(Locale.ROOT)).replaceFirst("");
        String title = titles.computeIfAbsent(body, this::infer);
        int n = occurrences.merge(title.toLowerCase(Locale.ROOT), 1, Integer::sum);
        return new Label(n == 1 ? title : title + " (" + n + ")", clip);
    }

    private String infer(String body) {
        String[] parts = body.split("_+");
        ArrayList<String> labels = new ArrayList<>();
        int first = parts.length > 0 && parts[0].isEmpty() ? 1 : 0;
        for (int i = first; i < parts.length; i++) {
            String word = parts[i];
            switch (word) {
                case "dialog", "single", "singles", "state", "virtual", "derived", "customized" -> { continue; }
            }
            if (i == first && i + 1 < parts.length && (word.equals("battle") || word.equals("interact"))) {
                String next = parts[i + 1];
                if (!next.equals("loop") && !next.equals("start") && !next.equals("end")
                        && !terms.containsKey(word + "_" + next)) continue;
            }

            // Prefer the longest known phrase, then keep any numbered variant.
            for (int count = Math.min(3, parts.length - i); count >= 2; count--) {
                String phrase = word + "_" + parts[i + 1] + (count == 3 ? "_" + parts[i + 2] : "");
                if (!terms.containsKey(phrase)) continue;
                word = phrase;
                i += count - 1;
                break;
            }
            int end = word.length();
            while (end > 0 && word.charAt(end - 1) >= '0' && word.charAt(end - 1) <= '9') end--;
            if (end == 0 && !labels.isEmpty()) {
                int last = labels.size() - 1;
                labels.set(last, labels.get(last) + " " + word);
            } else {
                String key = word.substring(0, end);
                String title = terms.get(key);
                if (title == null) title = key.isEmpty() ? "" : Character.toTitleCase(key.charAt(0)) + key.substring(1);
                labels.add(end == word.length() ? title : title + " " + word.substring(end));
            }
        }
        return labels.isEmpty() ? terms.get("action") : String.join(" · ", labels);
    }
}
