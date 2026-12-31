package dev.betterendfield.next;

import java.util.LinkedHashMap;
import java.util.Locale;
import java.util.Map;
import java.util.Set;
import java.util.regex.Pattern;

/** One preference, published as one snapshot to the game and its native runtime. */
final class LogSettings {
    static final String KEY = "logging";
    static final int OFF = 0, ERROR = 1, WARN = 2, INFO = 3, DEBUG = 4, TRACE = 5;
    static final String[] LEVELS = {"off", "error", "warn", "info", "debug", "trace"};
    static final String[] MODULES = {"manager", "host", "hooks", "model", "custom_model", "voice",
            "camera", "media_screen", "ui", "actions", "weapon_appearance", "display"};
    private static final Set<String> MODULE_IDS = Set.of(MODULES);
    final int level;
    final Map<String, Integer> modules;
    final long clearBefore;

    private LogSettings(int level, Map<String, Integer> modules, long clearBefore) {
        this.level = level;
        this.modules = java.util.Collections.unmodifiableMap(modules);
        this.clearBefore = clearBefore;
    }

    static LogSettings parse(String text) {
        int global = INFO;
        long clear = 0;
        Map<String, Integer> modules = new LinkedHashMap<>();
        for (String line : (text == null ? "" : text).split("\n")) {
            int equals = line.indexOf('=');
            if (equals <= 0) continue;
            String key = line.substring(0, equals).trim();
            String value = line.substring(equals + 1).trim().toLowerCase(Locale.ROOT);
            if ("clear_before".equals(key)) {
                try {
                    long time = Long.parseLong(value);
                    if (time > 0 && time <= System.currentTimeMillis() + 60000) clear = time;
                } catch (NumberFormatException ignored) {}
                continue;
            }
            int selected = java.util.Arrays.asList(LEVELS).indexOf(value);
            if (selected < 0) continue;
            if ("level".equals(key)) global = selected;
            else if (key.startsWith("module.") && MODULE_IDS.contains(key.substring(7)))
                modules.put(key.substring(7), selected);
        }
        return new LogSettings(global, modules, clear);
    }

    int effective(String module) { return modules.getOrDefault(module, level); }
    boolean enabled(String module, int severity) { return severity > OFF && severity <= effective(module); }

    LogSettings change(String module, int selected) {
        if (selected > TRACE || selected < -1) return this;
        if (module == null) return selected < 0 ? this : new LogSettings(selected, modules, clearBefore);
        if (!MODULE_IDS.contains(module)) return this;
        Map<String, Integer> next = new LinkedHashMap<>(modules);
        if (selected < 0) next.remove(module); else next.put(module, selected);
        return new LogSettings(level, next, clearBefore);
    }
    LogSettings cleared() { return new LogSettings(level, modules, System.currentTimeMillis()); }
    String encode() {
        StringBuilder output = new StringBuilder("level=").append(LEVELS[level]).append('\n');
        modules.forEach((module, value) -> output.append("module.").append(module).append('=').append(LEVELS[value]).append('\n'));
        if (clearBefore > 0) output.append("clear_before=").append(clearBefore).append('\n');
        return output.toString();
    }

    private static final Pattern HEADERS = Pattern.compile(
            "(?i)(\\b(?:authorization|(?:set-)?cookie)\\b[\"']?[ \\t]*[:=][ \\t]*)[^\\r\\n]*"
            + "|(\\bbearer[ \\t]+)[^\\s&,;\"']+|([\\\\/]Users[\\\\/]|/home/)[^\\\\/\\r\\n]+");
    private static final Pattern FIELDS = Pattern.compile(
            "(?i)(\\b(?:[\\w-]*token|password|passwd|secret|account(?:[_-]?id)?|uid|user[_-]?id|username|phone|email|session_?id|auth(?:key)?|api[_-]?key|access_key|ticket|signature|sign)\\b[\"']?[ \\t]*[:=][ \\t]*)"
            + "(?:\"(?:\\\\.|[^\"\\\\\\r\\n])*+\"|'(?:\\\\.|[^'\\\\\\r\\n])*+'|[^\\s&,;}\\]]+)");
    static String redact(String text) {
        if (text == null) return "";
        return FIELDS.matcher(HEADERS.matcher(text).replaceAll("$1$2$3********")).replaceAll("$1********");
    }
}
