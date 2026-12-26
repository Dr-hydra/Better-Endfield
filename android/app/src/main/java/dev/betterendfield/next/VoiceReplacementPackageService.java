package dev.betterendfield.next;

import android.content.Context;

import org.json.JSONArray;
import org.json.JSONObject;

import java.io.BufferedInputStream;
import java.io.BufferedOutputStream;
import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.StandardCopyOption;
import java.util.ArrayList;
import java.util.Comparator;
import java.util.HashMap;
import java.util.HashSet;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Locale;
import java.util.Map;
import java.util.Set;
import java.util.TreeMap;
import java.util.regex.Pattern;
import java.util.stream.Collectors;
import java.util.zip.ZipEntry;
import java.util.zip.ZipInputStream;

final class VoiceReplacementPackageService {
    static final String CATALOG_FILE = "voice.custom.becat";
    private static final String PACKAGE_KIND = "betterendfield-voice-pack";
    private static final String INDEX_ASSET = "voice-catalog-index.json";
    private static final int CATALOG_VERSION = 3;
    private static final int HEADER_SIZE = 36;
    private static final int ENTRY_SIZE = 24;
    private static final long UINT32_MAX = 0xffff_ffffL;
    private static final long MAX_ARCHIVE_BYTES = 2L * 1024 * 1024 * 1024;
    private static final Pattern SAFE_ID = Pattern.compile("[a-zA-Z0-9._-]{1,128}");
    private static final String[] LANGUAGES = {
            "Chinese", "English", "Japanese", "Korean"
    };

    record VoicePack(String id, String name) {}

    private record Replacement(
            String voiceId,
            File audio,
            float duration,
            List<SourceMedia> sources) {}

    private record SourceMedia(int language, long mediaId) {}

    private record RouteKey(int language, long mediaId)
            implements Comparable<RouteKey> {
        @Override
        public int compareTo(RouteKey other) {
            int languageOrder = Integer.compare(language, other.language);
            return languageOrder != 0 ? languageOrder : Long.compare(mediaId, other.mediaId);
        }
    }

    private VoiceReplacementPackageService() {}

    static List<VoicePack> list(Context context) {
        return list(context, context);
    }

    private static List<VoicePack> list(Context settingsContext, Context storageContext) {
        List<VoicePack> packs = new ArrayList<>();
        for (String id : ModuleSettings.getVoiceReplacementPacks(settingsContext)) {
            if (!SAFE_ID.matcher(id).matches()) continue;
            try {
                JSONObject manifest = readManifest(packageDirectory(storageContext, id));
                if (id.equals(manifest.getString("id"))) {
                    packs.add(new VoicePack(id, manifest.getString("name")));
                }
            } catch (Exception ignored) {
            }
        }
        return packs;
    }

    static VoicePack install(
            Context context,
            Context moduleContext,
            InputStream input) throws Exception {
        File root = packagesRoot(moduleContext);
        if (!root.isDirectory() && !root.mkdirs()) {
            throw new IOException(Text.of("无法创建语音包目录"));
        }
        File staging = new File(root, ".import-" + Long.toUnsignedString(System.nanoTime()));
        if (!staging.mkdirs()) throw new IOException(Text.of("无法创建语音包暂存目录"));
        try {
            unpack(input, staging);
            JSONObject manifest = readManifest(staging);
            validateManifest(manifest, staging, moduleContext);
            String id = manifest.getString("id");
            if (!SAFE_ID.matcher(id).matches()) {
                throw new IOException(Text.of("语音包 ID 只能包含字母、数字、点、下划线和短横线"));
            }
            File destination = packageDirectory(moduleContext, id);
            File previous = new File(root, ".previous-" + Long.toUnsignedString(System.nanoTime()));
            if (destination.exists() && !destination.renameTo(previous)) {
                throw new IOException(Text.of("无法更新现有语音包"));
            }
            if (!staging.renameTo(destination)) {
                if (previous.exists()) previous.renameTo(destination);
                throw new IOException(Text.of("无法安装语音包"));
            }
            if (previous.exists()) deleteTree(previous);
            ModuleSettings.addVoiceReplacementPack(context, id);
            return new VoicePack(id, manifest.getString("name"));
        } finally {
            if (staging.exists()) deleteTree(staging);
        }
    }

    static void remove(Context context, String id) throws IOException {
        if (!SAFE_ID.matcher(id).matches()) return;
        ModuleSettings.removeVoiceReplacementPack(context, id);
        File directory = packageDirectory(context, id);
        if (directory.exists() && !deleteTree(directory)) {
            throw new IOException(Text.of("无法删除语音包目录"));
        }
    }

    static void prepare(Context context, Context moduleContext) throws Exception {
        List<Replacement> replacements = new ArrayList<>();
        Map<RouteKey, String> owners = new HashMap<>();
        Map<String, Float> durations = new TreeMap<>();
        for (VoicePack pack : list(context, moduleContext)) {
            File directory = packageDirectory(moduleContext, pack.id());
            JSONObject manifest = readManifest(directory);
            JSONArray entries = manifest.getJSONArray("entries");
            for (int index = 0; index < entries.length(); ++index) {
                JSONObject item = entries.getJSONObject(index);
                String voiceId = item.getString("voiceId");
                List<SourceMedia> sources = resolveSources(
                        moduleContext, item.getString("characterId"), voiceId);
                File audio = resolveFile(directory, item.getString("file"));
                float duration = (float) item.getDouble("durationSeconds");
                Replacement replacement = new Replacement(voiceId, audio, duration, sources);
                for (SourceMedia source : sources) {
                    RouteKey key = new RouteKey(source.language(), source.mediaId());
                    String previous = owners.putIfAbsent(key, voiceId);
                    if (previous != null && !previous.equalsIgnoreCase(voiceId)) {
                        throw new IOException(Text.of("多个语音条目映射到同一游戏 Media ID：") +
                                previous + " / " + voiceId);
                    }
                }
                replacements.add(replacement);
                durations.put(voiceId.toLowerCase(Locale.ROOT), duration);
            }
        }
        File catalogRoot = new File(context.getFilesDir(), "betterendfieldnext/catalog");
        if (!catalogRoot.isDirectory() && !catalogRoot.mkdirs()) {
            throw new IOException(Text.of("无法创建语音 catalog 目录"));
        }
        File output = catalogFile(context);
        if (replacements.isEmpty()) {
            if (output.exists() && !output.delete()) {
                throw new IOException(Text.of("无法清理旧自定义语音 catalog"));
            }
            return;
        }
        writeCatalog(output, replacements, durations);
    }

    static File catalogFile(Context context) {
        return new File(context.getFilesDir(), "betterendfieldnext/catalog/" + CATALOG_FILE);
    }

    static void materialize(Context context) throws IOException {
        File output = catalogFile(context);
        try (InputStream source = OverlaySettingsClient.openCustomVoiceCatalog(context)) {
            if (source == null) {
                Files.deleteIfExists(output.toPath());
                return;
            }
            Files.createDirectories(output.getParentFile().toPath());
            File pending = File.createTempFile("voice-custom-", ".tmp", output.getParentFile());
            try {
                Files.copy(source, pending.toPath(), StandardCopyOption.REPLACE_EXISTING);
                Files.move(pending.toPath(), output.toPath(),
                        StandardCopyOption.ATOMIC_MOVE, StandardCopyOption.REPLACE_EXISTING);
            } finally {
                Files.deleteIfExists(pending.toPath());
            }
        }
    }

    private static void unpack(InputStream input, File staging) throws IOException {
        long total = 0;
        byte[] buffer = new byte[64 * 1024];
        Set<String> seen = new HashSet<>();
        try (ZipInputStream zip = new ZipInputStream(new BufferedInputStream(input))) {
            ZipEntry entry;
            while ((entry = zip.getNextEntry()) != null) {
                String name = entry.getName().replace('\\', '/');
                if (entry.isDirectory() && name.endsWith("/")) {
                    name = name.substring(0, name.length() - 1);
                }
                if (name.isEmpty() || name.startsWith("/") ||
                        name.matches("^[A-Za-z]:.*")) {
                    throw new IOException(Text.of("语音包包含非法路径"));
                }
                for (String segment : name.split("/")) {
                    if ("..".equals(segment) || ".".equals(segment)) {
                        throw new IOException(Text.of("语音包路径越出包目录"));
                    }
                }
                if (!seen.add(name.toLowerCase(Locale.ROOT))) {
                    throw new IOException(Text.of("语音包包含重复路径：") + name);
                }
                File target = new File(staging, name);
                String rootPath = staging.getCanonicalPath() + File.separator;
                if (!target.getCanonicalPath().startsWith(rootPath)) {
                    throw new IOException(Text.of("语音包路径越出包目录"));
                }
                if (entry.isDirectory()) {
                    if (!target.isDirectory() && !target.mkdirs()) {
                        throw new IOException(Text.of("无法创建语音包目录"));
                    }
                } else {
                    File parent = target.getParentFile();
                    if (parent == null || (!parent.isDirectory() && !parent.mkdirs())) {
                        throw new IOException(Text.of("无法创建语音文件目录"));
                    }
                    try (OutputStream output = new BufferedOutputStream(
                            new FileOutputStream(target))) {
                        int count;
                        while ((count = zip.read(buffer)) >= 0) {
                            total += count;
                            if (total > MAX_ARCHIVE_BYTES) {
                                throw new IOException(Text.of("语音包解压后超过 2 GiB"));
                            }
                            output.write(buffer, 0, count);
                        }
                    }
                }
                zip.closeEntry();
            }
        }
    }

    private static void validateManifest(
            JSONObject manifest,
            File directory,
            Context moduleContext) throws Exception {
        if (manifest.optInt("schemaVersion") != 1 ||
                !PACKAGE_KIND.equals(manifest.optString("kind")) ||
                !SAFE_ID.matcher(manifest.optString("id")).matches() ||
                manifest.optString("name").isBlank() ||
                manifest.optString("version").isBlank()) {
            throw new IOException(Text.of("语音包清单头无效"));
        }
        JSONArray entries = manifest.optJSONArray("entries");
        if (entries == null || entries.length() == 0) {
            throw new IOException(Text.of("语音包没有替换条目"));
        }
        Set<String> identities = new HashSet<>();
        for (int index = 0; index < entries.length(); ++index) {
            JSONObject item = entries.getJSONObject(index);
            String characterId = item.optString("characterId");
            String voiceId = item.optString("voiceId");
            String file = item.optString("file");
            double duration = item.optDouble("durationSeconds", Double.NaN);
            if (characterId.isBlank() || voiceId.isBlank() || file.isBlank() ||
                    !Double.isFinite(duration) || duration <= 0 || duration > 3600 ||
                    !identities.add((characterId + "\0" + voiceId).toLowerCase(Locale.ROOT))) {
                throw new IOException(Text.of("语音包条目无效或重复：") + voiceId);
            }
            if (!file.startsWith("audio/")) {
                throw new IOException(Text.of("音频文件必须位于 audio/ 目录：") + file);
            }
            resolveFile(directory, file);
            resolveSources(moduleContext, characterId, voiceId);
        }
    }

    private static List<SourceMedia> resolveSources(
            Context moduleContext,
            String characterId,
            String voiceId) throws Exception {
        JSONObject index = new JSONObject(
                new String(readAsset(moduleContext, INDEX_ASSET), StandardCharsets.UTF_8));
        int schema = index.getInt("schemaVersion");
        if (schema != 2 ||
                !"betterendfield-voice-catalog-index".equals(index.optString("kind"))) {
            throw new IOException(Text.of("语音索引不支持语音包条目映射"));
        }
        Map<RouteKey, Boolean> sources = new TreeMap<>();
        JSONArray catalogs = index.getJSONArray("catalogs");
        for (int catalogIndex = 0; catalogIndex < catalogs.length(); ++catalogIndex) {
            JSONObject catalog = catalogs.getJSONObject(catalogIndex);
            if (!characterId.equalsIgnoreCase(catalog.optString("characterId"))) continue;
            JSONObject voiceSources = catalog.optJSONObject("voiceSources");
            JSONArray encoded = catalog.optJSONArray("routes");
            if (voiceSources == null || encoded == null ||
                    !voiceSources.has(voiceId)) continue;
            Set<Long> targets = new HashSet<>();
            JSONArray targetIds = voiceSources.getJSONArray(voiceId);
            for (int targetIndex = 0; targetIndex < targetIds.length(); ++targetIndex) {
                targets.add(targetIds.getLong(targetIndex) & UINT32_MAX);
            }
            if (encoded.length() % 3 != 0) {
                throw new IOException(Text.of("语音索引路由数据损坏"));
            }
            for (int offset = 0; offset < encoded.length(); offset += 3) {
                int sourceLanguage = encoded.getInt(offset);
                long sourceId = encoded.getLong(offset + 1) & UINT32_MAX;
                long targetId = encoded.getLong(offset + 2) & UINT32_MAX;
                if (sourceLanguage < 0 || sourceLanguage >= LANGUAGES.length) continue;
                if (targets.contains(targetId)) {
                    sources.put(new RouteKey(sourceLanguage, sourceId), true);
                }
            }
        }
        if (sources.isEmpty()) {
            throw new IOException(Text.of("语音索引中没有该角色和语音条目：") +
                    characterId + " / " + voiceId);
        }
        List<SourceMedia> result = new ArrayList<>();
        for (RouteKey key : sources.keySet()) {
            result.add(new SourceMedia(key.language(), key.mediaId()));
        }
        return result;
    }

    private static void writeCatalog(
            File output,
            List<Replacement> replacements,
            Map<String, Float> durations) throws Exception {
        TreeMap<RouteKey, Replacement> routes = new TreeMap<>();
        for (Replacement replacement : replacements) {
            for (SourceMedia source : replacement.sources()) {
                RouteKey key = new RouteKey(source.language(), source.mediaId());
                Replacement previous = routes.putIfAbsent(key, replacement);
                if (previous != null && !previous.voiceId().equalsIgnoreCase(replacement.voiceId())) {
                    throw new IOException(Text.of("语音包之间存在 Media ID 冲突：") +
                            previous.voiceId() + " / " + replacement.voiceId());
                }
            }
        }
        List<Replacement> payloads = replacements.stream()
                .distinct()
                .sorted(Comparator.comparing(Replacement::voiceId, String.CASE_INSENSITIVE_ORDER))
                .collect(Collectors.toList());
        Map<Replacement, Long> offsets = new HashMap<>();
        Map<Replacement, Long> sizes = new HashMap<>();
        long cursor = HEADER_SIZE + (long) ENTRY_SIZE * routes.size();
        for (Replacement replacement : payloads) {
            offsets.put(replacement, cursor);
            long size = replacement.audio().length();
            if (size <= 0 || size > UINT32_MAX) {
                throw new IOException(Text.of("自定义语音文件大小不受支持：") +
                        replacement.audio().getName());
            }
            sizes.put(replacement, size);
            cursor = Math.addExact(cursor, size);
        }
        if (cursor > UINT32_MAX) {
            throw new IOException(Text.of("自定义语音 catalog 超出 32 位偏移范围"));
        }
        long durationOffset = cursor;
        File temporary = new File(output.getPath() + ".tmp");
        try {
            try (FileOutputStream raw = new FileOutputStream(temporary);
                 BufferedOutputStream stream = new BufferedOutputStream(raw, 1024 * 1024)) {
                stream.write("BEVCAT01".getBytes(StandardCharsets.US_ASCII));
                writeU16(stream, CATALOG_VERSION);
                writeU16(stream, 0xffff);
                writeU32(stream, routes.size());
                writeU32(stream, durationOffset);
                writeU64(stream, HEADER_SIZE);
                writeU64(stream, HEADER_SIZE + (long) ENTRY_SIZE * routes.size());
                for (Map.Entry<RouteKey, Replacement> route : routes.entrySet()) {
                    Replacement replacement = route.getValue();
                    long mediaId = route.getKey().mediaId();
                    writeU32(stream, mediaId);
                    writeU32(stream, mediaId);
                    writeU64(stream, offsets.get(replacement));
                    writeU32(stream, sizes.get(replacement));
                    writeU32(stream, route.getKey().language());
                }
                byte[] buffer = new byte[64 * 1024];
                for (Replacement replacement : payloads) {
                    try (InputStream input = new BufferedInputStream(
                            new FileInputStream(replacement.audio()))) {
                        int count;
                        while ((count = input.read(buffer)) >= 0) stream.write(buffer, 0, count);
                    }
                }
                writeU32(stream, durations.size());
                for (Map.Entry<String, Float> duration : durations.entrySet()) {
                    byte[] identity = duration.getKey().getBytes(StandardCharsets.UTF_8);
                    writeU32(stream, identity.length);
                    stream.write(identity);
                    writeF32(stream, duration.getValue());
                }
                stream.flush();
                raw.getFD().sync();
            }
            Files.move(temporary.toPath(), output.toPath(),
                    StandardCopyOption.REPLACE_EXISTING);
        } finally {
            if (temporary.exists()) temporary.delete();
        }
    }

    private static JSONObject readManifest(File directory) throws Exception {
        File file = new File(directory, "manifest.json");
        if (!file.isFile() || file.length() > 4 * 1024 * 1024) {
            throw new IOException(Text.of("语音包缺少有效的 manifest.json"));
        }
        return new JSONObject(new String(readFile(file), StandardCharsets.UTF_8));
    }

    private static File resolveFile(File root, String relative) throws IOException {
        String normalized = relative.replace('\\', '/');
        if (normalized.startsWith("/") || normalized.matches("^[A-Za-z]:.*")) {
            throw new IOException(Text.of("语音包文件路径必须是相对路径"));
        }
        for (String segment : normalized.split("/")) {
            if (segment.isEmpty() || ".".equals(segment) || "..".equals(segment)) {
                throw new IOException(Text.of("语音包包含非法文件路径"));
            }
        }
        File target = new File(root, normalized);
        String prefix = root.getCanonicalPath() + File.separator;
        if (!target.getCanonicalPath().startsWith(prefix) || !target.isFile()) {
            throw new IOException(Text.of("语音包引用的文件不存在：") + relative);
        }
        return target;
    }

    private static byte[] readAsset(Context context, String name) throws IOException {
        try (InputStream input = GameResourceStore.openCore(context, name);
             ByteArrayOutputStream output = new ByteArrayOutputStream()) {
            byte[] buffer = new byte[8192];
            for (int count; (count = input.read(buffer)) != -1;) output.write(buffer, 0, count);
            return output.toByteArray();
        }
    }

    private static byte[] readFile(File file) throws IOException {
        if (file.length() > Integer.MAX_VALUE) throw new IOException("manifest too large");
        byte[] bytes = new byte[(int) file.length()];
        try (InputStream input = new FileInputStream(file)) {
            int offset = 0;
            while (offset < bytes.length) {
                int count = input.read(bytes, offset, bytes.length - offset);
                if (count < 0) throw new IOException("manifest truncated");
                offset += count;
            }
        }
        return bytes;
    }

    private static File packagesRoot(Context context) {
        return new File(context.getFilesDir(), "betterendfieldnext/voice-packs");
    }

    private static File packageDirectory(Context context, String id) {
        return new File(packagesRoot(context), id);
    }

    private static boolean deleteTree(File file) {
        File[] children = file.listFiles();
        if (children != null) {
            for (File child : children) if (!deleteTree(child)) return false;
        }
        return file.delete();
    }

    private static void writeU16(OutputStream output, long value) throws IOException {
        output.write((int) value & 0xff);
        output.write((int) (value >>> 8) & 0xff);
    }

    private static void writeU32(OutputStream output, long value) throws IOException {
        output.write((int) value & 0xff);
        output.write((int) (value >>> 8) & 0xff);
        output.write((int) (value >>> 16) & 0xff);
        output.write((int) (value >>> 24) & 0xff);
    }

    private static void writeU64(OutputStream output, long value) throws IOException {
        writeU32(output, value);
        writeU32(output, value >>> 32);
    }

    private static void writeF32(OutputStream output, float value) throws IOException {
        writeU32(output, Float.floatToRawIntBits(value) & UINT32_MAX);
    }
}
