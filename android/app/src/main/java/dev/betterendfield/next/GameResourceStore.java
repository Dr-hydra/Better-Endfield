package dev.betterendfield.next;

import android.content.Context;
import java.io.*;
import java.nio.charset.StandardCharsets;
import java.nio.file.*;
import java.security.MessageDigest;
import java.util.*;
import java.util.zip.*;
import org.json.*;

/** Versioned external game data; APK updates unconditionally reset core to the bundled baseline. */
final class GameResourceStore {
    static final class VersionedInput extends FilterInputStream {
        final String version; final long length;
        VersionedInput(InputStream source,String version,long length){super(source);this.version=version;this.length=length;}
    }
    record Snapshot(File root, String version, JSONObject manifest) {
        File file(String relative) throws Exception {
            try {
                File result=inside(root,relative);
                JSONObject files=manifest.getJSONObject("files");
                if(!files.has(relative)) throw new MissingResource("Resource is not listed: "+relative);
                var attributes=Files.readAttributes(result.toPath(),java.nio.file.attribute.BasicFileAttributes.class,
                        LinkOption.NOFOLLOW_LINKS);
                if(!attributes.isRegularFile() || attributes.size()!=files.getLong(relative))
                    throw new MissingResource("Incomplete resource: "+relative);
                return result;
            } catch(Exception error) {
                synchronized(GameResourceStore.class) {
                    if(cached==this && manifest.getJSONObject("files").has(relative)) cached=null;
                }
                throw error;
            }
        }
    }
    private static final class MissingResource extends IOException {
        MissingResource(String message){ super(message); }
    }
    private static final String BUNDLED_ASSET="bundled-resources/core.zip";
    @FunctionalInterface interface BundledSource { InputStream open() throws IOException; }
    private static String stamp;
    private static String installedBaseline;
    private static Snapshot cached;
    private static long manifestTime;
    private GameResourceStore() {}

    // An APK replacement restarts this process. A transient package-manager failure
    // must not turn a previously valid installation into a different baseline.
    private static String bundledStamp(Context context) throws Exception {
        if(stamp!=null)return stamp;
        long updated=context.getPackageManager().getPackageInfo(context.getPackageName(),0).lastUpdateTime;
        MessageDigest digest=MessageDigest.getInstance("SHA-256");
        try(InputStream baseline=context.getAssets().open(BUNDLED_ASSET)) {
            byte[] buffer=new byte[65536];int n;
            while((n=baseline.read(buffer))!=-1)digest.update(buffer,0,n);
        }
        StringBuilder hex=new StringBuilder(64);
        for(byte b:digest.digest())hex.append(String.format(Locale.US,"%02x",b&0xff));
        return stamp=hex+":"+updated;
    }

    private static Snapshot validated(File dir) throws Exception {
        if(Files.isSymbolicLink(dir.toPath())) throw new IOException("Linked resource directory");
        File manifest=inside(dir,"manifest.json");
        long modified=manifest.lastModified();
        if(cached!=null && cached.root().equals(dir) && manifest.isFile() && modified==manifestTime)
            return cached;
        try {
            JSONObject m=json(manifest);
            validate(m);
            if(!dir.getName().equals(m.getString("version")))return null;
            Snapshot snapshot=new Snapshot(dir,dir.getName(),m);
            Iterator<String> it=m.getJSONObject("files").keys();
            while(it.hasNext())snapshot.file(it.next());
            requireCoreFiles(snapshot);
            manifestTime=modified;
            return cached=snapshot;
        } catch(NoSuchFileException | MissingResource | JSONException invalid) {
            return null;
        }
    }

    private static Snapshot select(File base,String selected) throws Exception {
        if(selected!=null)
            return version(selected)?validated(inside(base,selected)):null;
        if(Files.notExists(base.toPath()))return null;
        File[] dirs=base.listFiles(d->version(d.getName()) && d.isDirectory() && !Files.isSymbolicLink(d.toPath()));
        if(dirs==null)throw new IOException("Cannot enumerate installed resources");
        Arrays.sort(dirs,(a,b)->-compare(a.getName(),b.getName()));
        for(File dir:dirs) {
            Snapshot snapshot=validated(dir);
            if(snapshot!=null)return snapshot;
        }
        return null;
    }

    // Malformed metadata is recoverable. Inaccessible metadata is not permission
    // to overwrite it. Leave the original in place until the new state commits.
    private static JSONObject state(File root) throws Exception {
        File file=inside(root,"state.json");
        if(Files.notExists(file.toPath()))return new JSONObject();
        try {
            JSONObject state=json(file);
            if(state.has("core.android") && !version(state.optString("core.android")))
                throw new JSONException("Invalid selected version");
            return state;
        } catch(JSONException damaged) {
            Files.copy(file.toPath(),new File(root,"state-"+UUID.randomUUID()+".damaged").toPath());
            return new JSONObject();
        }
    }

    static synchronized Snapshot ensureBundledCore(Context context) throws Exception {
        return ensureBundledCore(context,bundledStamp(context),()->context.getAssets().open(BUNDLED_ASSET));
    }

    static synchronized Snapshot ensureBundledCore(Context context,String currentStamp,BundledSource source) throws Exception {
        File root=root(context);
        File base=inside(root,"core/android");
        File marker=inside(base,".bundled-stamp");
        boolean reset=Files.notExists(marker.toPath()) ||
                !currentStamp.equals(new String(Files.readAllBytes(marker.toPath()),StandardCharsets.UTF_8).trim());
        JSONObject active=state(root);
        String selected=active.optString("core.android",null);
        boolean pinned=selected!=null && !active.optBoolean("auto.core.android",false);
        if(!reset) {
            Snapshot current=select(base,selected);
            if(current==null && selected!=null && !pinned)current=select(base,null);
            if(current!=null) {
                if(!current.version().equals(selected))writeState(root,active,current.version(),selected!=null);
                return current;
            }
        }
        if(!reset && pinned && installedBaseline!=null && !installedBaseline.equals(selected))
            throw new IOException("Pinned resource pack is missing or damaged: "+selected);
        try(InputStream baseline=source.open()) {
            Snapshot bundle=extractAndValidate(context,baseline,null,new HashSet<>());
            installedBaseline=bundle.version();
            try {
                if(!reset && pinned && !bundle.version().equals(selected))
                    throw new IOException("Pinned resource pack is missing or damaged: "+selected);
                return publish(root,bundle,active,reset || !pinned,reset?currentStamp:null);
            } finally {remove(bundle.root());}
        }
    }

    static File root(Context context) { return new File(context.getFilesDir(),"betterendfieldnext/resources"); }
    static JSONObject json(File file) throws Exception {
        if(file.length()>16L*1024*1024)throw new IOException("Resource metadata is too large");
        return new JSONObject(new String(Files.readAllBytes(file.toPath()),StandardCharsets.UTF_8));
    }
    static File inside(File root,String path) throws IOException {
        if(path.isEmpty() || path.contains("\\") || path.contains(":") || path.startsWith("/"))throw new IOException("Invalid resource path");
        for(String part:path.split("/",-1))if(part.isEmpty() || part.equals(".") || part.equals(".."))throw new IOException("Invalid resource path");
        File result=new File(root,path);
        if(!result.getCanonicalPath().startsWith(root.getCanonicalPath()+File.separator))throw new IOException("Resource path escapes its root");
        for(File part=result;part!=null && !part.equals(root);part=part.getParentFile())
            if(Files.isSymbolicLink(part.toPath()))throw new IOException("Resource links are not supported");
        return result;
    }
    static int compare(String a,String b) {
        String[] x=a.split("\\."),y=b.split("\\.");
        for(int i=0;i<4;i++){int c=Long.compare(Long.parseLong(x[i]),Long.parseLong(y[i]));if(c!=0)return c;}return 0;
    }
    static boolean version(String s) { return s.matches("[0-9]{1,9}(\\.[0-9]{1,9}){3}"); }
    static synchronized Snapshot resolveCore(Context context) {
        try {
            File root=root(context);
            File state=inside(root,"state.json");
            String selected=Files.notExists(state.toPath())?null:json(state).optString("core.android",null);
            return select(inside(root,"core/android"),selected);
        } catch(Exception unavailable){return null;}
    }
    static InputStream openCore(Context context,String name) throws IOException {
        try {
            name=switch(name){case "character-presets.json","character-names.json","character-names-en.json","android-normal-rules.json" -> "model/"+name;case "voice-catalog-index.json" -> "voice/"+name;default -> name;};
            if(context.getApplicationInfo().uid!=android.os.Process.myUid() || !BuildConfig.APPLICATION_ID.equals(context.getPackageName()))
                return OverlaySettingsClient.openCore(context,name);
            synchronized(GameResourceStore.class) {
                Snapshot snapshot=ensureBundledCore(context);
                File file=snapshot.file(name);
                return new VersionedInput(new FileInputStream(file),snapshot.version(),file.length());
            }
        }catch(IOException error){throw error;}catch(Exception error){throw new IOException(error);}
    }
    static void validate(JSONObject m) throws Exception {
        if(m.getInt("schemaVersion")!=1 || !"betterendfield-resource-pack".equals(m.getString("kind")) ||
                !"android".equals(m.getString("platform")) || !version(m.getString("version")) ||
                !"core".equals(m.getString("packageType")))throw new MissingResource(Text.of("请选择 Android 基础资源包。"));
        m.getJSONObject("files");
    }

    private static void requireCoreFiles(Snapshot snapshot) throws Exception {
        snapshot.file("model/character-presets.json");
        snapshot.file("model/character-names.json");
        snapshot.file("voice/voice-catalog-index.json");
    }

    private static Snapshot extractAndValidate(Context context,InputStream source,JSONObject expected,Set<String> outNames) throws Exception {
        File stage=inside(root(context),"staging/"+UUID.randomUUID());
        if(!stage.mkdirs())throw new IOException("Cannot create resource staging directory");
        try {
            JSONObject m=null;
            try(ZipInputStream zip=new ZipInputStream(source)) {
                ZipEntry entry;byte[] buffer=new byte[65536];
                while((entry=zip.getNextEntry())!=null) {
                    if(entry.isDirectory())continue;
                    String name=entry.getName();File out=inside(stage,name);
                    if(!outNames.add(name) || outNames.size()>200000)throw new IOException("Duplicate or excessive resource entries");
                    if(!out.getParentFile().isDirectory() && !out.getParentFile().mkdirs())throw new IOException("Cannot create resource directory");
                    try(FileOutputStream sink=new FileOutputStream(out)) {
                        int n;while((n=zip.read(buffer))!=-1){if(stage.getUsableSpace()<n+1024L*1024)throw new IOException("Insufficient storage");sink.write(buffer,0,n);}sink.getFD().sync();
                    }
                    // Reject incompatible archives as soon as their manifest arrives.
                    if(name.equals("manifest.json")){m=json(out);validate(m);}
                }
            }
            if(m==null)throw new MissingResource(Text.of("请选择 Android 基础资源包。"));
            if(!m.getString("gameVersion").equals(m.getString("version").substring(0,m.getString("version").lastIndexOf('.'))))throw new IOException("Resource game version mismatch");
            if(expected!=null)for(String key:List.of("packageType","platform","version","gameVersion"))
                if(!expected.getString(key).equals(m.getString(key)))throw new IOException("Downloaded resource identity mismatch");
            Snapshot snapshot=new Snapshot(stage,m.getString("version"),m);
            JSONObject files=m.getJSONObject("files");Iterator<String> it=files.keys();
            while(it.hasNext())snapshot.file(it.next());
            if(outNames.size()!=files.length()+1)throw new IOException("Unlisted resource entries");
            requireCoreFiles(snapshot);
            return snapshot;
        }catch(Exception error){remove(stage);throw error;}
    }

    private static void writeState(File root,JSONObject active,String version,boolean automatic) throws Exception {
        active.put("core.android",version);
        active.put("auto.core.android",automatic);
        writeAtomic(inside(root,"state.json"),active.toString().getBytes(StandardCharsets.UTF_8));
    }

    static void writeAtomic(File target,byte[] bytes) throws Exception {
        File pending=File.createTempFile(target.getName(),".tmp",target.getParentFile());
        try {
            try(FileOutputStream output=new FileOutputStream(pending)){output.write(bytes);output.getFD().sync();}
            Files.move(pending.toPath(),target.toPath(),StandardCopyOption.REPLACE_EXISTING,StandardCopyOption.ATOMIC_MOVE);
        } finally {pending.delete();}
    }

    private static Snapshot publish(File root,Snapshot staged,JSONObject active,boolean automatic,String resetStamp) throws Exception {
        File base=inside(root,"core/android");
        Files.createDirectories(base.toPath());
        File target=inside(base,staged.version());
        File state=inside(root,"state.json");
        byte[] before=Files.notExists(state.toPath())?null:Files.readAllBytes(state.toPath());
        File backup=new File(staged.root().getParentFile(),UUID.randomUUID()+".previous");
        boolean saved=false,moved=false,committed=false;
        cached=null;
        try {
            if(!Files.notExists(target.toPath())) {
                AtomicFiles.publishDirectory(target.toPath(), backup.toPath());
                saved=true;
            }
            AtomicFiles.publishDirectory(staged.root().toPath(), target.toPath());
            moved=true;
            writeState(root,active,staged.version(),automatic);
            committed=true;
            if(resetStamp!=null)writeAtomic(inside(base,".bundled-stamp"),(resetStamp+"\n").getBytes(StandardCharsets.UTF_8));
        } catch(Exception failure) {
            try {
                if(moved)AtomicFiles.publishDirectory(target.toPath(), staged.root().toPath());
                if(saved)AtomicFiles.publishDirectory(backup.toPath(), target.toPath());
                if(committed) {
                    if(before==null)Files.delete(state.toPath());else writeAtomic(state,before);
                }
            } catch(Exception recovery){failure.addSuppressed(recovery);}
            throw failure;
        }
        if(saved)remove(backup);
        if(resetStamp!=null) {
            File[] obsolete=base.listFiles(d->version(d.getName()) && !d.equals(target) &&
                    d.isDirectory() && !Files.isSymbolicLink(d.toPath()));
            if(obsolete!=null)for(File old:obsolete)remove(old);
        }
        manifestTime=new File(target,"manifest.json").lastModified();
        return cached=new Snapshot(target,staged.version(),staged.manifest());
    }

    static synchronized String install(Context context,InputStream source) throws Exception {
        return install(context,source,false,null);
    }
    static synchronized String install(Context context,InputStream source,boolean automatic,JSONObject expected) throws Exception {
        Set<String> names=new HashSet<>();
        Snapshot snapshot=extractAndValidate(context,source,expected,names);
        File stage=snapshot.root();
        try {
            File root=root(context);
            File target=inside(root,"core/android/"+snapshot.version());
            JSONObject active=state(root);
            if(!Files.notExists(target.toPath())) {
                // A matching manifest proves the expected length of each old
                // member. Repair missing/truncated copies, but never replace
                // complete bytes or a different manifest at the same revision.
                File previousManifest=inside(target,"manifest.json");
                boolean sameManifest=previousManifest.isFile() && sameFile(inside(stage,"manifest.json"),previousManifest);
                for(String name:names) {
                    File previous=inside(target,name);
                    if(Files.notExists(previous.toPath()))continue;
                    File incoming=inside(stage,name);
                    if(sameManifest && previous.isFile() && previous.length()!=incoming.length())continue;
                    if(!sameFile(incoming,previous))
                        throw new IOException("Existing resource version differs; increment its revision");
                }
                cached=null;
                if(validated(target)!=null)writeState(root,active,snapshot.version(),automatic);
                else publish(root,snapshot,active,automatic,null);
            } else publish(root,snapshot,active,automatic,null);
            return "core "+snapshot.version();
        }finally{remove(stage);}
    }
    private static boolean sameFile(File a,File b) throws IOException {
        if(!b.isFile() || a.length()!=b.length())return false;
        try(InputStream x=new BufferedInputStream(new FileInputStream(a));InputStream y=new BufferedInputStream(new FileInputStream(b))) {
            byte[] xb=new byte[65536],yb=new byte[65536];int n;
            while((n=x.read(xb))!=-1) {int done=0;while(done<n){int r=y.read(yb,done,n-done);if(r<0)return false;done+=r;}for(int i=0;i<n;i++)if(xb[i]!=yb[i])return false;}
            return y.read()==-1;
        }
    }
    private static void remove(File path) {
        File[] files=Files.isSymbolicLink(path.toPath())?null:path.listFiles();
        if(files!=null)for(File file:files)remove(file);
        path.delete();
    }
}
