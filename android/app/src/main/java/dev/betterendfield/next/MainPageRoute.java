package dev.betterendfield.next;

/** Stable persisted page values shared by app launch, restoration and tab navigation. */
final class MainPageRoute {
    static final int HOME_PAGE = 0, ENHANCEMENT_PAGE = 1, MODEL_PAGE = 2, CUSTOM_MODEL_PAGE = 3,
            VOICE_PAGE = 4, ABOUT_PAGE = 5;

    static int resolve(String requested, Integer restored) {
        if (restored != null) return restored >= HOME_PAGE && restored <= ABOUT_PAGE ? restored : HOME_PAGE;
        return switch (requested == null ? "" : requested) {
            case "enhancement" -> ENHANCEMENT_PAGE;
            case "model" -> MODEL_PAGE;
            case "custom_model" -> CUSTOM_MODEL_PAGE;
            case "voice" -> VOICE_PAGE;
            case "about" -> ABOUT_PAGE;
            default -> HOME_PAGE;
        };
    }

    private MainPageRoute() {}
}
