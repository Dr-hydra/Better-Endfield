package dev.betterendfield.next;

/** Stable identifiers shared by the launcher, artwork library and preview. */
public enum UiSkin {
    DEFAULT("default", R.string.skin_default, R.style.AppTheme),
    BA("ba", R.string.skin_ba, R.style.SkinBlueArchive),
    ENDFIELD("endfield", R.string.skin_endfield, R.style.SkinEndfield),
    RHINE("rhine", R.string.skin_rhine, R.style.SkinRhine);

    public final String key;
    public final int label;
    final int style;

    UiSkin(String key, int label, int style) {
        this.key = key;
        this.label = label;
        this.style = style;
    }

    static UiSkin from(String key) {
        for (UiSkin skin : values()) if (skin.key.equals(key)) return skin;
        return DEFAULT;
    }
}
