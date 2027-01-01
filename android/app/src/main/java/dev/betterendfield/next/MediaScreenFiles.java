package dev.betterendfield.next;

import android.content.Context;
import org.json.JSONArray;
import org.json.JSONObject;
import java.io.File;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.io.IOException;
import java.nio.file.Files;
import java.nio.file.StandardCopyOption;
import java.util.*;
import java.util.function.Consumer;

/** Immutable imported files are copied into the game's own private directory. */
final class MediaScreenFiles {
    static final String INDEX = "media_screen_files";
    static final int LIMIT = 256;
    static volatile String configuration = "";
    enum Issue { NONE, NO_SELECTION, UNAVAILABLE, PARTIAL_SLIDES }
    static volatile Issue issue = Issue.NONE;
    static boolean valid(String name) { return name != null && name.matches("media-[a-f0-9]{8}-[a-f0-9]{4}-[a-f0-9]{4}-[a-f0-9]{4}-[a-f0-9]{12}\\.(png|jpg|mp4)"); }
    record Selection(String image, String slides, String video) {
        static Selection from(Map<String, String> values) {
            String legacy = values.getOrDefault("source_path", "");
            return new Selection(values.getOrDefault("image_path", legacy.endsWith(".mp4") ? "" : legacy),
                    values.getOrDefault("image_paths", ""),
                    values.getOrDefault("video_path", legacy.endsWith(".mp4") ? legacy : ""));
        }
        String path(int mode) { return mode == 2 ? video : mode == 0 ? image : ""; }
        Selection replace(int mode, String tokens) {
            return new Selection(mode == 0 ? tokens : image, mode == 1 ? tokens : slides, mode == 2 ? tokens : video);
        }
        Set<String> names() {
            Set<String> names = new HashSet<>();
            for (String item : (image + "|" + slides + "|" + video).split("\\|"))
                if (item.startsWith("@") && valid(item.substring(1))) names.add(item.substring(1));
            return names;
        }
        String savedPaths(int mode) {
            return "source_path=" + path(mode) + "\nimage_paths=" + slides
                    + "\nimage_path=" + image + "\nvideo_path=" + video + "\n";
        }
        String activePaths(int mode) {
            return mode == 1 ? "image_paths=" + slides + "\n" : "source_path=" + path(mode) + "\n";
        }
    }

    record Replacement(JSONArray manifest, List<String> obsolete) {}
    static Replacement replacement(JSONArray previous, Selection retained, int count) throws Exception {
        Set<String> names = retained.names();
        List<String> obsolete = new ArrayList<>();
        JSONArray manifest = new JSONArray();
        Set<String> seen = new HashSet<>();
        for (int i = 0; i < previous.length(); ++i) {
            JSONObject item = previous.getJSONObject(i);
            String name = item.getString("remote");
            if (!valid(name) || !seen.add(name)) throw new IOException("Invalid media manifest");
            if (names.contains(name)) manifest.put(item);
            else obsolete.add(name);
        }
        if (count < 1 || count > LIMIT - manifest.length()) throw new IOException("Too many media files");
        return new Replacement(manifest, obsolete);
    }

    // Document providers may return null, generic or incorrect MIME types.
    // The caller checks decoder support after copying the bounded stream.
    static String extension(byte[] header, int size, boolean video) throws IOException {
        if (!video && size >= 8 && header[0] == (byte)0x89 && header[1] == 'P' && header[2] == 'N' && header[3] == 'G'
                && header[4] == 13 && header[5] == 10 && header[6] == 26 && header[7] == 10) return ".png";
        if (!video && size >= 3 && header[0] == (byte)0xff && header[1] == (byte)0xd8 && header[2] == (byte)0xff)
            return ".jpg";
        if (video && size >= 12 && header[4] == 'f' && header[5] == 't' && header[6] == 'y' && header[7] == 'p')
            return ".mp4";
        throw new IOException("Expected PNG, JPEG or MP4");
    }

    static void prepare(Context context, String ini, String manifest, BemInstalledResources.Source source, Consumer<String> log) {
        configuration = "";
        issue = Issue.NONE;
        if (ini == null || ini.isEmpty()) return;
        try {
            String type = "image", path = "", slides = "";
            StringBuilder output = new StringBuilder();
            for (String line : ini.split("\\n")) {
                if (line.equals("enabled=false") || line.equals("enabled=0")) return;
                if (line.startsWith("source=")) type = line.substring(7).trim();
                if (line.startsWith("source_path=")) path = line.substring(12).trim();
                else if (line.startsWith("image_paths=")) slides = line.substring(12).trim();
                else if (!line.startsWith("control_hotkey=") && !line.startsWith("toggle_hotkey=") && !line.startsWith("pause_hotkey=")) output.append(line).append('\n');
            }
            if (!type.equals("video") && !type.equals("image") && !type.equals("slideshow")) throw new IOException("Invalid media source");
            if ((type.equals("slideshow") ? slides : path).isEmpty()) {
                issue = Issue.NO_SELECTION;
                log.accept("media source not selected");
                return;
            }
            File root = new File(context.getFilesDir(), "betterendfieldnext/media");
            if (Files.isSymbolicLink(root.toPath()) || Files.isSymbolicLink(root.getParentFile().toPath())) throw new IOException("Invalid media directory");
            if (!root.isDirectory() && !root.mkdirs()) throw new IOException("Cannot create media directory");
            JSONArray entries = new JSONArray(manifest);
            if (entries.length() > LIMIT) throw new IOException("Too many media files");
            Map<String, Long> sizes = new HashMap<>();
            Set<String> seen = new HashSet<>();
            boolean complete = true;
            for (int i = 0; i < entries.length(); ++i) {
                JSONObject entry = entries.optJSONObject(i);
                String remote = entry == null ? "" : entry.optString("remote", "");
                long size = entry == null ? 0 : entry.optLong("bytes", 0);
                long limit = remote.endsWith(".mp4") ? 512L * 1024 * 1024 : 32L * 1024 * 1024;
                if (!valid(remote) || !seen.add(remote) || size <= 0 || size > limit) {
                    // A duplicate is ambiguous even if just one copy has valid metadata.
                    sizes.remove(remote);
                    complete = false;
                    log.accept("invalid media manifest entry skipped: " + i);
                    continue;
                }
                sizes.put(remote, size);
            }
            if (type.equals("slideshow")) {
                String[] tokens = slides.split("\\|", -1);
                if (tokens.length > LIMIT) throw new IOException("Too many slides");
                ArrayList<String> paths = new ArrayList<>();
                for (int i = 0; i < tokens.length; i++) {
                    try {
                        paths.add(materialize(root, tokens[i].trim(), false, sizes, source));
                    } catch (Exception error) {
                        complete = false;
                        log.accept("media slide skipped: " + i + " (" + error.getMessage() + ")");
                    }
                }
                if (paths.isEmpty()) throw new IOException("No readable slides");
                if (paths.size() < tokens.length) issue = Issue.PARTIAL_SLIDES;
                output.append("image_paths=").append(String.join("|", paths)).append('\n');
            } else {
                output.append("source_path=").append(materialize(root, path, type.equals("video"), sizes, source)).append('\n');
            }
            configuration = output.append("toggle_hotkey=NONE\npause_hotkey=NONE\ncontrol_hotkey=NONE\n").toString();
            // A partial selection is playable, but cannot prove which cached files are obsolete.
            if (!complete) {
                log.accept("available media prepared; retired media cleanup deferred");
                return;
            }
            File[] retired = root.listFiles(file -> valid(file.getName()) && !sizes.containsKey(file.getName())
                    && !Files.isSymbolicLink(file.toPath()) && file.isFile());
            if (retired != null) for (File stale : retired)
                if (!stale.delete()) log.accept("retired media cleanup deferred");
            log.accept("media files prepared");
        } catch (Exception error) {
            if (configuration.isEmpty()) issue = Issue.UNAVAILABLE;
            log.accept("media files unavailable: " + error.getMessage());
        }
    }
    private static String materialize(File root, String token, boolean video, Map<String, Long> sizes, BemInstalledResources.Source source) throws Exception {
        if (!token.startsWith("@")) throw new IOException("Media must be imported through the manager");
        String name = token.substring(1);
        if (!valid(name) || video != name.endsWith(".mp4") || !sizes.containsKey(name)) throw new IOException("Media file missing from manifest");
        long expected = sizes.get(name); File target = new File(root, name), stage = new File(root, name + ".tmp");
        if (Files.isSymbolicLink(target.toPath()) || Files.isSymbolicLink(stage.toPath())) throw new IOException("Invalid media cache entry");
        if (target.isFile() && target.length() == expected) return target.getAbsolutePath();
        try {
            try (InputStream input = source.open(name); FileOutputStream output = new FileOutputStream(stage)) {
                byte[] buffer = new byte[65536]; long total = 0; int count;
                while ((count = input.read(buffer)) != -1) {
                    total += count; if (total > expected) throw new IOException("Media file exceeds manifest size");
                    output.write(buffer, 0, count);
                }
                if (total != expected) throw new IOException("Media file is incomplete"); output.getFD().sync();
            }
            Files.move(stage.toPath(), target.toPath(), StandardCopyOption.REPLACE_EXISTING, StandardCopyOption.ATOMIC_MOVE);
            return target.getAbsolutePath();
        } finally { Files.deleteIfExists(stage.toPath()); }
    }
}
