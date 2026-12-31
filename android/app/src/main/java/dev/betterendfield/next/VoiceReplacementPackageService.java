package dev.betterendfield.next;

import android.content.Context;

import org.json.JSONArray;
import org.json.JSONObject;

import java.io.BufferedInputStream;
import java.io.BufferedOutputStream;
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
    private static final int HEADER_SIZE = 36;
    private static final int ENTRY_SIZE = 24;
    private static final long UINT32_MAX = 0xffff_ffffL;
    private static final long MAX_ARCHIVE_BYTES = 2L * 1024 * 1024 * 1024;
    private static final Pattern SAFE_ID = Pattern.compile("[a-zA-Z0-9._-]{0,127}[a-zA-Z0-9_-]");
    private static final String[] LANGUAGES = {
            "Chinese", "English", "Japanese", "Korean"
    };

    record VoicePack(String id, String name, String version, boolean enabled,
                     int entryCount, int effectiveCount, String error) {}

    private record Selection(List<String> order, Set<String> enabled) {
        static Selection load(Context context) {
            return new Selection(ModuleSettings.getVoicePackOrder(context),
                    new HashSet<>(ModuleSettings.getVoiceReplacementPacks(context)));
        }

        List<String> active() {
            return order.stream().filter(enabled::contains).collect(Collectors.toList());
        }
    }

    private record Replacement(
            String voiceId,
            File audio,
            float duration,
            List<SourceMedia> sources,
            ExternalVoice external) {}

    private record ExternalVoice(String path, int audioDialogKey, int codec, long externalEventId) {}

    // Parse each index once per operation, even for a full character pack.
    private static final class VoiceIndex {
        private final Context context;
        private GameResourceStore.Snapshot core;
        private JSONObject characters;
        private JSONArray catalogs;

        VoiceIndex(Context context) { this.context = context; }

        private byte[] asset(String path) throws Exception {
            if (core == null) {
                core = GameResourceStore.resolveCore(context);
                if (core == null) core = GameResourceStore.ensureBundledCore(context);
            }
            return readFile(core.file(path));
        }

        ExternalVoice external(String character, String voice) throws Exception {
            if (!voice.startsWith(character + "_")) return null;
            if (characters == null) {
                byte[] bytes;
                try {
                    bytes = asset("voice/custom-voices.json");
                } catch (IOException missing) {
                    // Older core packs have no unified index.
                    characters = new JSONObject();
                    return null;
                }
                JSONObject index = new JSONObject(new String(bytes, StandardCharsets.UTF_8));
                if (index.getInt("schemaVersion") != 1 ||
                        !"betterendfield-custom-voices".equals(index.getString("kind"))) {
                    throw new IOException(Text.of("自定义语音索引无效。"));
                }
                characters = index.getJSONObject("characters");
            }
            JSONObject lines = characters.optJSONObject(character);
            JSONObject item = lines == null ? null : lines.optJSONObject(voice);
            return item == null || !item.has("path") ? null : new ExternalVoice(item.getString("path"),
                    item.getInt("audioDialogKey"), item.getInt("codec"), item.optLong("externalEventId"));
        }

        JSONArray catalogs() throws Exception {
            if (catalogs == null) {
                JSONObject index = new JSONObject(new String(asset("voice/" + INDEX_ASSET),
                        StandardCharsets.UTF_8));
                if (index.getInt("schemaVersion") != 2 ||
                        !"betterendfield-voice-catalog-index".equals(index.optString("kind"))) {
                    throw new IOException(Text.of("语音索引不支持语音包条目映射"));
                }
                catalogs = index.getJSONArray("catalogs");
            }
            return catalogs;
        }
    }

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

    static synchronized List<VoicePack> list(Context context) {
        Selection selection = Selection.load(context);
        List<VoicePack> packs = new ArrayList<>();
        Set<String> claimed = new HashSet<>();
        for (String id : selection.order()) {
            boolean enabled = selection.enabled().contains(id);
            try {
                JSONObject manifest = installedManifest(context, id);
                JSONArray entries = manifest.getJSONArray("entries");
                File folder = packageDirectory(context, id);
                String name = manifest.getString("name"), version = manifest.getString("version");
                Set<String> owned = new HashSet<>();
                if (enabled) for (int i = 0; i < entries.length(); ++i) {
                    JSONObject entry = entries.getJSONObject(i);
                    String voice = entry.getString("voiceId").toLowerCase(Locale.ROOT);
                    if (!claimed.contains(voice)) {
                        resolveFile(folder, entry.getString("file"));
                        owned.add(voice);
                    }
                }
                claimed.addAll(owned);
                packs.add(new VoicePack(id, name, version, enabled, entries.length(), owned.size(), ""));
            } catch (Exception invalid) {
                String reason = invalid.getMessage();
                packs.add(new VoicePack(id, id, "", enabled, 0, 0,
                        reason == null ? Text.of("语音包清单头无效") : reason));
            }
        }
        return packs;
    }

    static synchronized void setEnabled(Context context, String id, boolean enabled) throws Exception {
        Selection selection = Selection.load(context);
        if (!selection.order().contains(id)) throw new IOException(Text.of("找不到已安装的语音包。"));
        if (enabled == selection.enabled().contains(id)) return;
        if (enabled) selection.enabled().add(id);
        else selection.enabled().remove(id);
        commit(context, context, selection, enabled ? id : null);
    }

    static synchronized void move(Context context, String id, int shift) throws Exception {
        Selection selection = Selection.load(context);
        int from = selection.order().indexOf(id);
        if (from < 0) throw new IOException(Text.of("找不到已安装的语音包。"));
        int to = from + Integer.signum(shift);
        if (to == from || to < 0 || to >= selection.order().size()) return;
        java.util.Collections.swap(selection.order(), from, to);
        commit(context, context, selection, null);
    }

    static synchronized String install(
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
            validateManifest(manifest);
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
            try {
                Selection selection = Selection.load(context);
                if (!selection.order().contains(id)) {
                    selection.order().add(0, id);
                    selection.enabled().add(id);
                }
                commit(context, moduleContext, selection, id);
            } catch (Exception error) {
                if (!destination.renameTo(staging) || (previous.exists() && !previous.renameTo(destination))) {
                    throw new IOException(Text.of("无法恢复原语音包"), error);
                }
                throw error;
            }
            if (previous.exists()) deleteTree(previous);
            return manifest.getString("name");
        } finally {
            if (staging.exists()) deleteTree(staging);
        }
    }

    static synchronized void remove(Context context, String id) throws Exception {
        Selection selection = Selection.load(context);
        if (!selection.order().remove(id)) return;
        selection.enabled().remove(id);
        commit(context, context, selection, null);
        if (!SAFE_ID.matcher(id).matches()) return;
        File directory = packageDirectory(context, id);
        if (directory.exists() && !deleteTree(directory)) {
            throw new IOException(Text.of("无法删除语音包目录"));
        }
    }

    private static final class InvalidPack extends IOException {
        InvalidPack(String reason) { super(reason); }
        InvalidPack(String reason, Exception cause) { super(reason, cause); }
    }

    private static JSONObject installedManifest(Context context, String id) throws Exception {
        if (!SAFE_ID.matcher(id).matches()) throw new InvalidPack(Text.of("语音包清单头无效"));
        File directory = packageDirectory(context, id);
        if (Files.isSymbolicLink(directory.toPath())) throw new InvalidPack(Text.of("语音包包含非法路径"));
        try {
            JSONObject manifest = readManifest(directory);
            validateManifest(manifest);
            if (!id.equals(manifest.getString("id"))) throw new InvalidPack(Text.of("语音包清单头无效"));
            return manifest;
        } catch (org.json.JSONException invalid) {
            throw new InvalidPack(Text.of("语音包清单 JSON 无效。"), invalid);
        }
    }

    private static void commit(Context context, Context moduleContext, Selection selection,
            String requiredId) throws Exception {
        String previous = revision(FrameworkSettings.open(context).getAll());
        String revision = java.util.UUID.randomUUID().toString();
        File output = managerCatalog(context, revision);
        Files.createDirectories(output.getParentFile().toPath());
        boolean committed = false;
        try {
            // Each catalog is immutable once addressed by a preference snapshot.
            // The old file remains available until the new snapshot commits.
            prepare(moduleContext, selection, requiredId, output);
            ModuleSettings.saveVoicePacks(context, selection.order(), selection.active(), output.isFile() ? revision : "");
            committed = true;
        } finally {
            if (!committed) output.delete();
        }
        // Cleanup failure must never roll back an already advertised generation.
        if (!previous.isEmpty()) try {
            Files.deleteIfExists(managerCatalog(context, previous).toPath());
        } catch (IOException | SecurityException stale) {
            AppLog.w("BetterEndfieldNext.Voice", "Retired voice catalog cleanup deferred", stale);
        }
    }

    private static void prepare(Context moduleContext, Selection selection, String requiredId,
            File staged) throws Exception {
        List<Replacement> replacements = new ArrayList<>();
        Map<String, Float> durations = new TreeMap<>();
        VoiceIndex voiceIndex = new VoiceIndex(moduleContext);
        for (String id : selection.order()) {
            boolean enabled = selection.enabled().contains(id);
            boolean required = id.equals(requiredId);
            if (!enabled && !required) continue;
            List<Replacement> batch = new ArrayList<>();
            try {
                JSONObject manifest = installedManifest(moduleContext, id);
                File directory = packageDirectory(moduleContext, id);
                JSONArray entries = manifest.getJSONArray("entries");
                for (int index = 0; index < entries.length(); ++index) {
                    JSONObject item = entries.getJSONObject(index);
                    String voiceId = item.getString("voiceId").toLowerCase(Locale.ROOT);
                    if (!required && durations.containsKey(voiceId)) continue;
                    File audio = resolveFile(directory, item.getString("file"));
                    String character = item.getString("characterId").toLowerCase(Locale.ROOT);
                    ExternalVoice external = voiceIndex.external(character, voiceId);
                    List<SourceMedia> sources = external != null ? List.of() :
                            resolveSources(voiceIndex.catalogs(), character, voiceId);
                    float duration = (float) item.getDouble("durationSeconds");
                    if (enabled) batch.add(new Replacement(voiceId, audio, duration, sources, external));
                }
            } catch (InvalidPack damaged) {
                if (required) throw damaged;
                // A broken existing pack stays visible and removable. No partial
                // claims from it may suppress a valid lower-priority pack.
                continue;
            }
            for (Replacement replacement : batch) {
                if (durations.putIfAbsent(replacement.voiceId(), replacement.duration()) == null)
                    replacements.add(replacement);
            }
        }
        if (!replacements.isEmpty()) writeCatalog(staged, replacements, durations);
    }

    static String revision(Map<String, ?> settings) {
        if (!(settings.get(ModuleSettings.VOICE_REPLACEMENT_PACKS) instanceof String active) || active.isBlank()) return "";
        if (!settings.containsKey(ModuleSettings.VOICE_CATALOG_REVISION)) return "legacy";
        return settings.get(ModuleSettings.VOICE_CATALOG_REVISION) instanceof String value &&
                ("legacy".equals(value) || value.matches("[a-f0-9-]{36}")) ? value : "";
    }

    static File managerCatalog(Context context, String revision) throws IOException {
        if (!"legacy".equals(revision) && !revision.matches("[a-f0-9-]{36}"))
            throw new IOException("Invalid voice catalog revision");
        String name = "legacy".equals(revision) ? CATALOG_FILE : "voice.custom." + revision + ".becat";
        return GameResourceStore.inside(context.getFilesDir(), "betterendfieldnext/catalog/" + name);
    }

    static boolean materialize(Context context, String revision) throws IOException {
        if (revision.isEmpty()) return false;
        File output = GameResourceStore.inside(context.getFilesDir(), "betterendfieldnext/catalog/" + CATALOG_FILE);
        try (var source = OverlaySettingsClient.openCustomVoiceCatalog(context, revision)) {
            if (source == null) return false;
            Files.createDirectories(output.getParentFile().toPath());
            File pending = File.createTempFile("voice-custom-", ".tmp", output.getParentFile());
            try {
                if (source.length < HEADER_SIZE ||
                        Files.copy(source, pending.toPath(), StandardCopyOption.REPLACE_EXISTING) != source.length)
                    throw new IOException("Truncated custom voice catalog");
                Files.move(pending.toPath(), output.toPath(),
                        StandardCopyOption.ATOMIC_MOVE, StandardCopyOption.REPLACE_EXISTING);
                return true;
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

    private static void validateManifest(JSONObject manifest) throws Exception {
        if (manifest.optInt("schemaVersion") != 1 ||
                !PACKAGE_KIND.equals(manifest.optString("kind")) ||
                !(manifest.opt("id") instanceof String id) || !SAFE_ID.matcher(id).matches() ||
                !(manifest.opt("name") instanceof String name) || name.isBlank() ||
                !(manifest.opt("version") instanceof String version) || version.isBlank()) {
            throw new InvalidPack(Text.of("语音包清单头无效"));
        }
        JSONArray entries = manifest.optJSONArray("entries");
        if (entries == null || entries.length() == 0) {
            throw new InvalidPack(Text.of("语音包没有替换条目"));
        }
        Set<String> identities = new HashSet<>();
        for (int index = 0; index < entries.length(); ++index) {
            JSONObject item = entries.getJSONObject(index);
            String characterId = item.optString("characterId");
            String voiceId = item.optString("voiceId");
            String file = item.optString("file");
            double duration = item.optDouble("durationSeconds", Double.NaN);
            if (!(item.opt("characterId") instanceof String) || !(item.opt("voiceId") instanceof String) ||
                    !(item.opt("file") instanceof String) || !(item.opt("durationSeconds") instanceof Number) ||
                    characterId.isBlank() || voiceId.isBlank() || file.isBlank() ||
                    !Double.isFinite(duration) || duration <= 0 || duration > 3600 ||
                    !identities.add((characterId + "\0" + voiceId).toLowerCase(Locale.ROOT))) {
                throw new InvalidPack(Text.of("语音包条目无效或重复：") + voiceId);
            }
            if (!file.startsWith("audio/")) {
                throw new InvalidPack(Text.of("音频文件必须位于 audio/ 目录：") + file);
            }
        }
    }

    private static List<SourceMedia> resolveSources(
            JSONArray catalogs,
            String characterId,
            String voiceId) throws Exception {
        Map<RouteKey, Boolean> sources = new TreeMap<>();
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
                .sorted(Comparator.comparing(Replacement::voiceId))
                .collect(Collectors.toList());
        long externalCount = payloads.stream().filter(item -> item.external() != null).count();
        Map<Replacement, Long> offsets = new HashMap<>();
        Map<Replacement, Long> sizes = new HashMap<>();
        long cursor = HEADER_SIZE + (long) ENTRY_SIZE * routes.size();
        for (Replacement replacement : payloads) {
            if (externalCount > 0) cursor = (cursor + 15L) & ~15L;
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
        try (FileOutputStream raw = new FileOutputStream(output);
             BufferedOutputStream stream = new BufferedOutputStream(raw, 1024 * 1024)) {
            stream.write("BEVCAT01".getBytes(StandardCharsets.US_ASCII));
            writeU16(stream, externalCount == 0 ? 3 : 4);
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
            long position = HEADER_SIZE + (long) ENTRY_SIZE * routes.size();
            for (Replacement replacement : payloads) {
                int pad = Math.toIntExact(offsets.get(replacement) - position);
                if (pad != 0) stream.write(new byte[pad]);
                try (InputStream input = new BufferedInputStream(
                        new FileInputStream(replacement.audio()))) {
                    int count;
                    long copied = 0;
                    while ((count = input.read(buffer)) >= 0) {
                        copied += count;
                        if (copied > sizes.get(replacement)) throw new IOException(Text.of("文件不完整"));
                        stream.write(buffer, 0, count);
                    }
                    if (copied != sizes.get(replacement)) throw new IOException(Text.of("文件不完整"));
                }
                position = offsets.get(replacement) + sizes.get(replacement);
            }
            writeU32(stream, durations.size());
            for (Map.Entry<String, Float> duration : durations.entrySet()) {
                byte[] identity = duration.getKey().getBytes(StandardCharsets.UTF_8);
                writeU32(stream, identity.length);
                stream.write(identity);
                writeF32(stream, duration.getValue());
            }
            if (externalCount > 0) {
                writeU32(stream, externalCount);
                for (Replacement replacement : payloads) {
                    ExternalVoice external = replacement.external();
                    if (external == null) continue;
                    byte[] path = external.path().getBytes(StandardCharsets.UTF_8);
                    writeU32(stream, path.length);
                    stream.write(path);
                    writeU32(stream, external.audioDialogKey());
                    writeU32(stream, external.codec());
                    writeU32(stream, external.externalEventId());
                    writeU64(stream, offsets.get(replacement));
                    writeU32(stream, sizes.get(replacement));
                }
            }
            stream.flush();
            raw.getFD().sync();
        }
    }

    private static JSONObject readManifest(File directory) throws Exception {
        File file = new File(directory, "manifest.json");
        if (Files.isSymbolicLink(file.toPath()) || !file.isFile() || file.length() > 4 * 1024 * 1024) {
            throw new InvalidPack(Text.of("语音包缺少有效的 manifest.json"));
        }
        try {
            return new JSONObject(new String(readFile(file), StandardCharsets.UTF_8));
        } catch (org.json.JSONException error) {
            throw new InvalidPack(Text.of("语音包清单 JSON 无效。"), error);
        }
    }

    private static File resolveFile(File root, String relative) throws IOException {
        String normalized = relative.replace('\\', '/');
        if (normalized.startsWith("/") || normalized.matches("^[A-Za-z]:.*")) {
            throw new InvalidPack(Text.of("语音包文件路径必须是相对路径"));
        }
        for (String segment : normalized.split("/")) {
            if (segment.isEmpty() || ".".equals(segment) || "..".equals(segment)) {
                throw new InvalidPack(Text.of("语音包包含非法文件路径"));
            }
        }
        File target;
        try {target = GameResourceStore.inside(root, normalized);}
        catch (IOException unsafe) {throw new InvalidPack(Text.of("语音包包含非法文件路径"), unsafe);}
        if (!target.isFile() || target.length() <= 0 || target.length() > UINT32_MAX) {
            throw new InvalidPack(Text.of("语音包引用的文件不存在：") + relative);
        }
        return target;
    }

    private static byte[] readFile(File file) throws IOException {
        if (file.length() > Integer.MAX_VALUE) throw new IOException(Text.of("语音包清单过大"));
        byte[] bytes = new byte[(int) file.length()];
        try (InputStream input = new FileInputStream(file)) {
            int offset = 0;
            while (offset < bytes.length) {
                int count = input.read(bytes, offset, bytes.length - offset);
                if (count < 0) throw new IOException(Text.of("语音包清单不完整"));
                offset += count;
            }
        }
        return bytes;
    }

    private static File packagesRoot(Context context) throws IOException {
        return GameResourceStore.inside(context.getFilesDir(), "betterendfieldnext/voice-packs");
    }

    private static File packageDirectory(Context context, String id) throws IOException {
        return new File(packagesRoot(context), id);
    }

    private static boolean deleteTree(File file) {
        File[] children = Files.isSymbolicLink(file.toPath()) ? null : file.listFiles();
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
