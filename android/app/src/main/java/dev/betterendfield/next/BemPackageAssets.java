package dev.betterendfield.next;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.ImageDecoder;
import android.net.Uri;
import android.os.Handler;
import android.os.Looper;
import android.os.ParcelFileDescriptor;
import android.util.Log;

import org.apache.commons.compress.archivers.zip.ZipArchiveEntry;
import org.apache.commons.compress.archivers.zip.ZipFile;
import org.json.JSONArray;
import org.json.JSONException;
import org.json.JSONObject;

import java.io.*;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.charset.CharacterCodingException;
import java.nio.charset.Charset;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.LinkOption;
import java.nio.file.StandardCopyOption;
import java.nio.file.StandardOpenOption;
import java.util.*;
import java.util.regex.Pattern;
import java.util.zip.CRC32;
import java.util.zip.ZipEntry;

/** Manager-only presentation data. The game receives the original installed.bem, never this directory. */
final class BemPackageAssets {
    private static final String LOG = "BetterEndfieldNext.Assets";
    private static final String ASSETS = "assets";
    private static final String META = "metadata.json";
    private static final String USER_COVER = "thumbnail.webp";
    private static final int MANIFEST_LIMIT = 4 * 1024 * 1024;
    private static final int COVER_LIMIT = 8 * 1024 * 1024;
    private static final int UI_LIMIT = 512 * 1024 * 1024;
    private static final int UI_FILES = 8192;
    private static final Pattern GENERATION = Pattern.compile("[a-f0-9-]{36}");
    private static final Pattern UNSAFE_NAME = Pattern.compile(
            "[\\\\:*?\"<>|]|(?:^|/)(?:con|prn|aux|nul|com[1-9]|lpt[1-9])(?:\\.|/|$)|[. ](?:/|$)",
            Pattern.CASE_INSENSITIVE);
    private static final byte[] PNG = {(byte)0x89, 'P', 'N', 'G', 13, 10, 26, 10};
    private static boolean checking;

    private BemPackageAssets() {}

    private static File directory(Context context, JSONObject entry) {
        String generation = entry.optString("generation");
        if (!GENERATION.matcher(generation).matches()) return null;
        File root = new File(context.getFilesDir(), "bem-installed");
        File folder = new File(root, generation);
        return !Files.isSymbolicLink(root.toPath()) && Files.isDirectory(folder.toPath(), LinkOption.NOFOLLOW_LINKS)
                ? folder : null;
    }

    private static boolean regular(File file) {
        return Files.isRegularFile(file.toPath(), LinkOption.NOFOLLOW_LINKS) && file.length() > 0;
    }

    private static File customCover(Context context, JSONObject entry) {
        File dir = directory(context, entry);
        if (dir == null) return null;
        File user = new File(dir, USER_COVER);
        return regular(user) ? user : null;
    }

    static boolean hasCustomCover(Context context, JSONObject entry) {
        return customCover(context, entry) != null;
    }

    static File cover(Context context, JSONObject entry) {
        File user = customCover(context, entry);
        if (user != null) return user;
        File dir = directory(context, entry);
        if (dir == null) return null;
        File assets = new File(dir, ASSETS), preview = new File(assets, "preview.png");
        return !Files.isSymbolicLink(assets.toPath()) && regular(preview) ? preview : null;
    }

    static File webRoot(Context context, JSONObject entry) {
        File dir = directory(context, entry);
        if (dir == null) return null;
        File assets = new File(dir, ASSETS), ui = new File(assets, "ui");
        return !Files.isSymbolicLink(assets.toPath()) && !Files.isSymbolicLink(ui.toPath())
                && regular(new File(ui, "index.html")) ? ui : null;
    }

    private static JSONObject cachedInfo(File assets) {
        File file = new File(assets, META);
        if (!Files.isSymbolicLink(assets.toPath()) && regular(file) && file.length() <= MANIFEST_LIMIT) {
            try {
                return new JSONObject(new String(Files.readAllBytes(file.toPath()), StandardCharsets.UTF_8));
            } catch (IOException | JSONException ignored) {}
        }
        return null;
    }

    /** Older Android indexes did not carry these labels. Never read a model from a UI callback. */
    static JSONObject metadata(Context context, JSONObject entry) {
        JSONObject result = new JSONObject();
        File dir = directory(context, entry);
        if (dir != null && (!entry.has("author") || !entry.has("version") ||
                (!BemOptions.usesOptions(entry) && !entry.has("appearance_names")))) {
            JSONObject cached = cachedInfo(new File(dir, ASSETS));
            if (cached != null) result = cached;
        }
        try {
            for (String field : new String[]{"author", "version", "appearance_names", "required_capabilities"})
                if (entry.has(field)) result.put(field, entry.opt(field));
        } catch (JSONException ignored) {}
        return result;
    }

    /** Called on the page's IO dispatcher, never when binding a library card.
     * Older indexes lack capability labels. Read just their original manifest,
     * without extracting the page again or copying a framework-only package. */
    static JSONObject authorMetadata(Context context, JSONObject entry) {
        JSONObject result = metadata(context, entry);
        if (result.has("required_capabilities")) return result;
        File dir = directory(context, entry);
        if (dir == null) return result;
        try {
            File local = new File(dir, "installed.bem");
            if (regular(local)) readPackage(local, null, result, () -> {});
            else if (FrameworkSettings.isConnected()) {
                try (InputStream input = FrameworkSettings.openBem("bem-" + dir.getName() + ".bem")) {
                    if (input instanceof FileInputStream) {
                        try (ParcelFileDescriptor fd = ParcelFileDescriptor.dup(((FileInputStream) input).getFD())) {
                            readPackage(new File("/proc/self/fd/" + fd.getFd()), null, result, () -> {});
                        }
                    }
                }
            }
        } catch (Exception ignored) {
            // A missing optional label must not disable a previously installed page.
        }
        return result;
    }

    /** Decode from the picker grant now; do not depend on ongoing access to the external file. */
    @SuppressWarnings("deprecation") // API 29 calls lossy WebP simply WEBP.
    static void setCustomCover(Context context, JSONObject entry, Uri uri) throws IOException {
        File dir = directory(context, entry);
        if (dir == null) throw new IOException(Text.of("模型包已被移除或更新，请刷新后重试"));
        File temp = File.createTempFile("cover-", ".tmp", context.getCacheDir());
        Bitmap image = null;
        try {
            image = ImageDecoder.decodeBitmap(ImageDecoder.createSource(context.getContentResolver(), uri),
                    (decoder, info, source) -> {
                        decoder.setAllocator(ImageDecoder.ALLOCATOR_SOFTWARE);
                        int w = info.getSize().getWidth(), h = info.getSize().getHeight();
                        float scale = 1024f / Math.max(w, h);
                        if (scale < 1f) decoder.setTargetSize(Math.max(1, Math.round(w * scale)),
                                Math.max(1, Math.round(h * scale)));
                    });
            try (FileOutputStream output = new FileOutputStream(temp)) {
                Bitmap.CompressFormat format = android.os.Build.VERSION.SDK_INT >= 30
                        ? Bitmap.CompressFormat.WEBP_LOSSY : Bitmap.CompressFormat.WEBP;
                if (!image.compress(format, 92, output)) throw new IOException(Text.of("本地副本写入失败"));
                output.getFD().sync();
            }
            Files.move(temp.toPath(), new File(dir, USER_COVER).toPath(),
                    StandardCopyOption.ATOMIC_MOVE, StandardCopyOption.REPLACE_EXISTING);
        } catch (RuntimeException | OutOfMemoryError failure) {
            throw new IOException(Text.of("无法读取所选文件"), failure);
        } finally {
            if (image != null) image.recycle();
            temp.delete();
        }
    }

    static void resetCustomCover(Context context, JSONObject entry) throws IOException {
        File dir = directory(context, entry);
        if (dir != null) Files.deleteIfExists(new File(dir, USER_COVER).toPath());
    }

    /** Copy user artwork only. Author resources always come from the incoming container. */
    static void inheritCover(Context app, JSONArray entries, JSONObject report,
            String previousGeneration, File destination) throws Exception {
        String id = report.getString("package_id"), target = BemOptions.targetKey(report);
        for (int i = entries.length() - 1; i >= 0; --i) {
            JSONObject old = entries.getJSONObject(i);
            if (previousGeneration != null && !previousGeneration.equals(old.optString("generation"))) continue;
            if (!id.equals(old.optString("package_id")) || !target.equals(BemOptions.targetKey(old))) continue;
            File user = customCover(app, old);
            if (user != null) Files.copy(user.toPath(), new File(destination, USER_COVER).toPath());
            return;
        }
    }

    private static void labels(JSONObject manifest, JSONObject report) throws JSONException {
        for (String field : new String[]{"author", "version"}) {
            Object value = manifest.opt(field);
            if (value instanceof String) report.put(field, value);
        }
        JSONArray required = manifest.optJSONArray("required_capabilities");
        report.put("required_capabilities", required == null ? new JSONArray() : required);
        JSONArray appearances = manifest.optJSONArray("appearances");
        if (appearances != null) {
            JSONObject names = new JSONObject();
            for (int i = 0; i < appearances.length(); ++i) {
                JSONObject item = appearances.optJSONObject(i);
                if (item != null && item.opt("id") instanceof String && item.opt("name") instanceof String)
                    names.put(item.getString("id"), item.getString("name"));
            }
            report.put("appearance_names", names);
        }
    }

    // With no destination, read only metadata. Both containers use the same
    // manifest checks as the normal import path.
    private static void readPackage(File source, File assets, JSONObject report, BemImportStream.Checkpoint check)
            throws IOException, JSONException {
        try (RandomAccessFile input = new RandomAccessFile(source, "r")) {
            byte[] magic = new byte[8];
            input.readFully(magic);
            if (BemImportStream.matchesHeader(magic)) binary(source, input, assets, report, check);
            else if (magic[0] == 'P' && magic[1] == 'K') archive(source, assets, report, check);
            else throw new IOException("Unknown BEM container");
        }
    }

    /** Called only on a fresh install stage. Display data is optional, cancellation is not. */
    static void extract(File source, File stage, JSONObject report, BemImportStream.Checkpoint check) throws IOException {
        check.check();
        File assets = new File(stage, ASSETS);
        try {
            Files.createDirectory(assets.toPath());
            readPackage(source, assets, report, check);
            check.check();
            if (regular(new File(assets, "preview.png"))) report.put("has_preview", true);
            if (regular(new File(assets, "ui/index.html"))) report.put("has_ui", true);
            JSONObject info = new JSONObject();
            for (String key : new String[]{"author", "version", "appearance_names", "required_capabilities", "has_preview", "has_ui"})
                if (report.has(key)) info.put(key, report.opt(key));
            Files.write(new File(assets, META).toPath(), info.toString().getBytes(StandardCharsets.UTF_8),
                    StandardOpenOption.CREATE_NEW);
        } catch (Exception | LinkageError error) {
            check.check();
            Log.w(LOG, "Optional package information unavailable", error);
        }
    }

    private static void binary(File source, RandomAccessFile input, File assets, JSONObject report,
            BemImportStream.Checkpoint check) throws IOException, JSONException {
        byte[] header = new byte[40];
        input.seek(0);
        input.readFully(header);
        ByteBuffer data = ByteBuffer.wrap(header).order(ByteOrder.LITTLE_ENDIAN);
        long length = input.length(), manifestBytes = data.getLong(24);
        int count = data.getInt(32);
        int major = data.getShort(8);
        if ((major != 1 && major != 2) || data.getInt(12) != 40 || data.getLong(16) != length
                || manifestBytes <= 0 || manifestBytes > MANIFEST_LIMIT || count < 0
                || 40 + manifestBytes + 32L * count > length || data.getInt(36) != 0)
            throw new IOException("Invalid BEM asset directory");
        byte[] json = new byte[(int) manifestBytes];
        input.readFully(json);
        JSONObject manifest = new JSONObject(new String(json, StandardCharsets.UTF_8));
        labels(manifest, report);
        if (assets == null) return;
        for (String field : new String[]{"preview", "ui"}) {
            if (!manifest.has(field)) continue;
            check.check();
            boolean cover = field.equals("preview");
            File target = new File(assets, cover ? "preview.png" : "page.zip");
            try {
                Object value = manifest.opt(field);
                if (!(value instanceof Integer || value instanceof Long)) throw new IOException("Invalid asset ID");
                long index = ((Number)value).longValue();
                if (index < 0 || index >= count) throw new IOException("Invalid asset ID");
                long table = 40 + manifestBytes;
                input.seek(table + index * 32);
                byte[] record = new byte[32];
                input.readFully(record);
                ByteBuffer entry = ByteBuffer.wrap(record).order(ByteOrder.LITTLE_ENDIAN);
                int codec = entry.getInt(), reserved = entry.getInt();
                long offset = entry.getLong(), stored = entry.getLong(), decoded = entry.getLong();
                if (reserved != 0 || stored <= 0 || stored > UI_LIMIT ||
                        decoded <= 0 || decoded > (cover ? COVER_LIMIT : UI_LIMIT)
                        || offset < table + count * 32L || offset > length - stored)
                    throw new IOException("Invalid asset extent");
                if (codec == 0 && stored == decoded) {
                    input.seek(offset);
                    try (OutputStream out = Files.newOutputStream(target.toPath(), StandardOpenOption.CREATE_NEW)) {
                        byte[] block = new byte[65536];
                        for (long left = stored; left > 0; ) {
                            check.check();
                            int size = (int)Math.min(block.length, left);
                            input.readFully(block, 0, size);
                            out.write(block, 0, size);
                            left -= size;
                        }
                    }
                } else if (codec == 1) {
                    BemInstaller.loadCodec();
                    BemInstaller.extractAssetNative(source.getAbsolutePath(), target.getAbsolutePath(),
                            offset, stored, decoded);
                } else throw new IOException("Invalid BEM asset codec");
                if (target.length() != decoded) throw new IOException("Truncated BEM asset");
                if (cover) checkPng(target); else archive(target, assets, null, check);
            } catch (Exception | LinkageError error) {
                target.delete();
                check.check();
                Log.w(LOG, "Ignoring invalid optional " + field, error);
            } finally {
                if (!cover) target.delete();
            }
        }
    }

    private static void checkPng(File file) throws IOException {
        byte[] header = new byte[PNG.length];
        try (DataInputStream input = new DataInputStream(new FileInputStream(file))) { input.readFully(header); }
        if (!Arrays.equals(header, PNG)) throw new IOException("Invalid PNG cover");
    }

    /** A ZIP package stores named files. A binary ui payload is itself a ZIP rooted at index.html. */
    private static void archive(File source, File assets, JSONObject report, BemImportStream.Checkpoint check)
            throws IOException, JSONException {
        boolean pageOnly = report == null;
        int count = BemImportArchive.checkDirectory(source, pageOnly ? UI_FILES : BemImportArchive.MAX_ENTRIES);
        try (ZipFile zip = ZipFile.builder().setFile(source).setUseUnicodeExtraFields(false).get()) {
            Map<String, ZipArchiveEntry> files = new LinkedHashMap<>();
            Enumeration<ZipArchiveEntry> entries = zip.getEntries();
            int total = 0;
            while (entries.hasMoreElements()) {
                check.check();
                if (++total > count) throw new IOException("Extra ZIP entries");
                ZipArchiveEntry entry = entries.nextElement();
                if (entry.isDirectory() && !linkOrEncrypted(entry)) continue;
                String path = memberName(entry);
                if (files.put(path, entry) != null) throw new IOException("Duplicate asset path");
            }
            if (total != count) throw new IOException("Invalid asset directory count");
            String prefix = "";
            if (!pageOnly) {
                String[] found = BemImportArchive.locateManifest(files.keySet());
                if (found[0] == null) throw new IOException("Missing package manifest");
                ByteArrayOutputStream json = new ByteArrayOutputStream();
                readZip(zip, files.get(found[0]), json, MANIFEST_LIMIT, check);
                labels(new JSONObject(new String(json.toByteArray(), StandardCharsets.UTF_8)), report);
                if (assets == null) return;
                ZipArchiveEntry preview = files.get(found[1] + "preview.png");
                if (preview != null) {
                    File target = new File(assets, "preview.png");
                    try {
                        try (OutputStream out = Files.newOutputStream(target.toPath(), StandardOpenOption.CREATE_NEW)) {
                            readZip(zip, preview, out, COVER_LIMIT, check);
                        }
                        checkPng(target);
                    } catch (IOException | RuntimeException invalid) {
                        target.delete();
                        check.check();
                        Log.w(LOG, "Ignoring invalid package cover", invalid);
                    }
                }
                prefix = found[1] + "ui/";
                boolean any = false;
                for (String name : files.keySet()) if (name.startsWith(prefix)) { any = true; break; }
                if (!any) return;
            }
            File page = new File(assets, "ui.pending");
            try {
                Files.createDirectory(page.toPath());
                Set<String> seen = new HashSet<>();
                long remaining = UI_LIMIT;
                for (Map.Entry<String, ZipArchiveEntry> member : files.entrySet()) {
                    if (!member.getKey().startsWith(prefix)) continue;
                    String path = member.getKey().substring(prefix.length());
                    if (UNSAFE_NAME.matcher(path).find()
                            || !seen.add(path.toUpperCase(Locale.ROOT).toLowerCase(Locale.ROOT)))
                        throw new IOException("Unsafe or duplicate UI resource");
                    File target = new File(page, BemImportArchive.checkedName(path));
                    Files.createDirectories(target.getParentFile().toPath());
                    try (OutputStream out = Files.newOutputStream(target.toPath(), StandardOpenOption.CREATE_NEW)) {
                        remaining -= readZip(zip, member.getValue(), out, remaining, check);
                    }
                }
                check.check();
                if (!regular(new File(page, "index.html"))) throw new IOException("Missing UI index");
                Files.move(page.toPath(), new File(assets, "ui").toPath(), StandardCopyOption.ATOMIC_MOVE);
            } catch (IOException | RuntimeException invalid) {
                check.check();
                Log.w(LOG, "Ignoring invalid optional UI", invalid);
            } finally {
                if (page.exists()) BemInstaller.deleteOwned(page);
            }
        }
    }

    // Commons normalizes DOS backslashes before getName(). Validate the spelling
    // in the directory itself; retain the importer's fallback for older Chinese ZIPs.
    private static String memberName(ZipArchiveEntry entry) throws IOException {
        byte[] raw = entry.getRawName();
        try {
            return StandardCharsets.UTF_8.newDecoder().decode(ByteBuffer.wrap(raw)).toString();
        } catch (CharacterCodingException invalid) {
            if (entry.getGeneralPurposeBit().usesUTF8ForNames()) throw invalid;
            return Charset.forName("GB18030").newDecoder().decode(ByteBuffer.wrap(raw)).toString();
        }
    }

    private static boolean linkOrEncrypted(ZipArchiveEntry entry) {
        return entry.isUnixSymlink() || ((entry.getExternalAttributes() >>> 16) & 0170000) == 0120000
                || entry.getGeneralPurposeBit().usesEncryption()
                || entry.getGeneralPurposeBit().usesStrongEncryption();
    }

    private static long readZip(ZipFile zip, ZipArchiveEntry entry, OutputStream out, long limit,
            BemImportStream.Checkpoint check) throws IOException {
        long expected = entry.getSize();
        if (linkOrEncrypted(entry) || expected < 0 || expected > limit ||
                (entry.getMethod() != ZipEntry.DEFLATED && entry.getMethod() != ZipEntry.STORED))
            throw new IOException("Invalid UI resource size or compression");
        CRC32 crc = new CRC32();
        long total = 0;
        try (InputStream input = zip.getInputStream(entry)) {
            byte[] bytes = new byte[(int)Math.max(1, Math.min(65536, expected))];
            int count;
            while ((count = input.read(bytes)) != -1) {
                check.check();
                if (count > expected - total) throw new IOException("Oversized UI resource");
                total += count;
                crc.update(bytes, 0, count);
                out.write(bytes, 0, count);
            }
        }
        if (total != expected || crc.getValue() != entry.getCrc()) throw new IOException("Damaged UI resource");
        return total;
    }

    private static boolean incomplete(File assets, JSONObject entry) {
        if (!regular(new File(assets, META))) return true;
        // Legacy installs gain a sidecar, not a rewritten game configuration.
        JSONObject info = entry.has("author") ? entry : cachedInfo(assets);
        return info == null || info.optBoolean("has_preview") && !regular(new File(assets, "preview.png"))
                || info.optBoolean("has_ui") && !regular(new File(assets, "ui/index.html"));
    }

    /** Backfill installations made before Android kept presentation data. Stay off the UI thread. */
    static synchronized void ensure(Context context, JSONArray entries, Runnable onChanged) {
        if (checking || BemInstaller.busy) return;
        Context app = context.getApplicationContext();
        List<File> missing = new ArrayList<>();
        for (int i = 0; i < entries.length(); ++i) {
            JSONObject entry = entries.optJSONObject(i);
            File dir = entry == null ? null : directory(app, entry);
            if (dir == null) continue;
            File assets = new File(dir, ASSETS);
            if (!Files.isSymbolicLink(assets.toPath()) && incomplete(assets, entry)
                    && (regular(new File(dir, "installed.bem")) || FrameworkSettings.isConnected())) missing.add(dir);
        }
        if (missing.isEmpty()) return;
        checking = true;
        BemInstaller.enqueueAssetCheck(() -> {
            boolean changed = false;
            try {
                for (File dir : missing) {
                    if (BemInstaller.busy) break;
                    try {
                        changed |= repair(dir, () -> {
                            if (BemInstaller.busy) throw new InterruptedIOException();
                        });
                    } catch (InterruptedIOException stopped) {
                        break;
                    } catch (IOException | RuntimeException error) {
                        Log.w(LOG, "Could not restore presentation data", error);
                    }
                }
            } finally {
                synchronized (BemPackageAssets.class) { checking = false; }
                if (changed && onChanged != null) new Handler(Looper.getMainLooper()).post(onChanged);
            }
        });
    }

    private static boolean repair(File dir, BemImportStream.Checkpoint check) throws IOException {
        File root = dir.getParentFile();
        File stage = Files.createTempDirectory(root.toPath(), "stage-assets-").toFile();
        try {
            File local = new File(dir, "installed.bem");
            if (regular(local)) extract(local, stage, new JSONObject(), check);
            else recoverShared(dir, stage, check);
            check.check();
            File staged = new File(stage, ASSETS), target = new File(dir, ASSETS);
            if (!regular(new File(staged, META)) || !dir.isDirectory()) return false;
            if (!target.exists()) {
                Files.move(staged.toPath(), target.toPath(), StandardCopyOption.ATOMIC_MOVE);
                return true;
            }
            if (!Files.isDirectory(target.toPath(), LinkOption.NOFOLLOW_LINKS)) return false;
            boolean changed = false;
            for (String name : new String[]{"preview.png", "ui", META}) {
                File from = new File(staged, name), to = new File(target, name);
                if (!from.exists() || Files.isSymbolicLink(to.toPath())) continue;
                boolean page = name.equals("ui");
                if (name.equals(META) ? cachedInfo(target) != null
                        : regular(page ? new File(to, "index.html") : to)) continue;
                // A missing entry page invalidates the whole tree. Never mix
                // its leftover scripts with the restored page.
                File backup = new File(stage, "old-ui");
                if (page && to.isDirectory()) Files.move(to.toPath(), backup.toPath(), StandardCopyOption.ATOMIC_MOVE);
                try {
                    Files.move(from.toPath(), to.toPath(),
                            StandardCopyOption.ATOMIC_MOVE, StandardCopyOption.REPLACE_EXISTING);
                    changed = true;
                } catch (IOException error) {
                    if (page && backup.exists() && !to.exists()) Files.move(backup.toPath(), to.toPath());
                    throw error;
                }
            }
            return changed;
        } finally {
            BemInstaller.deleteOwned(stage);
        }
    }

    private static void recoverShared(File dir, File stage, BemImportStream.Checkpoint check) throws IOException {
        try (InputStream input = FrameworkSettings.openBem("bem-" + dir.getName() + ".bem")) {
            // The framework returns a seekable parcel descriptor. Read only the
            // manifest and optional entries, even when the user removed local copies.
            if (input instanceof FileInputStream) {
                try (ParcelFileDescriptor fd = ParcelFileDescriptor.dup(((FileInputStream) input).getFD())) {
                    File file = new File("/proc/self/fd/" + fd.getFd());
                    if (file.isFile() && file.canRead()) {
                        extract(file, stage, new JSONObject(), check);
                        if (regular(new File(stage, ASSETS + "/" + META))) return;
                    }
                } catch (IOException | SecurityException denied) {
                    check.check();
                }
                // Some devices allow reading the descriptor but deny reopening
                // its procfs link. The original stream is still at position zero.
                BemInstaller.deleteOwned(new File(stage, ASSETS));
            }
            File file = new File(stage, "source.bem");
            try (OutputStream output = new FileOutputStream(file)) {
                byte[] bytes = new byte[65536];
                long total = 0;
                int n;
                while ((n = input.read(bytes)) != -1) {
                    check.check();
                    if ((total += n) > BemImportArchive.MAX_ZIP_BYTES) throw new IOException("Package too large");
                    output.write(bytes, 0, n);
                }
            }
            extract(file, stage, new JSONObject(), check);
        }
    }
}
