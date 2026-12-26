package dev.betterendfield.next;

import java.util.HashSet;
import java.util.List;
import java.util.Set;

/** The same shuffle is used by launch themes and by each wallpaper collection. */
public final class ThemeShuffleTest {
    public static void main(String[] args) {
        List<String> all = List.of("default", "ba", "endfield", "rhine");
        Set<String> used = new HashSet<>();
        String current = null;
        for (int round = 0; round < 32; round++) {
            Set<String> seen = new HashSet<>();
            for (int n = 0; n < all.size(); n++) {
                // A launcher entry starts from a copy of the persisted set.
                used = new HashSet<>(used);
                String next = ThemeShuffle.next(all, current, used, null);
                if (next.equals(current) || !all.contains(next) || !seen.add(next)) {
                    throw new AssertionError("Unexpected theme " + next + " in round " + round);
                }
                current = next;
            }
            if (!seen.equals(used)) throw new AssertionError("Incomplete round");
        }

        // A newly assigned picture and the last image shown on another theme.
        used.clear();
        used.add("removed");
        String next = ThemeShuffle.next(List.of("a", "b", "c"), "a", used, "b");
        if (!next.equals("c") || used.contains("removed")) throw new AssertionError("Updated pool");
        if (!ThemeShuffle.next(List.of("a"), "a", used, "a").equals("a")) throw new AssertionError("Single");
        if (!ThemeShuffle.next(List.of(), "a", used, null).equals("a")) throw new AssertionError("Empty");
        System.out.println("ThemeShuffleTest passed");
    }
}
