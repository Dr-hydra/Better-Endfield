package dev.betterendfield.next;

import android.content.res.AssetManager;
import android.net.Uri;
import android.webkit.WebResourceRequest;
import android.webkit.WebResourceResponse;

import java.io.ByteArrayInputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.SequenceInputStream;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.HashMap;
import java.util.Map;
import java.util.UUID;

/** Two virtual origins. The trusted shell is an APK asset, never supplied by the model. */
final class BemWebContent {
    static final String SHELL = "https://panel.invalid/";
    private static final String AUTHOR = "https://author.invalid/";
    private static final String POLICY = "sandbox allow-scripts; default-src 'none'; " +
            "script-src 'unsafe-inline' https://author.invalid; style-src 'unsafe-inline' https://author.invalid; " +
            "img-src data: blob: https://author.invalid; font-src data: https://author.invalid; " +
            "base-uri 'none'; form-action 'none'; frame-ancestors https://panel.invalid";
    private final String scope = UUID.randomUUID().toString() + "/";
    final String base = AUTHOR + scope;
    private final AssetManager assets;
    private final File root;
    private final byte[] prefix;

    BemWebContent(AssetManager assets, File root, UiSkin skin) throws IOException {
        if (Files.isSymbolicLink(root.toPath())) throw new IOException("Invalid panel root");
        this.root = root.getCanonicalFile();
        this.assets = assets;
        String document = "<!doctype html><html lang=\"" + AppLanguage.tag() + "\" data-theme=\"" + skin.key
                + "\"><meta charset=utf-8><meta name=viewport content=\"width=device-width,initial-scale=1\">"
                + "<script>if(!window.structuredClone)window.structuredClone=v=>JSON.parse(JSON.stringify(v));\n";
        try (InputStream sdk = assets.open("bem-panel/bem-sdk.js");
             java.io.ByteArrayOutputStream out = new java.io.ByteArrayOutputStream()) {
            out.write(document.getBytes(StandardCharsets.UTF_8));
            byte[] buffer = new byte[8192];
            for (int count; (count = sdk.read(buffer)) != -1;) out.write(buffer, 0, count);
            out.write("\n</script>".getBytes(StandardCharsets.UTF_8));
            prefix = out.toByteArray();
        }
    }

    private static String mime(String name) {
        if (name.lastIndexOf('.') <= name.lastIndexOf('/')) return null;
        String extension = name.substring(name.lastIndexOf('.') + 1);
        return switch (extension) {
            case "js", "mjs" -> "text/javascript";
            case "css" -> "text/css";
            case "png", "gif", "webp", "avif" -> "image/" + extension;
            case "jpg", "jpeg" -> "image/jpeg";
            case "svg" -> "image/svg+xml";
            case "woff2", "woff", "ttf", "otf" -> "font/" + extension;
            default -> null;
        };
    }

    private static WebResourceResponse response(String type, InputStream data, String policy) {
        Map<String, String> headers = new HashMap<>();
        headers.put("Cache-Control", "no-store");
        headers.put("X-Content-Type-Options", "nosniff");
        headers.put("Referrer-Policy", "no-referrer");
        if (policy != null) headers.put("Content-Security-Policy", policy);
        else headers.put("Access-Control-Allow-Origin", "*"); // Opaque author origin, e.g. ES modules and fonts.
        String charset = type.startsWith("text/") || type.equals("image/svg+xml") ? "UTF-8" : null;
        return new WebResourceResponse(type, charset, 200, "OK", headers, data);
    }

    static WebResourceResponse denied() {
        return new WebResourceResponse("text/plain", "UTF-8", 404, "Not Found",
                Map.of("Cache-Control", "no-store"), new ByteArrayInputStream(new byte[0]));
    }

    WebResourceResponse serve(WebResourceRequest request) {
        Uri url = request.getUrl();
        if (!"GET".equals(request.getMethod())) return denied();
        try {
            if (request.isForMainFrame()) {
                if (!SHELL.equals(url.toString())) return denied();
                return response("text/html", assets.open("bem-panel/manager.html"),
                        "default-src 'none'; script-src 'unsafe-inline'; style-src 'unsafe-inline'; " +
                        "frame-src https://author.invalid; form-action 'none'; base-uri 'none'");
            }
            if (!"https".equals(url.getScheme()) || !"author.invalid".equals(url.getEncodedAuthority())) return denied();
            String path = url.getPath();
            if (path == null || !path.startsWith("/" + scope) || path.indexOf('\\') >= 0
                    || path.indexOf('\0') >= 0 || path.indexOf(':') >= 0) return denied();
            String relative = path.substring(scope.length() + 1);
            boolean index = relative.equals("index.html");
            String type = index ? "text/html" : mime(relative);
            if (type == null) return denied();

            File file = root;
            for (String part : relative.split("/", -1)) {
                if (part.isEmpty() || part.equals(".") || part.equals("..")) return denied();
                file = new File(file, part);
                if (Files.isSymbolicLink(file.toPath())) return denied();
            }
            if (!file.isFile() || !file.getCanonicalFile().equals(file)) return denied();
            if (!index) return response(type, new FileInputStream(file), null);
            if (file.length() == 0) return denied();
            // WebView uses available() to determine the response length. A plain
            // SequenceInputStream would report only the injected SDK, losing index.html.
            ByteArrayInputStream head = new ByteArrayInputStream(prefix);
            FileInputStream body = new FileInputStream(file);
            InputStream document = new SequenceInputStream(head, body) {
                @Override public int available() throws IOException {
                    return head.available() + body.available();
                }
            };
            return response(type, new java.io.BufferedInputStream(document), POLICY);
        } catch (IOException | RuntimeException e) {
            return denied();
        }
    }
}
