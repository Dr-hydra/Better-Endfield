package dev.betterendfield.next;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.PrintWriter;
import java.io.StringWriter;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.StandardCopyOption;
import java.text.SimpleDateFormat;
import java.util.ArrayList;
import java.util.Date;
import java.util.HashSet;
import java.util.List;
import java.util.Locale;
import java.util.Set;
import java.util.concurrent.Executors;
import java.util.concurrent.ScheduledExecutorService;
import java.util.concurrent.TimeUnit;
import java.util.function.BiConsumer;
import java.util.function.IntSupplier;

/** Java-side log shared by the manager and the scoped game process.
 * No framework, JNI or Android dependency is required by the file writer. */
final class AppLog {
    static final String NAME = "betterendfieldnext-application.log";
    private static final int MAX_BYTES = 4 * 1024 * 1024;
    private static final Object QUEUE = new Object();
    private static final ScheduledExecutorService writer = Executors.newSingleThreadScheduledExecutor(r -> {
        Thread t = new Thread(r, "BetterEndfieldNext-Logs");
        t.setDaemon(true);
        return t;
    });
    private record Entry(long time, int thread, String module, int severity, String message) {}
    private static final List<Entry> pending = new ArrayList<>();
    private static final Set<String> recent = new HashSet<>();
    private static long window;
    private static int suppressed;
    private static volatile LogSettings policy = LogSettings.parse("");
    private static volatile File cache;
    private static volatile boolean gameProcess;
    private static volatile BiConsumer<Integer, String> console;
    private static volatile IntSupplier threadId = () -> (int) Thread.currentThread().getId();
    private AppLog() {}

    static synchronized void start(File directory, boolean game, String settings, IntSupplier tid, BiConsumer<Integer,String> logcat) {
        cache = directory;
        gameProcess = game;
        console = logcat;
        threadId = tid;
        policy = LogSettings.parse(settings);
        prune(false);
    }

    static LogSettings settings() { return policy; }
    static synchronized boolean configure(String settings) {
        LogSettings previous = policy;
        policy = LogSettings.parse(settings);
        if (policy.clearBefore <= previous.clearBefore) return true;
        synchronized (QUEUE) { pending.clear(); recent.clear(); suppressed = 0; }
        return prune(true);
    }

    private static File part(int index) { return new File(cache, NAME + (index == 0 ? "" : "." + index)); }
    private static boolean prune(boolean clear) {
        if (cache == null) return true;
        long cutoff = Math.max(policy.clearBefore, System.currentTimeMillis() - TimeUnit.DAYS.toMillis(7));
        boolean complete = true;
        List<File> files = new ArrayList<>();
        for (int i = 0; i <= 3; i++) files.add(part(i));
        if (gameProcess && !clear) {
            // The native writer handles a live clear itself. At startup no
            // writer owns these files, including when all features are off.
            for (int i = 0; i <= 3; i++)
                files.add(new File(cache, "betterendfieldnext-diagnostics.log" + (i == 0 ? "" : "." + i)));
        }
        files.add(new File(cache, "betterendfieldnext-resources.log"));
        files.add(new File(cache, "betterendfieldnext-overlay-settings.log"));
        for (File path : files) try {
            if (path.isFile() && (clear || path.lastModified() <= cutoff) && !path.delete()) complete = false;
        } catch (SecurityException denied) { complete = false; }
        return complete;
    }

    private static String module(String tag) {
        return switch (tag) {
            case "BetterEndfieldNext.Bem", "BetterEndfieldNext.Assets", "BetterEndfieldNext.Preview", "BetterEndfieldNext.Install" -> "custom_model";
            case "BetterEndfieldNext.Mmd" -> "camera";
            case "BetterEndfieldNext.Voice" -> "voice";
            case "BetterEndfieldNext.Overlay" -> "ui";
            case "BetterEndfieldNext.Settings", "BetterEndfieldNext.Resources" -> "manager";
            default -> tag.startsWith("BetterEndfieldNext.") ? (gameProcess ? "host" : "manager") : tag;
        };
    }

    static void e(String tag, String message) { write(tag, LogSettings.ERROR, message, null); }
    static void e(String tag, String message, Throwable error) { write(tag, LogSettings.ERROR, message, error); }
    static void w(String tag, String message) { write(tag, LogSettings.WARN, message, null); }
    static void w(String tag, String message, Throwable error) { write(tag, LogSettings.WARN, message, error); }
    static void i(String tag, String message) { write(tag, LogSettings.INFO, message, null); }
    static void d(String tag, String message) { write(tag, LogSettings.DEBUG, message, null); }

    private static void write(String tag, int severity, String message, Throwable error) {
        String source = module(tag);
        if (!policy.enabled(source, severity)) return;
        try {
            if (error != null) {
                StringWriter text = new StringWriter();
                error.printStackTrace(new PrintWriter(text));
                message += " " + text;
            }
            if (message == null) return;
            if (message.length() > 16384) message = message.substring(0,16384) + "…";
            long now = System.currentTimeMillis();
            boolean immediate = severity == LogSettings.ERROR;
            synchronized (QUEUE) {
                if (now - window >= 2000 || now < window) { recent.clear(); window = now; }
                String key = source + ":" + severity + ":" + message;
                if (recent.contains(key) || pending.size() >= 1024 && !immediate) { suppressed++; return; }
                if (recent.size() < 64) recent.add(key);
                pending.add(new Entry(now, threadId.getAsInt(), source, severity, message));
                if (pending.size() == 1 && !immediate) writer.schedule(AppLog::flush, 150, TimeUnit.MILLISECONDS);
            }
            if (immediate) flush();
        } catch (RuntimeException ignored) { /* Diagnostics cannot interrupt module operation. */ }
    }

    static synchronized void flush() {
        List<Entry> batch;
        int omitted;
        synchronized (QUEUE) {
            if (pending.isEmpty()) return;
            batch = new ArrayList<>(pending);
            pending.clear();
            omitted = suppressed;
            suppressed = 0;
        }
        try {
            SimpleDateFormat date = new SimpleDateFormat("yyyy-MM-dd HH:mm:ss.SSS", Locale.US);
            StringBuilder content = new StringBuilder();
            for (Entry entry : batch) {
                String message = LogSettings.redact(entry.message()).replace('\n', ' ').replace('\r', ' ');
                String line = date.format(new Date(entry.time())) + " [" +
                        LogSettings.LEVELS[entry.severity()].toUpperCase(Locale.ROOT) + "] [" +
                        entry.module() + "] [tid=" + entry.thread() + "] " + message;
                if (omitted > 0) { line += " [suppressed " + omitted + " repeats or excess messages]"; omitted = 0; }
                if (console != null) console.accept(7 - entry.severity(), line);
                content.append(line).append('\n');
                if (content.length() >= 65536) { append(content); content.setLength(0); }
            }
            if (content.length() > 0) append(content);
        } catch (IOException | RuntimeException ignored) {}
    }

    private static void append(StringBuilder content) throws IOException {
        if (cache == null) return;
        byte[] bytes = content.toString().getBytes(StandardCharsets.UTF_8);
        File active = part(0);
        if (Files.isSymbolicLink(active.toPath())) return;
        if (active.length() + bytes.length > MAX_BYTES) {
            for (int i = 3; i > 0; i--) {
                File old = part(i - 1);
                if (old.isFile()) Files.move(old.toPath(), part(i).toPath(), StandardCopyOption.REPLACE_EXISTING);
            }
        }
        try (FileOutputStream out = new FileOutputStream(active, true)) { out.write(bytes); }
    }
}
