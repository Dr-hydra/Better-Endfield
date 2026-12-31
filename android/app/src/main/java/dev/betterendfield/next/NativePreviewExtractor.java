package dev.betterendfield.next;

import android.content.Context;
import android.content.pm.PackageManager;
import android.os.Environment;
import android.util.Log;

import org.json.JSONObject;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.LinkedHashSet;
import java.util.List;
import java.util.UUID;
import java.util.concurrent.TimeUnit;
import java.util.regex.Pattern;
import java.util.zip.ZipEntry;
import java.util.zip.ZipInputStream;

/**
 * Extracts the original character UI model (skeleton, skinned meshes, textures
 * and clips) directly from the installed game on this device. The extractor is
 * a self-contained .NET payload shipped inside this APK and runs as the
 * superuser so it can read the game's private VFS.
 */
final class NativePreviewExtractor {
    private static final String TAG = "BetterEndfieldNext.Preview";
    private static final String GLOBAL_PACKAGE = "com.gryphline.endfield.gp";
    private static final Pattern CHARACTER = Pattern.compile("chr_[0-9]{4}_[a-z0-9_]+");
    private static final long TIMEOUT_SECONDS = 240;

    private NativePreviewExtractor() {}

    /** Returns the gameAssets root with models/<character>.glb, or "" when unavailable. */
    static synchronized String ensure(Context context, JSONObject entry) {
        try {
            if (!"character".equals(BemOptions.targetKind(entry))) return "";
            String character = BemOptions.targetId(entry);
            if (!CHARACTER.matcher(character).matches()) return "";
            // Android can expose /data/user/0 as /data/data in this process.
            // Normalize only the trusted cache prefix. BemPreviewFiles still
            // rejects links under it when registering and opening the model.
            File root = new File(new File(context.getCacheDir().getCanonicalFile(), "native-preview"), character);
            File model = new File(new File(root, "models"), character + ".glb");
            if (model.isFile() && model.length() > 24) return root.getAbsolutePath();
            File payload = ensurePayload(context);
            File models = new File(root, "models");
            if (!models.isDirectory() && !models.mkdirs()) throw new IOException("Cannot create native preview cache");
            File temporary = new File(models, character + ".glb.tmp");
            File plans = new File(root.getParentFile(), "android-ui-plans.json");
            File log = new File(root, "extract.log");
            try { if (temporary.exists()) temporary.delete(); } catch (SecurityException ignored) {}
            String library = context.getApplicationInfo().nativeLibraryDir;
            String launcher = new File(library, "libbenativepreview.so").getAbsolutePath();
            if (!new File(launcher).isFile()) throw new IOException("Native preview extractor is missing");
            List<String> failures = new ArrayList<>();
            for (String gamePackage : gamePackages(FrameworkSettings.scope(), context.getPackageName())) {
                String sourceDir = gameApk(context, gamePackage);
                if (sourceDir == null || sourceDir.isEmpty()) continue;
                File storage = Environment.getExternalStorageDirectory();
                String vfs = new File(new File(new File(new File(storage, "Android"), "data"), gamePackage), "files/VFS").getAbsolutePath();
                String command =
                        "cd " + quote(payload.getAbsolutePath()) + " && " +
                        "LD_LIBRARY_PATH=" + quote(library) + " MONO_PATH=" + quote(payload.getAbsolutePath()) + " " +
                        quote(launcher) + " " + quote(new File(payload, "BetterEndfield.NativePreview.dll").getAbsolutePath()) +
                        " --export-glb " + quote(character) + " --output-glb " + quote(temporary.getAbsolutePath()) +
                        " --plan-cache " + quote(plans.getAbsolutePath()) +
                        " --game " + quote(vfs) + " --apk " + quote(sourceDir) +
                        " > " + quote(log.getAbsolutePath()) + " 2>&1; rc=$?; " +
                        "if [ $rc -eq 0 ] && [ -s " + quote(temporary.getAbsolutePath()) + " ]; then " +
                        "mv -f " + quote(temporary.getAbsolutePath()) + " " + quote(model.getAbsolutePath()) + "; " +
                        "chown " + android.os.Process.myUid() + ":" + android.os.Process.myUid() + " " + quote(model.getAbsolutePath()) + "; " +
                        "chmod 644 " + quote(model.getAbsolutePath()) + "; fi; " +
                        "chown " + android.os.Process.myUid() + ":" + android.os.Process.myUid() + " " + quote(log.getAbsolutePath()) + " 2>/dev/null; " +
                        "exit $rc";
                String output = runRoot(command);
                if (model.isFile() && model.length() > 24) {
                    Log.i(TAG, "Native preview model ready: " + character + " (" + model.length() + " bytes) from " + gamePackage);
                    return root.getAbsolutePath();
                }
                failures.add(gamePackage + ": " + output.trim());
            }
            Log.w(TAG, "Native preview extraction unavailable: " + failures);
            return "";
        } catch (Exception error) {
            Log.w(TAG, "Native preview extraction unavailable", error);
            return "";
        }
    }

    static List<String> gamePackages(List<String> scope, String self) {
        LinkedHashSet<String> packages = new LinkedHashSet<>();
        for (String name : scope) {
            if (name != null && !name.equals(self) && name.matches("[a-zA-Z][a-zA-Z0-9_]*(?:[.][a-zA-Z][a-zA-Z0-9_]*)+"))
                packages.add(name);
        }
        return packages.isEmpty() ? List.of(DiagnosticsExport.GAME_PACKAGE, GLOBAL_PACKAGE) : new ArrayList<>(packages);
    }

    private static String gameApk(Context context, String name) {
        try {
            return context.getPackageManager().getApplicationInfo(name, 0).sourceDir;
        } catch (PackageManager.NameNotFoundException | SecurityException unavailable) {
            // Only the two default packages are declared in <queries>. A channel
            // added to the framework scope may be invisible to this app.
            if (DiagnosticsExport.GAME_PACKAGE.equals(name) || GLOBAL_PACKAGE.equals(name)) return "";
            return baseApk(runRoot("pm path --user current " + quote(name)));
        }
    }

    static String baseApk(String paths) {
        for (String line : paths.split("\n")) {
            String path = line.trim();
            if (path.startsWith("package:/") && path.endsWith("/base.apk"))
                return path.substring("package:".length());
        }
        return "";
    }

    private static String runRoot(String command) {
        Process process = null;
        try {
            process = new ProcessBuilder("su", "0", "sh", "-c", command).redirectErrorStream(true).start();
            final java.io.InputStream stream = process.getInputStream();
            process.getOutputStream().close();
            StringBuilder output = new StringBuilder();
            Thread reader = new Thread(() -> {
                try (java.io.BufferedReader input = new java.io.BufferedReader(
                        new java.io.InputStreamReader(stream, StandardCharsets.UTF_8))) {
                    String line;
                    int total = 0;
                    while ((line = input.readLine()) != null && total < 8192) {
                        synchronized (output) { output.append(line).append('\n'); }
                        total += line.length() + 1;
                    }
                } catch (IOException ignored) {}
            }, "bem-native-preview-reader");
            reader.setDaemon(true);
            reader.start();
            if (!process.waitFor(TIMEOUT_SECONDS, TimeUnit.SECONDS)) {
                process.destroyForcibly();
                return "extraction timed out";
            }
            reader.join(2000);
            synchronized (output) { return output.toString(); }
        } catch (IOException | InterruptedException unavailable) {
            if (unavailable instanceof InterruptedException) Thread.currentThread().interrupt();
            return "cannot run extractor: " + unavailable.getMessage();
        } finally {
            if (process != null) process.destroy();
        }
    }

    private static File ensurePayload(Context context) throws IOException {
        String version = readAsset(context, "native-preview/payload.version").trim();
        if (!version.matches("[0-9a-f]{8,64}")) throw new IOException("Invalid native preview payload version");
        File base = new File(context.getFilesDir(), "native-preview");
        File root = new File(base, "payload-" + version);
        if (new File(root, ".ready").isFile()) return root;
        synchronized (NativePreviewExtractor.class) {
            if (new File(root, ".ready").isFile()) return root;
            if (!base.isDirectory() && !base.mkdirs()) throw new IOException("Cannot create native preview payload directory");
            File staging = new File(base, "payload-" + version + "-" + UUID.randomUUID().toString().replace("-", ""));
            if (!staging.mkdirs()) throw new IOException("Cannot create native preview payload staging");
            byte[] buffer = new byte[65536];
            try (ZipInputStream archive = new ZipInputStream(context.getAssets().open("native-preview/payload.zip"))) {
                ZipEntry entry;
                while ((entry = archive.getNextEntry()) != null) {
                    if (entry.isDirectory()) continue;
                    String name = entry.getName();
                    if (!name.matches("[A-Za-z0-9_.-]+")) throw new IOException("Invalid native preview payload entry");
                    try (FileOutputStream output = new FileOutputStream(new File(staging, name))) {
                        int count;
                        while ((count = archive.read(buffer)) > 0) output.write(buffer, 0, count);
                    }
                }
            }
            if (!new File(staging, "BetterEndfield.NativePreview.dll").isFile())
                throw new IOException("Native preview payload is incomplete");
            try (FileOutputStream marker = new FileOutputStream(new File(staging, ".ready"))) { marker.write(1); }
            if (!staging.renameTo(root)) {
                // Another thread or a previous partial extraction may have created the target.
                deleteTree(staging);
                if (!new File(root, ".ready").isFile()) throw new IOException("Cannot publish native preview payload");
            }
            return root;
        }
    }

    private static String readAsset(Context context, String name) throws IOException {
        try (InputStream input = context.getAssets().open(name)) {
            java.io.ByteArrayOutputStream output = new java.io.ByteArrayOutputStream();
            byte[] buffer = new byte[256];
            int count;
            while ((count = input.read(buffer)) > 0) output.write(buffer, 0, count);
            return new String(output.toByteArray(), StandardCharsets.UTF_8);
        }
    }

    private static void deleteTree(File file) {
        File[] children = file.listFiles();
        if (children != null) for (File child : children) deleteTree(child);
        file.delete();
    }

    private static String quote(String value) {
        return "'" + value.replace("'", "'\\''") + "'";
    }
}
