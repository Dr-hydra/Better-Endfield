package dev.betterendfield.next;
import android.content.Context;
import org.json.JSONArray;
import org.json.JSONObject;
import java.io.*;
import java.nio.file.*;
import java.util.*;

/** Production cache preparation with a synthetic remote file provider. */
public final class MediaScreenFilesTest {
    static final String NAME = "media-01234567-89ab-cdef-0123-456789abcdef.png";
    static int opens;
    static void check(boolean value, String message) { if (!value) throw new AssertionError(message); }
    static String manifest(String name, long bytes) {
        return new JSONArray().put(new JSONObject().put("remote", name).put("bytes", bytes)).toString();
    }
    static void prepare(Context context, String token, String index, byte[] remote) {
        MediaScreenFiles.prepare(context, "enabled=true\nsource=image\nsource_path=" + token + "\n",
            index, name -> { opens++; return new ByteArrayInputStream(remote); }, message -> {});
    }
    public static void main(String[] args) throws Exception {
        check(args.length == 1, "fixture root required");
        File files = new File(args[0], UUID.randomUUID().toString());
        check(files.mkdirs(), "fixture directory"); Context context = new Context(files);
        byte[] bytes = {1,2,3,4};
        prepare(context, "@" + NAME, manifest(NAME, 4), bytes);
        File cached = new File(files, "betterendfieldnext/media/" + NAME);
        check(MediaScreenFiles.configuration.contains("source_path=" + cached.getAbsolutePath()) && cached.length() == 4, "game-private path rewrite/copy");
        prepare(context, "@" + NAME, manifest(NAME, 4), bytes);
        check(opens == 1, "immutable cache must not repeat transfers");
        prepare(context, "@" + NAME, manifest(NAME, 5), bytes);
        check(MediaScreenFiles.configuration.isEmpty() && cached.length() == 4 && !new File(cached + ".tmp").exists(), "truncated transfer published or damaged old cache");
        prepare(context, "@" + NAME, manifest(NAME, 3), bytes);
        check(MediaScreenFiles.configuration.isEmpty() && cached.length() == 4, "oversized transfer published");
        for (String token : new String[]{"@../outside.png", "@media-------------------------------------.png", "C:/outside.png", "@media-11111111-1111-1111-1111-111111111111.png"}) {
            prepare(context, token, manifest(NAME, 4), bytes); check(MediaScreenFiles.configuration.isEmpty(), "invalid token accepted");
        }
        prepare(context, "@" + NAME, manifest(NAME, 33L * 1024 * 1024), bytes);
        check(MediaScreenFiles.configuration.isEmpty(), "image cache size bound ignored");
        String duplicate = new JSONArray().put(new JSONObject().put("remote", NAME).put("bytes", 4))
            .put(new JSONObject().put("remote", NAME).put("bytes", 4)).toString();
        prepare(context, "@" + NAME, duplicate, bytes); check(MediaScreenFiles.configuration.isEmpty(), "duplicate manifest accepted");
        JSONArray boundary = new JSONArray(manifest(NAME, 4));
        for (int i = 1; i < 256; ++i)
            boundary.put(new JSONObject().put("remote", "media-" + new UUID(0, i) + ".jpg").put("bytes", 4));
        prepare(context, "@" + NAME, boundary.toString(), bytes);
        check(!MediaScreenFiles.configuration.isEmpty(), "256 distinct entries rejected");
        boundary.put(new JSONObject().put("remote", "media-" + new UUID(0, 256) + ".png").put("bytes", 4));
        prepare(context, "@" + NAME, boundary.toString(), bytes);
        check(MediaScreenFiles.configuration.isEmpty(), "257 distinct entries accepted");
        var empty = new MediaScreenFiles.Selection("", "", "");
        JSONArray current = new JSONArray();
        for (int i = 0; i < 300; ++i) {
            var next = MediaScreenFiles.replacement(current, empty, 1);
            check(next.obsolete().size() == (i == 0 ? 0 : 1), "replacement orphaned old import");
            current = next.manifest().put(new JSONObject().put("remote", "media-" + new UUID(0, i) + ".png").put("bytes", 4));
        }
        check(current.length() == 1, "lifetime import count leaked into playback budget");
        try {MediaScreenFiles.replacement(current, empty, 257); throw new AssertionError("oversized batch accepted");}
        catch (IOException expected) {}
        String video = "media-" + new UUID(0, 7) + ".mp4";
        File unmanaged = new File(cached.getParentFile(), "notes.txt");
        Files.writeString(unmanaged.toPath(), "keep");
        prepare(context, "@media-" + new UUID(0, 8) + ".jpg", manifest(NAME, 4), bytes);
        check(cached.isFile(), "failed switch removed the previous active cache");
        JSONArray damaged = new JSONArray(manifest(video, 4)).put("not an entry")
                .put(new JSONObject().put("remote", "../outside.png").put("bytes", 4))
                .put(new JSONObject().put("remote", "media-" + new UUID(0, 9) + ".jpg").put("bytes", 0));
        MediaScreenFiles.prepare(context, "enabled=true\nsource=video\nsource_path=@" + video + "\n",
                damaged.toString(), name -> {check(name.equals(video), "invalid metadata opened"); return new ByteArrayInputStream(bytes);}, message -> {});
        check(MediaScreenFiles.configuration.contains(video) && cached.exists() && MediaScreenFiles.issue == MediaScreenFiles.Issue.NONE,
                "bad inactive metadata blocked video, flagged the active source or pruned cache");
        String ambiguous = new JSONArray(manifest(NAME, 0)).put(new JSONObject().put("remote", NAME).put("bytes", 4)).toString();
        prepare(context, "@" + NAME, ambiguous, bytes);
        check(MediaScreenFiles.configuration.isEmpty() && cached.exists(), "invalid first copy of active duplicate was ignored");
        MediaScreenFiles.prepare(context, "enabled=true\nsource=video\nsource_path=@" + video + "\nimage_paths=@" + NAME + "\n",
                manifest(video, 4), name -> {check(name.equals(video), "inactive slides opened"); return new ByteArrayInputStream(bytes);}, message -> {});
        check(MediaScreenFiles.configuration.contains(video) && !MediaScreenFiles.configuration.contains(NAME), "missing slides blocked video");
        check(!cached.exists() && unmanaged.isFile(), "retired cache leaked or unrelated data was deleted");
        prepare(context, "@" + video, manifest(video, 4), bytes);
        check(MediaScreenFiles.configuration.isEmpty(), "video accepted as a still");
        byte[] png={(byte)137,80,78,71,13,10,26,10};
        check(MediaScreenFiles.extension(png,png.length,false).equals(".png"), "signature rejected without MIME");
        try {MediaScreenFiles.extension(bytes,bytes.length,false); throw new AssertionError("spoofed image accepted");}
        catch(IOException expected) {}
        String second = "media-11111111-1111-1111-1111-111111111111.jpg";
        String two = new JSONArray().put(new JSONObject().put("remote", NAME).put("bytes", 4))
            .put(new JSONObject().put("remote", second).put("bytes", 4)).toString();
        MediaScreenFiles.prepare(context, "enabled=true\nsource=slideshow\nsource_path=\nimage_paths=@" + NAME + "|@" + second + "\n",
            two, name -> new ByteArrayInputStream(bytes), message -> {});
        check(MediaScreenFiles.configuration.contains("image_paths=" + cached.getAbsolutePath() + "|") &&
            !MediaScreenFiles.configuration.contains("@media-"), "slideshow token rewrite");
        String badSlide = "media-" + new UUID(0, 10) + ".jpg";
        String stale = "media-" + new UUID(0, 11) + ".jpg";
        Path previous = Files.write(cached.toPath().resolveSibling(stale), bytes);
        String three = new JSONArray(two).put(new JSONObject().put("remote", badSlide).put("bytes", 4)).toString();
        MediaScreenFiles.prepare(context, "enabled=true\nsource=slideshow\nimage_paths=@" + NAME + "|@" + badSlide + "|@../escape.jpg|@" + second + "\n",
                three, name -> {check(name.equals(badSlide), "invalid slide read"); throw new IOException("offline");}, message -> {});
        check(MediaScreenFiles.configuration.contains("image_paths=" + cached.getAbsolutePath() + "|"
                + new File(cached.getParentFile(), second).getAbsolutePath() + "\n") && Files.exists(previous),
                "bad slide lost healthy siblings, changed order or pruned the previous selection");
        check(MediaScreenFiles.issue == MediaScreenFiles.Issue.PARTIAL_SLIDES, "partial slideshow looked complete");
        MediaScreenFiles.prepare(context, "enabled=true\nsource=slideshow\nimage_paths=@" + badSlide + "\n",
                three, name -> new ByteArrayInputStream(new byte[2]), message -> {});
        check(MediaScreenFiles.configuration.isEmpty() && Files.exists(previous) && MediaScreenFiles.issue == MediaScreenFiles.Issue.UNAVAILABLE,
                "all bad slides published, missing error or pruned cache");
        MediaScreenFiles.prepare(context, "enabled=true\nsource=video\nsource_path=\n", "[]",
                name -> {throw new AssertionError("empty source opened files");}, message -> {});
        check(MediaScreenFiles.configuration.isEmpty() && MediaScreenFiles.issue == MediaScreenFiles.Issue.NO_SELECTION,
                "empty video selection indistinguishable from unreadable files");
        MediaScreenFiles.prepare(context, "enabled=false\nsource=video\n", manifest(video, 4),
                name -> {throw new AssertionError("disabled configuration opened files");}, message -> {});
        check(MediaScreenFiles.configuration.isEmpty() && MediaScreenFiles.issue == MediaScreenFiles.Issue.NONE,
                "disabled INI left a configuration or stale error");
        MediaScreenFiles.prepare(context, "", "malformed", name -> { throw new AssertionError("disabled configuration opened files"); }, message -> {});
        check(MediaScreenFiles.configuration.isEmpty(), "disabled preparation kept stale configuration");
        Path link = new File(files, "betterendfieldnext/media/" + second + ".tmp").toPath();
        try {
            Files.createSymbolicLink(link, cached.toPath());
            prepare(context, "@" + second, manifest(second, 5), bytes);
            check(MediaScreenFiles.configuration.isEmpty() && Files.isSymbolicLink(link), "symlink cache entry followed");
        } catch (FileSystemException | UnsupportedOperationException unavailable) { System.out.println("SKIP symlink creation: host permission/filesystem"); }
        System.out.println("PASS Android media: private-path copy, cache reuse, limits, atomic failure, inactive metadata, partial slides and cleanup");
    }
}
