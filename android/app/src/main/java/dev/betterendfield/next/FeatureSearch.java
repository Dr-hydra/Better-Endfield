package dev.betterendfield.next;

import java.text.Normalizer;
import java.util.ArrayList;
import java.util.List;
import java.util.Locale;
import java.util.regex.Pattern;

/** A local destination. Only the localized title and detail are displayed. */
public final class FeatureSearch {
    private static final Pattern SEPARATORS = Pattern.compile("[^\\p{L}\\p{N}]+");
    public final String title;
    public final String detail;
    public final Runnable open;
    private final String name;
    private final String terms;

    FeatureSearch(String title, String detail, String aliases, Runnable open) {
        this.title = title;
        this.detail = detail;
        this.open = open;
        name = normalize(title);
        String hints = normalize(detail);
        terms = name + " " + hints + " " + normalize(aliases)
                + " " + name.replace(" ", "") + " " + hints.replace(" ", "");
    }

    private static String normalize(String text) {
        String folded = Normalizer.normalize(text, Normalizer.Form.NFKC).toLowerCase(Locale.ROOT);
        return SEPARATORS.matcher(folded).replaceAll(" ").trim();
    }

    public static List<FeatureSearch> find(List<FeatureSearch> entries, String query) {
        String normalized = normalize(query);
        if (normalized.isEmpty()) return List.of();
        String[] words = normalized.split(" ");
        List<FeatureSearch> titles = new ArrayList<>();
        List<FeatureSearch> related = new ArrayList<>();
        for (FeatureSearch entry : entries) {
            if (entry.name.contains(normalized)) {
                titles.add(entry);
            } else if (containsAll(entry.terms, words)) {
                related.add(entry);
            }
        }
        titles.addAll(related);
        return titles;
    }

    private static boolean containsAll(String terms, String[] words) {
        for (String word : words) {
            if (!terms.contains(word)) return false;
        }
        return true;
    }
}
