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
import java.nio.file.attribute.BasicFileAttributes;
import java.nio.file.attribute.FileTime;
import java.util.regex.Pattern;

/** One preview scene. Only the native exporter may assign a public ID to a local file. */
final class BemPreviewFiles {
    static final String MODEL = "game-0.bin";
    private static final Pattern LEAF = Pattern.compile("scene[.]json|[0-9]+[.]bin|" + Pattern.quote(MODEL));
    static final Pattern REQUEST = Pattern.compile("data/([a-f0-9]{32})/(" + LEAF.pattern() + ")");
    private static final long MAX_BYTES = 256L * 1024 * 1024;

    private record Source(String path, long size) {}
    private record ModelVersion(File file, Object id, long size, FileTime modified) {}
    private final File directory, gameAssets;
    private Source model;
    private ModelVersion version;

    BemPreviewFiles(File directory, String gameAssets) throws IOException {
        this.directory = directory.getCanonicalFile();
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
    boolean register(String origin, String path, long size) {
        if (gameAssets == null || !"gameAssets".equals(origin) || size <= 0 || size > MAX_BYTES ||
                path == null || !path.matches("models/chr_[0-9]{4}_[a-z0-9_]+[.]glb")) return false;
        model = new Source(path, size);
        version = null;
        // File keys distinguish atomic replacements even at the same path,
        // length and mtime. Without an identity, read through the normal route.
        try {
            File file = checkedFile(gameAssets, path);
            var attr = Files.readAttributes(file.toPath(), BasicFileAttributes.class, LinkOption.NOFOLLOW_LINKS);
            if (attr.fileKey() != null && attr.isRegularFile() && attr.size() == size)
                version = new ModelVersion(file, attr.fileKey(), size, attr.lastModifiedTime());
        } catch (IOException | SecurityException | UnsupportedOperationException ignored) {}
        return true;
    }

    boolean canReuseModel(BemPreviewFiles previous) {
        return version != null && previous != null && version.equals(previous.version);
    }

    private static File checkedFile(File root, String path) throws IOException {
        File file = new File(root, path);
        if (!file.toPath().startsWith(root.toPath()) || !file.toPath().equals(file.toPath().toRealPath()) ||
                !Files.isRegularFile(file.toPath(), LinkOption.NOFOLLOW_LINKS))
            throw new FileNotFoundException();
        return file;
    }

    InputStream open(String name) throws IOException {
        if (!LEAF.matcher(name).matches()) throw new FileNotFoundException();
        Source source = MODEL.equals(name) ? model : null;
        if (MODEL.equals(name) && source == null) throw new FileNotFoundException();
        File root = source == null ? directory : gameAssets;
        // Recheck the entire path at request time, including any replaced parent directory.
        File file = checkedFile(root, source == null ? name : source.path());
        SeekableByteChannel channel = Files.newByteChannel(file.toPath(), StandardOpenOption.READ, LinkOption.NOFOLLOW_LINKS);
        try {
            long length = channel.size();
            if (!file.equals(file.getCanonicalFile()) || (source != null && length != source.size()))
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
