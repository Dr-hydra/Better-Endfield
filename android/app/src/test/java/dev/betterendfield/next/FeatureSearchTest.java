package dev.betterendfield.next;

import java.util.List;
import java.util.Locale;

public final class FeatureSearchTest {
    public static void main(String[] args) {
        int[] visits = {0};
        FeatureSearch ui = new FeatureSearch("界面增强", "隐藏 UID 水印 · 隐藏 HUD", "hide watermark pcui",
                () -> visits[0]++);
        FeatureSearch display = new FeatureSearch("Display enhancements", "Frame rate limit", "帧率 显示增强 fps",
                () -> { throw new AssertionError("Wrong destination"); });
        FeatureSearch camera = new FeatureSearch("Camera", "Field of view", "相机 fov", () -> {});
        FeatureSearch mmd = new FeatureSearch("MMD", "Camera motion", "运镜", () -> {});
        List<FeatureSearch> entries = List.of(ui, display, mmd, camera);
        Locale before = Locale.getDefault();
        try {
            Locale.setDefault(Locale.forLanguageTag("tr-TR"));
            check(entries, "隐藏UID", ui);
            check(entries, "  ＨＩＤＥ　ｕｉＤ  ", ui);
            check(entries, "uid 界面", ui);
            check(entries, "帧率", display);
            check(entries, "frame-rate", display);
            check(entries, "framerate", display);
            check(entries, "CAMERA", camera, mmd);
            check(entries, "增强", ui, display);
            check(entries, "UID fps");
            check(entries, "  ");
            check(entries, "?!?");
            if (visits[0] != 0) throw new AssertionError("Filtering triggered navigation");
            FeatureSearch.find(entries, "UID").get(0).open.run();
            if (visits[0] != 1) throw new AssertionError("Search lost the navigation callback");
        } finally {
            Locale.setDefault(before);
        }
        String[] routes = {"home", "enhancement", "model", "custom_model", "voice", "about"};
        for (int page = 0; page < routes.length; ++page) {
            if (MainPageRoute.resolve(routes[page], null) != page || MainPageRoute.resolve("about", page) != page)
                throw new AssertionError("Launch and restore routes disagreed for " + routes[page]);
        }
        if (MainPageRoute.resolve(null, null) != 0 || MainPageRoute.resolve("third_party_modules", null) != 0 ||
                MainPageRoute.resolve("third_party_modules", 2) != 2 || MainPageRoute.resolve("voice", -1) != 0 ||
                MainPageRoute.resolve("model", routes.length) != 0) throw new AssertionError("Invalid route retained");
        String home = WorkshopLinks.HOST;
        if (!WorkshopLinks.workshop("https", home, null, 443, "/endfield/") ||
                WorkshopLinks.workshop("http", home, null, -1, "/endfield/") ||
                WorkshopLinks.workshop("https", home, "user", 443, "/endfield/") ||
                WorkshopLinks.workshop("https", home, null, 81, "/endfield/") ||
                WorkshopLinks.workshop("https", home + ".example", null, -1, "/endfield/") ||
                WorkshopLinks.workshop("https", home, null, -1, "/unrelated/") ||
                !WorkshopLinks.signIn("https", "github.com", null, -1, "/login", home) ||
                WorkshopLinks.signIn("https", "github.com", null, -1, "/unrelated", home) ||
                !WorkshopLinks.browser("https", "example.com", null) || WorkshopLinks.browser("file", "example.com", null) ||
                WorkshopLinks.browser("https", "example.com", "user")) throw new AssertionError("Workshop link escaped its scope");
        System.out.println("PASS home feature search, page routing and workshop link policy");
    }

    private static void check(List<FeatureSearch> entries, String query, FeatureSearch... expected) {
        if (!FeatureSearch.find(entries, query).equals(List.of(expected)))
            throw new AssertionError("Unexpected results for " + query);
    }
}
