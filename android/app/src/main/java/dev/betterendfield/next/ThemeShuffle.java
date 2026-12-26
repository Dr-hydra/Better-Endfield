package dev.betterendfield.next;

import java.util.ArrayList;
import java.util.List;
import java.util.Set;
import java.util.concurrent.ThreadLocalRandom;

/** A round consumes each eligible key once, including the last manual choice. */
public final class ThemeShuffle {
    private ThemeShuffle() {}

    public static String next(List<String> pool, String previous, Set<String> used, String avoid) {
        if (pool.isEmpty()) return previous;
        used.retainAll(pool);
        if (previous != null && pool.contains(previous)) used.add(previous);
        List<String> choices = new ArrayList<>(pool);
        choices.removeAll(used);
        if (choices.isEmpty()) {
            used.clear();
            choices.addAll(pool);
            if (choices.size() > 1) choices.remove(previous);
        }
        if (choices.size() > 1) choices.remove(avoid);
        String selected = choices.get(ThreadLocalRandom.current().nextInt(choices.size()));
        used.add(selected);
        return selected;
    }
}
