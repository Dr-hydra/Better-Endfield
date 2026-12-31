package dev.betterendfield.next;

import android.content.Context;
import java.io.*;
import java.nio.charset.StandardCharsets;
import java.nio.file.*;
import java.util.List;
import java.util.zip.*;
import org.json.*;

/** An isolated store with the real extraction, publication and selection paths. */
public final class GameResourceStoreHostTest {
    static void check(boolean ok,String message) { if(!ok)throw new AssertionError(message); }

    static byte[] core(String version,String payload) throws Exception {
        ByteArrayOutputStream bytes=new ByteArrayOutputStream();
        try(ZipOutputStream zip=new ZipOutputStream(bytes)) {
            JSONObject files=new JSONObject();
            for(String path:List.of("model/character-presets.json","model/character-names.json","voice/voice-catalog-index.json")) {
                byte[] data=payload.getBytes(StandardCharsets.UTF_8);
                files.put(path,data.length);
                zip.putNextEntry(new ZipEntry(path));
                zip.write(data);
            }
            JSONObject manifest=new JSONObject().put("schemaVersion",1).put("kind","betterendfield-resource-pack")
                    .put("packageType","core").put("platform","android").put("version",version)
                    .put("gameVersion",version.substring(0,version.lastIndexOf('.'))).put("files",files);
            zip.putNextEntry(new ZipEntry("manifest.json"));
            zip.write(manifest.toString().getBytes(StandardCharsets.UTF_8));
        }
        return bytes.toByteArray();
    }

    public static void main(String[] args) throws Exception {
        check(DiagnosticsExport.targetPackages().equals(List.of("com.hypergryph.endfield","com.gryphline.endfield.gp")),
                "disconnected diagnostics omitted a supported region");
        Path fixture=Files.createTempDirectory(Path.of(args[0]),"resources-");
        Context app=new Context(null,fixture.toFile());
        String bundled="1.7.2.1", manual="1.7.2.5";
        byte[] apk=core(bundled,"base"), imported=core(manual,"pinned");
        int[] opened={0};
        GameResourceStore.BundledSource source=()->{opened[0]++;return new ByteArrayInputStream(apk);};
        var first=GameResourceStore.ensureBundledCore(app,"apk1",source);
        check(first==GameResourceStore.ensureBundledCore(app,"apk1",source) && opened[0]==1,"baseline rechecked");
        GameResourceStore.install(app,new ByteArrayInputStream(imported));
        var pinned=GameResourceStore.ensureBundledCore(app,"apk1",source);
        check(pinned.version().equals(manual) && !DistributionUpdater.prepareUpdate(app,false),"manual import not pinned");
        File names=pinned.file("model/character-names.json");
        Files.delete(names.toPath());
        try {pinned.file("model/character-names.json");throw new AssertionError("cache ignored missing file");}
        catch(NoSuchFileException expected){}
        try {GameResourceStore.ensureBundledCore(app,"apk1",source);throw new AssertionError("pin overwritten");}
        catch(IOException expected){check(expected.getMessage().contains("Pinned"),"unexpected pin failure");}
        check(first.root().isDirectory() && pinned.root().isDirectory() && opened[0]==1,"pin removed a good revision or looped");
        GameResourceStore.install(app,new ByteArrayInputStream(imported));
        check(names.isFile() && !DistributionUpdater.prepareUpdate(app,false),"matching repair failed");
        Files.writeString(names.toPath(),"pin");
        GameResourceStore.install(app,new ByteArrayInputStream(imported));
        check(Files.readString(names.toPath()).equals("pinned") && !DistributionUpdater.prepareUpdate(app,false),
                "verified truncated copy not repaired");
        try {GameResourceStore.install(app,new ByteArrayInputStream(core(manual,"change")));throw new AssertionError("same-version overwrite");}
        catch(IOException expected){check(expected.getMessage().contains("differs"),"unexpected collision failure");}
        check(Files.readString(names.toPath()).equals("pinned"),"changed a valid revision");
        File root=GameResourceStore.root(app);
        Path state=new File(root,"state.json").toPath();
        Files.writeString(state,"{");
        var recovered=GameResourceStore.ensureBundledCore(app,"apk1",source);
        check(recovered.version().equals(manual) && first.root().isDirectory(),"bad state lost versions");
        check(root.listFiles(f->f.getName().endsWith(".damaged")).length==1,"damaged state not isolated");
        check(recovered==GameResourceStore.ensureBundledCore(app,"apk1",source) && opened[0]==1,"recovery repeated");
        check(DistributionUpdater.prepareUpdate(app,true) && DistributionUpdater.prepareUpdate(app,false),"offline unpin not saved");
        check(DistributionUpdater.state(app).getString("core.android").equals(manual),"offline unpin switched versions");
        try {GameResourceStore.ensureBundledCore(app,"apk2",()->new ByteArrayInputStream(new byte[2]));throw new AssertionError("invalid upgrade");}
        catch(IOException expected){}
        check(names.isFile() && first.root().isDirectory(),"failed upgrade lost versions");
        Path marker=first.root().getParentFile().toPath().resolve(".bundled-stamp");
        try {
            GameResourceStore.ensureBundledCore(app,"apk2",()->{
                Files.delete(marker);
                Files.createDirectory(marker);
                return new ByteArrayInputStream(apk);
            });
            throw new AssertionError("ignored marker failure");
        } catch(IOException expected){}
        check(names.isFile() && first.root().isDirectory() && DistributionUpdater.state(app).getString("core.android").equals(manual),
                "marker commit failure changed installed files");
        Files.delete(marker);
        var upgraded=GameResourceStore.ensureBundledCore(app,"apk2",source);
        check(upgraded.version().equals(bundled) && !pinned.root().exists() &&
                DistributionUpdater.state(app).getBoolean("auto.core.android"),"new install did not reset");
        Files.delete(upgraded.file("model/character-names.json").toPath());
        try {upgraded.file("model/character-names.json");throw new AssertionError("missing base not detected");}
        catch(NoSuchFileException expected){}
        check(GameResourceStore.ensureBundledCore(app,"apk2",source).file("model/character-names.json").isFile(),"baseline not repaired");
        System.out.println("PASS resource recovery, immutable versions, pinning, offline unpin and APK reset");
    }
}
