package dev.betterendfield.next;

import java.util.Locale;

/** The host JVM has no Resources.getSystem(). Keep production language resolution and Text.of(). */
final class AppLanguage {
    static boolean isEnglish() {
        return "en".equals(UiLanguagePolicy.resolve("system", Locale.getDefault().getLanguage()));
    }
}
