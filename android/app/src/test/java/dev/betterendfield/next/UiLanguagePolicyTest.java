package dev.betterendfield.next;

public final class UiLanguagePolicyTest {
    public static void main(String[] args) {
        check("zh-CN", "system", "zh");
        check("en", "system", "en");
        check("en", "system", "ja");
        check("en", "system", "ko");
        check("en", "system", "fr");
        check("zh-CN", "zh-CN", "en");
        check("zh-CN", "zh-CN", "ja");
        check("en", "en", "zh");
        check("zh-CN", null, "zh");
        check("en", "invalid", "fr");
        if (!"system".equals(UiLanguagePolicy.normalize(null))) throw new AssertionError();
        if (!"system".equals(UiLanguagePolicy.normalize("invalid"))) throw new AssertionError();
        if (!"en".equals(UiLanguagePolicy.read("zh-CN", () -> "en"))) throw new AssertionError("valid preference lost");
        if (!"en".equals(UiLanguagePolicy.read("en", () -> { throw new ClassCastException(); }))) throw new AssertionError("bad type");
        if (!"system".equals(UiLanguagePolicy.read("system", () -> { throw new IllegalStateException(); }))) throw new AssertionError("offline");
        System.out.println("PASS language preference, locale and read failures");
    }

    private static void check(String expected, String preference, String systemLanguage) {
        String actual = UiLanguagePolicy.resolve(preference, systemLanguage);
        if (!expected.equals(actual)) throw new AssertionError(expected + " != " + actual);
    }
}
