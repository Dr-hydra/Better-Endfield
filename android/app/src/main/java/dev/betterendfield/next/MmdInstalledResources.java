package dev.betterendfield.next;

import android.content.Context;
import java.io.*;
import java.util.HashSet;
import java.nio.file.Files;
import java.nio.charset.StandardCharsets;
import java.util.function.Consumer;
import org.json.*;

/** Prepare immutable works outside the Unity frame; incomplete works stay invisible. */
final class MmdInstalledResources {
    static void prepare(Context context, String index, BemInstalledResources.Source source,
                        Consumer<String> log) throws Exception {
        File root = new File(context.getFilesDir(), "betterendfieldnext/mmd");
        if (Files.isSymbolicLink(root.toPath()) || Files.isSymbolicLink(root.getParentFile().toPath()))
            throw new IOException("Invalid MMD directory");
        if (!root.isDirectory() && !root.mkdirs()) throw new IOException("Cannot create MMD directory");
        HashSet<String> advertised = new HashSet<>();
        JSONArray works = new JSONArray(index);
        if (works.length() > 512) throw new IOException("Too many MMD works");
        boolean reliable = true;
        for (int i = 0; i < works.length(); i++) {
            String folderName = "#" + i;
            File stage = null;
            try {
                JSONObject work = works.getJSONObject(i);
                String generation = work.getString("generation");
                if (!work.getString("folder").equals(generation) || !generation.matches("[a-f0-9-]{36}")
                        || advertised.contains(generation)) throw new IOException("Invalid MMD generation");
                folderName = generation;
                String revision = work.optString("revision", "");
                if (!revision.isEmpty() && !revision.matches("[a-f0-9-]{36}")) throw new IOException("Invalid MMD revision");
                String prefix = "mmd-" + generation + "-" + (revision.isEmpty() ? "" : revision + "-");
                File folder = new File(root, folderName);
                if (Files.isSymbolicLink(folder.toPath())) throw new IOException("Invalid MMD folder");
                stage = new File(root.getParentFile(), ".mmd-stage-" + generation);
                JSONArray files = work.getJSONArray("files");
                if (files.length() < 2 || files.length() > 32) throw new IOException("Invalid MMD file count");
                File marker = new File(folder, ".revision");
                boolean complete = folder.isDirectory() && (revision.isEmpty() ? !marker.exists()
                        : !Files.isSymbolicLink(marker.toPath()) && marker.isFile() && marker.length() == revision.length()
                        && revision.equals(new String(Files.readAllBytes(marker.toPath()), StandardCharsets.US_ASCII)));
                boolean set = false;
                HashSet<String> names = new HashSet<>();
                long total = 0;
                for (int j = 0; j < files.length(); j++) {
                    JSONObject file = files.getJSONObject(j);
                    String name = file.getString("name"), remote = file.getString("remote");
                    long size = file.getLong("bytes"); total += size;
                    MmdInstaller.requirePlainName(name);
                    if (!names.add(name) || !FrameworkSettings.validMmdRemote(remote)
                            || !remote.equals(prefix + name) || name.equals(".revision")
                            || size <= 0 || size > 512L * 1024 * 1024 || total > 1024L * 1024 * 1024)
                        throw new IOException("Invalid MMD payload");
                    set |= "set.ini".equals(name);
                    File cached = new File(folder, name);
                    complete &= !Files.isSymbolicLink(cached.toPath()) && cached.isFile() && cached.length() == size;
                }
                if (!set) throw new IOException("Missing set.ini");
                if (!complete) {
                    deleteOwned(stage);
                    if (!stage.mkdir()) throw new IOException("Cannot create work staging directory");
                    for (int j = 0; j < files.length(); j++) {
                        JSONObject file = files.getJSONObject(j);
                        long size = file.getLong("bytes"), length = 0;
                        try (InputStream in = source.open(file.getString("remote"));
                             FileOutputStream out = new FileOutputStream(new File(stage, file.getString("name")))) {
                            byte[] buffer = new byte[65536]; int count;
                            while ((count = in.read(buffer)) != -1) {
                                length += count;
                                if (length > size) throw new IOException("MMD payload exceeds declared size");
                                out.write(buffer, 0, count);
                            }
                            if (length != size) throw new IOException("Truncated MMD payload");
                            out.getFD().sync();
                        }
                    }
                    if (!revision.isEmpty())
                        Files.write(new File(stage, ".revision").toPath(), revision.getBytes(StandardCharsets.US_ASCII));
                    File previous = new File(root.getParentFile(), ".mmd-previous-" + generation);
                    if (folder.exists()) {
                        deleteOwned(previous);
                        AtomicFiles.publishDirectory(folder.toPath(), previous.toPath());
                    }
                    try {
                        AtomicFiles.publishDirectory(stage.toPath(), folder.toPath());
                    } catch (IOException error) {
                        if (previous.isDirectory()) AtomicFiles.publishDirectory(previous.toPath(), folder.toPath());
                        throw error;
                    }
                    deleteOwned(previous);
                }
                advertised.add(folderName);
            } catch (Exception error) {
                log.accept("MMD work unavailable " + folderName + ": " + error);
                reliable = false;
            } finally { if (stage != null) deleteOwned(stage); }
        }
        // Called before runtime startup: withdrawn works must not appear in the library.
        File[] folders = root.listFiles();
        if (reliable && folders != null) for (File folder : folders)
            if (folder.getName().matches("[a-f0-9-]{36}") && !advertised.contains(folder.getName())) deleteOwned(folder);
        log.accept("MMD works prepared: " + advertised.size());
    }
    private static void deleteOwned(File file) {
        if (java.nio.file.Files.isSymbolicLink(file.toPath())) { file.delete(); return; }
        File[] children = file.listFiles();
        if (children != null) for (File child : children) deleteOwned(child);
        file.delete();
    }
}
