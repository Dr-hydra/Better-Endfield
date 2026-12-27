package dev.betterendfield.next;

import java.io.File;
import java.io.FileNotFoundException;
import java.io.FilterInputStream;
import java.io.IOException;
import java.io.InputStream;
import java.nio.channels.Channels;
import java.nio.channels.SeekableByteChannel;
import java.nio.file.Files;
import java.nio.file.LinkOption;
import java.nio.file.StandardOpenOption;
import java.util.HashMap;
import java.util.Locale;
import java.util.Map;
import java.util.Set;
import java.util.regex.Pattern;

/** One preview scene. Only the native exporter may assign a public ID to a local file. */
final class BemPreviewFiles {
    private static final Pattern MAPPED = Pattern.compile("(?:game|motion)-[0-9]+[.]bin");
    private static final Pattern LEAF = Pattern.compile("scene[.]json|[0-9]+[.]bin|" + MAPPED.pattern());
    static final Pattern REQUEST = Pattern.compile("data/([a-f0-9]{32})/(" + LEAF.pattern() + ")");
    private static final Set<String> EXTENSIONS = Set.of("glb", "bin", "webp", "jpg", "jpeg", "png");
    private static final long MAX_BYTES = 256L * 1024 * 1024;

    private record Source(File root, String path, long size) {}
    private final File directory, gameRoot, localAssets, gameAssets;
    private final Map<String, Source> sources = new HashMap<>();

    BemPreviewFiles(File directory, String gameRoot, String localAssets) throws IOException {
        this(directory, gameRoot, localAssets, "");
    }

    BemPreviewFiles(File directory, String gameRoot, String localAssets, String gameAssets) throws IOException {
        this.directory = directory.getCanonicalFile();
        this.gameRoot = root(gameRoot);
        this.localAssets = root(localAssets);
        this.gameAssets = root(gameAssets);
    }

    private static File root(String path) {
        if (path == null || path.isEmpty()) return null;
        File folder = new File(path);
        try {
            return folder.isAbsolute() && folder.equals(folder.getCanonicalFile()) && folder.isDirectory()
                    ? folder : null;
        } catch (IOException | SecurityException unavailable) { return null; }
    }

    /** Called before publishing the scene to the WebView. Never preload file contents. */
    boolean register(String name, String origin, String path, long size) {
        if (!MAPPED.matcher(name).matches() || size <= 0 || size > MAX_BYTES) return false;
        File root = "gameRoot".equals(origin) ? gameRoot : "localAssets".equals(origin) ? localAssets
                : "gameAssets".equals(origin) ? gameAssets : null;
        if (root == null || path == null || path.contains("\\") || path.contains(":") || path.indexOf(0) >= 0) return false;
        for (String part : path.split("/", -1))
            if (part.isEmpty() || part.equals(".") || part.equals("..")) return false;
        int dot = path.lastIndexOf('.');
        if (dot <= path.lastIndexOf('/') || !EXTENSIONS.contains(path.substring(dot + 1).toLowerCase(Locale.ROOT))) return false;
        sources.put(name, new Source(root, path, size));
        return true;
    }

    InputStream open(String name) throws IOException {
        if (!LEAF.matcher(name).matches()) throw new FileNotFoundException();
        Source source = sources.get(name);
        File root = source == null ? directory : source.root();
        File file = new File(root, source == null ? name : source.path());
        // Recheck the entire path at request time, including any replaced parent directory.
        if (!file.toPath().startsWith(root.toPath()) || !file.toPath().equals(file.toPath().toRealPath()) ||
                !Files.isRegularFile(file.toPath(), LinkOption.NOFOLLOW_LINKS))
            throw new FileNotFoundException();
        SeekableByteChannel channel = Files.newByteChannel(file.toPath(), StandardOpenOption.READ, LinkOption.NOFOLLOW_LINKS);
        try {
            long length = channel.size();
            if (!file.equals(file.getCanonicalFile()) || (source != null && length != source.size()) ||
                    (MAPPED.matcher(name).matches() && length > MAX_BYTES))
                throw new FileNotFoundException();
            InputStream stream = Channels.newInputStream(channel);
            if (source == null) return stream;
            // A file growing during a game update must not extend the advertised response.
            return new FilterInputStream(stream) {
                private long left = source.size();
                @Override public int read() throws IOException {
                    if (left == 0) return -1;
                    int value = super.read();
                    if (value >= 0) left--;
                    return value;
                }
                @Override public int read(byte[] bytes, int offset, int length) throws IOException {
                    if (length == 0) return 0;
                    if (left == 0) return -1;
                    int count = super.read(bytes, offset, (int)Math.min(left, length));
                    if (count > 0) left -= count;
                    return count;
                }
                @Override public long skip(long count) throws IOException {
                    if (count <= 0 || left == 0) return 0;
                    long skipped = super.skip(Math.min(count, left));
                    left -= skipped;
                    return skipped;
                }
                @Override public int available() throws IOException {
                    return (int)Math.min(left, super.available());
                }
            };
        } catch (IOException | RuntimeException invalid) {
            channel.close();
            throw invalid;
        }
    }
}
