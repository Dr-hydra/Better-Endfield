package dev.betterendfield.next;

import android.content.Context;
import android.content.SharedPreferences;

import java.util.Map;
import java.util.Set;
import java.io.FileOutputStream;
import android.os.ParcelFileDescriptor;
import io.github.libxposed.service.XposedService;
import io.github.libxposed.service.XposedServiceHelper;

/** Local UI preferences remain authoritative; framework service publishes snapshots. */
final class FrameworkSettings {
    private static SharedPreferences local;
    private static XposedService remoteService;
    private static long connection;
    private static Map<String, ?> published;
    private static boolean committing;
    // SharedPreferences keeps weak references; retain this for the application lifetime.
    private static final SharedPreferences.OnSharedPreferenceChangeListener listener = (prefs, key) -> publish();

    static void initialize(Context context) {
        local = open(context);
        try { OverlayWriteAuthorization.initialize(context); }
        catch (java.io.IOException unavailable) { AppLog.e("BetterEndfieldNext.Settings", "overlay authorization unavailable", unavailable); }
        local.registerOnSharedPreferenceChangeListener(listener);
        XposedServiceHelper.registerListener(new XposedServiceHelper.OnServiceListener() {
            @Override public void onServiceBind(XposedService connected) {
                // A temporary owner-file failure at process creation can recover on rebind.
                if (OverlayWriteAuthorization.ownerToken() == null) try { OverlayWriteAuthorization.initialize(context); }
                catch (java.io.IOException unavailable) { AppLog.e("BetterEndfieldNext.Settings", "overlay authorization unavailable", unavailable); }
                synchronized (FrameworkSettings.class) {
                    remoteService = connected; connection++; published = null;
                    FrameworkSettings.class.notifyAll();
                    publish();
                    OverlaySettingsDiagnostics.record(context, "framework=connected authorization_ready="
                            + OverlayWritePolicy.validToken(OverlayWriteAuthorization.ownerToken()));
                }
            }
            @Override public void onServiceDied(XposedService disconnected) {
                synchronized (FrameworkSettings.class) { if (remoteService == disconnected) { remoteService = null; connection++; published = null; } }
            }
        });
    }

    static synchronized boolean writeRemoteStatus(String payload) {
        if (remoteService == null || payload == null || payload.length() > 128 ||
                !payload.matches("BE_STATUS_V1\\n[0-9]{1,20}\\n(?:idle|accepted|applied|rejected|unsupported)\\n[a-z0-9_]{0,32}\\n"))
            return false;
        try (ParcelFileDescriptor descriptor = remoteService.openRemoteFile("command.status");
                FileOutputStream stream = new FileOutputStream(descriptor.getFileDescriptor())) {
            stream.getChannel().truncate(0);
            stream.write(payload.getBytes(java.nio.charset.StandardCharsets.UTF_8));
            stream.flush();
            return true;
        } catch (RuntimeException | java.io.IOException error) {
            return false;
        }
    }

    static SharedPreferences open(Context context) {
        return context.getSharedPreferences("module_settings", Context.MODE_PRIVATE);
    }

    static synchronized boolean isConnected() { return remoteService != null; }

    /**
     * Current module scope. The framework owns this list, so it covers the
     * declared scope.list entries and anything the user added in the manager.
     */
    static synchronized java.util.List<String> scope() {
        if (remoteService == null) return java.util.Collections.emptyList();
        try {
            java.util.List<String> scope = remoteService.getScope();
            return scope == null ? java.util.Collections.emptyList()
                    : new java.util.ArrayList<>(scope);
        } catch (RuntimeException unavailable) {
            return java.util.Collections.emptyList();
        }
    }

    static long awaitConnection(FrameworkServiceWait.Checkpoint checkpoint) throws java.io.IOException {
        return awaitConnection(checkpoint, () -> remoteService != null);
    }

    static long awaitConnection(FrameworkServiceWait.Checkpoint checkpoint,
            java.util.function.BooleanSupplier connected) throws java.io.IOException {
        synchronized (FrameworkSettings.class) {
            if (!FrameworkServiceWait.await(FrameworkSettings.class, connected, 10_000, checkpoint))
                throw new java.io.IOException(Text.of("框架服务未连接；请确认已在框架中启用模块后重试"));
            return connection;
        }
    }

    static synchronized void requireConnection(long expected) throws java.io.IOException {
        if (remoteService == null || connection != expected)
            throw new java.io.IOException(Text.of("框架服务已断开，请重试"));
    }

    static synchronized boolean removeBem(String name) {
        if(remoteService==null || !name.matches("bem-[a-f0-9-]{36}\\.bem")) return false;
        try {
            if(remoteService.deleteRemoteFile(name)) return true;
            return !java.util.Arrays.asList(remoteService.listRemoteFiles()).contains(name);
        } catch(RuntimeException error) {AppLog.e("BetterEndfieldNext.Install","Removing shared package failed",error);return false;}
    }
    static synchronized String[] listBem() {
        if(remoteService==null) return new String[0];
        try {
            java.util.ArrayList<String> packages=new java.util.ArrayList<>();
            for(String name:remoteService.listRemoteFiles()) if(name.matches("bem-[a-f0-9-]{36}\\.bem")) packages.add(name);
            return packages.toArray(new String[0]);
        } catch(RuntimeException error) {return new String[0];}
    }
    /** Returns -1 when the shared copy is absent; opening would otherwise create an empty file. */
    static synchronized long bemSize(String name) {
        if(remoteService==null || !name.matches("bem-[a-f0-9-]{36}\\.bem")) return -1;
        try {
            if(!java.util.Arrays.asList(remoteService.listRemoteFiles()).contains(name)) return -1;
            try(ParcelFileDescriptor descriptor=remoteService.openRemoteFile(name)) {return descriptor.getStatSize();}
        } catch(RuntimeException | java.io.IOException error) {return -1;}
    }
    static synchronized java.io.InputStream openBem(String name) throws java.io.IOException {
        if(bemSize(name)<=0) throw new java.io.IOException(Text.of("框架中缺少模型包文件，请重新导入"));
        try {return new ParcelFileDescriptor.AutoCloseInputStream(remoteService.openRemoteFile(name));}
        catch(RuntimeException error) {throw new java.io.IOException(Text.of("模型包读取失败：")+error.getMessage(),error);}
    }
    static synchronized long publishBem(java.io.File file,String name) throws java.io.IOException {
        if(remoteService==null) throw new java.io.IOException(Text.of("框架服务已断开，请重试"));
        if(!name.matches("bem-[a-f0-9-]+\\.bem") || !file.isFile())
            throw new java.io.IOException(Text.of("无效的模型包发布文件"));
        try(ParcelFileDescriptor descriptor=remoteService.openRemoteFile(name);
            java.io.FileInputStream in=new java.io.FileInputStream(file);
            FileOutputStream out=new FileOutputStream(descriptor.getFileDescriptor())) {
            out.getChannel().truncate(0);
            BemInstaller.copy(in,out,2L*1024*1024*1024);
            if(out.getChannel().size()!=file.length()) throw new java.io.IOException(Text.of("文件不完整"));
            out.getFD().sync();
        } catch(java.io.IOException | RuntimeException error) {
            AppLog.e("BetterEndfieldNext.Install","Publishing failed",error);
            throw new java.io.IOException(Text.of("模型包发布失败：")+error.getMessage(),error);
        }
        return connection;
    }

    static synchronized String publishedBemIndex() throws java.io.IOException {
        // A failed write may have reached the service despite a missing reply.
        // Neither generation can be retired until publication is known again.
        if (remoteService == null || published == null)
            throw new java.io.IOException(Text.of("框架服务已断开，请重试"));
        try {
            return remoteService.getRemotePreferences("module_settings").getString(BemInstaller.INDEX,"[]");
        } catch (RuntimeException error) {
            throw new java.io.IOException(Text.of("安装索引校验失败"),error);
        }
    }

    static boolean validMmdRemote(String name) {
        return name != null && name.length() <= 200
                && name.matches("mmd-[a-f0-9-]{36}-[A-Za-z0-9_.-]+");
    }
    static void publishFile(java.io.File file, String name, long expected, FrameworkServiceWait.Checkpoint checkpoint)
            throws java.io.IOException {
        if ((!MediaScreenFiles.valid(name) && !validMmdRemote(name)) || !file.isFile()
                || java.nio.file.Files.isSymbolicLink(file.toPath()) || file.length() <= 0)
            throw new java.io.IOException(Text.of("无效的媒体文件"));
        checkpoint.check();
        ParcelFileDescriptor descriptor;
        synchronized (FrameworkSettings.class) {
            requireConnection(expected);
            descriptor = remoteService.openRemoteFile(name);
        }
        try (descriptor; java.io.FileInputStream input = new java.io.FileInputStream(file);
                FileOutputStream output = new FileOutputStream(descriptor.getFileDescriptor())) {
            output.getChannel().truncate(0);
            byte[] buffer = new byte[65536];
            long total = 0; int count;
            while ((count = input.read(buffer)) != -1) {
                checkpoint.check();
                total += count;
                if (total > 512L * 1024 * 1024) throw new java.io.IOException(Text.of("媒体文件过大"));
                output.write(buffer, 0, count);
            }
            if (total != file.length()) throw new java.io.IOException(Text.of("文件不完整"));
            output.getFD().sync();
        }
        requireConnection(expected);
    }

    static synchronized void removeMedia(String name) {
        if (remoteService != null && MediaScreenFiles.valid(name)) {
            try { remoteService.deleteRemoteFile(name); } catch (RuntimeException ignored) {}
        }
    }
    static synchronized boolean removeMmd(String name) {
        if (remoteService == null || !validMmdRemote(name)) return false;
        try {
            return remoteService.deleteRemoteFile(name)
                    || !java.util.Arrays.asList(remoteService.listRemoteFiles()).contains(name);
        } catch (RuntimeException error) { return false; }
    }

    @SuppressWarnings("unchecked")
    private static void put(SharedPreferences.Editor edit, String key, Object value) {
        if (value == null) edit.remove(key);
        else if (value instanceof String item) edit.putString(key, item);
        else if (value instanceof Boolean item) edit.putBoolean(key, item);
        else if (value instanceof Integer item) edit.putInt(key, item);
        else if (value instanceof Long item) edit.putLong(key, item);
        else if (value instanceof Float item) edit.putFloat(key, item);
        else if (value instanceof Set<?>) edit.putStringSet(key, (Set<String>) value);
        else throw new IllegalArgumentException("Unsupported preference type");
    }

    // SharedPreferences may already expose a failed commit in memory. Publish
    // only the final snapshot, restoring just the edited keys on write failure.
    static synchronized boolean commit(SharedPreferences prefs, Map<String, ?> changes) {
        committing = true;
        try {
            Map<String, ?> before = prefs.getAll();
            SharedPreferences.Editor edit = prefs.edit();
            changes.forEach((key, value) -> put(edit, key, value));
            boolean committed;
            try {
                committed = edit.commit();
                Map<String, ?> after = prefs.getAll();
                committed &= changes.entrySet().stream().allMatch(entry ->
                        java.util.Objects.equals(entry.getValue(), after.get(entry.getKey())));
            } catch (RuntimeException failure) {
                if (local != null) AppLog.e("BetterEndfieldNext.Settings", "settings write unavailable", failure);
                committed = false;
            }
            if (!committed) {
                if (local != null) AppLog.e("BetterEndfieldNext.Settings", "settings commit failed");
                SharedPreferences.Editor restore = prefs.edit();
                for (String key : changes.keySet()) put(restore, key, before.get(key));
                if (!restore.commit() && local != null) AppLog.e("BetterEndfieldNext.Settings", "failed to restore settings");
                return false;
            }
        } catch (RuntimeException failure) {
            // Creating the editor or restoring the previous values can also
            // fail. Do not acknowledge or publish an unverified snapshot.
            if (local != null) AppLog.e("BetterEndfieldNext.Settings", "settings edit or restoration failed", failure);
            return false;
        } finally {
            committing = false;
        }
        if (prefs == local) publish();
        return true;
    }

    private static boolean isPublished(SharedPreferences prefs, long expected) {
        return prefs == local && connection == expected && published != null && published.equals(prefs.getAll());
    }

    // BEM has its own disk mirror. Its owner must restore that mirror before
    // rolling preferences back, including when a service reply is lost.
    static synchronized void confirmBemIndex(SharedPreferences prefs,String value,long expected)
            throws java.io.IOException {
        requireConnection(expected);
        publish();
        if (!isPublished(prefs, expected) || !value.equals(publishedBemIndex())) {
            published = null;
            throw new java.io.IOException(Text.of("安装索引校验失败"));
        }
    }

    // Importers may delete a staged generation after a normal rejection, but
    // not if either copy of its index might still point at the new files.
    static final class UnconfirmedPublication extends java.io.IOException {
        UnconfirmedPublication() { super(Text.of("安装索引校验失败")); }
    }

    private static Map<String, ?> readPublished(SharedPreferences prefs, long expected) {
        if (!isPublished(prefs,expected) || remoteService == null) return null;
        return remoteService.getRemotePreferences("module_settings").getAll();
    }

    private static boolean matches(Map<String, ?> expected, java.util.function.Supplier<Map<String, ?>> read) {
        try {
            Map<String, ?> actual = read.get();
            return actual != null && expected.entrySet().stream().allMatch(entry ->
                    java.util.Objects.equals(entry.getValue(),actual.get(entry.getKey())));
        } catch (RuntimeException unavailable) {
            return false;
        }
    }

    static synchronized boolean publishedIndexMatches(SharedPreferences prefs, String key, String value) {
        return matches(Map.of(key,value), () -> readPublished(prefs,connection));
    }

    static synchronized void commitPublished(SharedPreferences prefs, Map<String, ?> changes,
            long expected) throws java.io.IOException {
        requireConnection(expected);
        commitAndVerify(prefs,changes,() -> readPublished(prefs,expected));
    }

    static synchronized void commitAndVerify(SharedPreferences prefs, Map<String, ?> changes,
            java.util.function.Supplier<Map<String, ?>> readRemote) throws java.io.IOException {
        Map<String, ?> before = prefs.getAll();
        Map<String, Object> restore = new java.util.HashMap<>();
        for (String key : changes.keySet()) restore.put(key, before.get(key));
        if (!commit(prefs,changes)) {
            if (!matches(restore,prefs::getAll)) throw new UnconfirmedPublication();
            throw new java.io.IOException(Text.of("设置保存失败"));
        }
        if (matches(changes,readRemote)) return;

        // A remote commit can succeed despite a lost reply. Prove that the
        // prior snapshot is visible to the game before allowing cleanup.
        published = null;
        if (!commit(prefs,restore) || !matches(restore,readRemote)) {
            published = null;
            throw new UnconfirmedPublication();
        }
        throw new java.io.IOException(Text.of("框架服务已断开，请重试"));
    }

    private static synchronized void publish() {
        if (committing || remoteService == null || local == null) return;
        try {
            Map<String, ?> snapshot = local.getAll();
            if (snapshot.equals(published)) return;
            published = null;
            SharedPreferences remote = remoteService.getRemotePreferences("module_settings");
            SharedPreferences.Editor edit = remote.edit().clear();
            snapshot.forEach((key, value) -> put(edit, key, value));
            // The secret never belongs to the UI preference map or a public provider response.
            String authorization = OverlayWriteAuthorization.ownerToken();
            if (OverlayWritePolicy.validToken(authorization)) edit.putString(OverlayWriteAuthorization.PREFERENCE, authorization);
            else edit.remove(OverlayWriteAuthorization.PREFERENCE);
            edit.putInt("schemaVersion", 1);
            edit.putLong("generation", remote.getLong("generation", 0) + 1);
            if (edit.commit()) published = snapshot;
            else AppLog.e("BetterEndfieldNext.Settings", "framework snapshot commit failed");
        } catch (RuntimeException error) {
            AppLog.e("BetterEndfieldNext.Settings", "framework snapshot unavailable; local settings retained", error);
        }
    }
}
