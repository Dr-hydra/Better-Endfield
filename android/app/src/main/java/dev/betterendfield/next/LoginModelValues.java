package dev.betterendfield.next;

/** Values shared by the title preset editor and migration of older Android preferences. */
record LoginModelValues(double scale, double start, double end, double fade, boolean invalidScale, boolean invalidLoop) {
    static final LoginModelValues DEFAULT = new LoginModelValues(1, 0.968, 2.3760002, 0.2, false, false);

    static double savedScale(String text) {
        double value = ModuleSettings.parse(text, 1);
        // Android previously accepted up to 20, but the shared model module rejects anything over 10.
        return value >= 0.05 && value <= 20 ? Math.min(10, value) : 1;
    }

    LoginModelValues edit(String size, String first, String last, String duration, boolean crossfade) {
        double nextScale = ModuleSettings.parse(size, Double.NaN);
        double nextStart = ModuleSettings.parse(first, Double.NaN);
        double nextEnd = ModuleSettings.parse(last, Double.NaN);
        double nextFade = ModuleSettings.parse(duration, Double.NaN);
        boolean badScale = !(nextScale >= 0.05 && nextScale <= 10);
        boolean badStart = !(nextStart >= 0 && nextStart <= 30);
        boolean badEnd = !(nextEnd >= 0.05 && nextEnd <= 60);
        boolean badFade = !(nextFade >= 0.01 && nextFade <= 30);
        if (badStart) nextStart = start;
        if (badEnd) nextEnd = end;
        if ((float) nextEnd < (float) nextStart + 0.05f) {
            nextStart = start;
            nextEnd = end;
            badEnd = true;
        }
        if (badFade) nextFade = fade;
        if (crossfade) nextFade = Math.min(nextFade, (nextEnd - nextStart) / 2);
        return new LoginModelValues(badScale ? scale : nextScale, nextStart, nextEnd, nextFade,
                badScale, crossfade && (badStart || badEnd || badFade));
    }
}
