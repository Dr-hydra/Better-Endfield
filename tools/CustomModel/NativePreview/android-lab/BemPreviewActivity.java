package dev.betterendfield.next;

import org.json.JSONException;
import org.json.JSONObject;

import java.io.File;
import java.io.IOException;
import java.io.InputStream;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.regex.Pattern;

/** JNI name and package match the production binding. This class is not an Android component. */
public final class BemPreviewActivity {
    public static final Pattern REQUEST = BemPreviewFiles.REQUEST;
    private final BemPreviewFiles files;
    public final int mapped;

    private static native String previewNative(String input, String output, String selection, String parameters,
                                               String resource, String cancel, String gpu) throws IOException;

    public BemPreviewActivity(File privateFiles, File output, File cancel, JSONObject request)
            throws IOException, JSONException {
        File root = privateFiles.getCanonicalFile();
        File input = new File(root, "sample.bem");
        if (!input.isFile() || !input.equals(input.getCanonicalFile()))
            throw new IOException("未找到应用私有目录中的 files/sample.bem。");
        File assets = new File(root, "assets");
        if (!assets.equals(assets.getCanonicalFile())) throw new IOException("Invalid local asset directory.");
        JSONObject reported = request.optJSONObject("gpu");
        JSONObject caps = new JSONObject()
                .put("bc7", reported != null && reported.optBoolean("bc7"))
                .put("astc", reported != null && reported.optBoolean("astc"))
                .put("maxTextureSize", reported == null ? 0 : reported.optInt("maxTextureSize"))
                .put("localAssets", assets.getAbsolutePath());
        // Only GPU capabilities and BEM selections cross from the page. No host path
        // or input asset root is accepted from JavaScript or an Activity extra.
        System.loadLibrary("betterendfieldnext_installer");
        previewNative(input.getAbsolutePath(), output.getAbsolutePath(), request.optString("selection"),
                request.optString("parameters"), request.optString("resource"), cancel.getAbsolutePath(),
                caps.toString());

        files = new BemPreviewFiles(output, "", assets.getAbsolutePath());
        File index = new File(output, "local-files.json");
        int registered = 0;
        if (index.isFile()) {
            if (!index.equals(index.getCanonicalFile())) throw new IOException("Invalid scene index.");
            JSONObject entries = new JSONObject(new String(Files.readAllBytes(index.toPath()), StandardCharsets.UTF_8));
            for (var keys = entries.keys(); keys.hasNext();) {
                String name = keys.next();
                JSONObject entry = entries.getJSONObject(name);
                Object bytes = entry.opt("size");
                if (!(bytes instanceof Integer || bytes instanceof Long) ||
                        !files.register(name, entry.optString("root"), entry.getString("path"),
                                ((Number) bytes).longValue()))
                    throw new IOException("Invalid local asset mapping for " + name);
                registered++;
            }
        }
        mapped = registered;
    }

    public InputStream open(String name) throws IOException {
        return files.open(name);
    }
}
