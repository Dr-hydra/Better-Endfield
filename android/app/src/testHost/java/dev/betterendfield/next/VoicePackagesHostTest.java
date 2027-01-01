package dev.betterendfield.next;

import android.content.Context;
import java.io.*;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.charset.StandardCharsets;
import java.nio.file.*;
import java.util.*;
import java.util.zip.*;
import org.json.*;
import static dev.betterendfield.next.VoiceCatalogMaterializer.*;

public final class VoicePackagesHostTest {
    private static void check(boolean ok, String message) { if (!ok) throw new AssertionError(message); }

    private static JSONObject entry(String id, int language, long... route) throws Exception {
        return new JSONObject().put("characterId", id).put("language", language)
                .put("routes", new JSONArray(route)).put("voiceSources", new JSONObject().put("greet", new JSONArray().put(23)));
    }

    private static void coverage() throws Exception {
        String a = "chr_0001_a", b = "chr_0002_b";
        JSONArray catalogs = new JSONArray().put(entry("*",0,0,10,11,0,20,21,0,30,31))
                .put(entry(a,0,0,10,11)).put(entry(b,0,0,20,21));
        var failures = new ArrayList<String>();
        var sets = readSelectedRouteSets(catalogs, Map.of("*",0,a,-1,b,0),2,failures);
        check(failures.isEmpty(), "valid catalogs rejected");
        var wildcard = sets.values().stream().filter(s->s.characterId().equals("*")).findFirst().orElseThrow();
        check(wildcard.routes().keySet().equals(Set.of(30L)), "wildcard replaced an exception or explicit speaker");
        check(normalizedRules(a + ":FollowGlobal").isEmpty(), "intent alone loaded catalogs");
        check(normalizedRules("*:chinese;" + a + ":korean;" + a + ":followglobal").equals("*:Chinese;" + a + ":FollowGlobal"),
                "Java and native received inconsistent rule order or casing");
        var hints = List.of(new PackageHint("folder","a.chk",5,"aa"),new PackageHint("folder","b.chk",6,"bb"));
        var one = new PckIndex(new File("a.chk"),5,0,"aa", Map.of(11L,new PckMedia(0,2)));
        var two = new PckIndex(new File("b.chk"),6,0,"bb", Map.of(21L,new PckMedia(0,2)));
        var stale = new PckIndex(new File("older.chk"),9,0,"stale", Map.of(21L,new PckMedia(0,2)));
        var actors = sets.values().stream().filter(s->!s.characterId().equals("*")).toList();
        var coverage = new Coverage(hints,actors);
        coverage.accept(stale);
        check(coverage.selected().get(b) == stale, "single compatible source fallback lost");
        coverage.accept(new PckIndex(one.path(), one.size(), 0, one.headerSha256(), Map.of()));
        check(coverage.selected().isEmpty(), "identified but incomplete baseline borrowed an old package");
        coverage.accept(one);
        var partial = coverage.selected();
        check(partial.size() == 1 && partial.get(a) == one, "missing actor suppressed a valid one or borrowed stale data");
        coverage.accept(two);
        var both = coverage.selected();
        check(coverage.complete() && both.size() == 2 && both.get(b) == two && both.get(a) == one, "split current sources not recognized");
        catalogs.put(1, entry(a,0, 0,10,11, 1,10,12));
        var partialSets = readSelectedRouteSets(catalogs, Map.of("*",0,a,-1,b,0),2,failures);
        check(!failures.isEmpty() && partialSets.size() == 1 && partialSets.values().iterator().next().characterId().equals(b),
                "corrupt exclusions leaked the default or suppressed another actor");
    }

    private static InputStream pack(String id, int seconds, boolean audio) throws Exception {
        var line = new JSONObject().put("voiceId", "greet").put("characterId", "chr_0001_a")
                .put("file", "audio/line.wem").put("durationSeconds",seconds);
        var manifest = new JSONObject().put("kind","betterendfield-voice-pack").put("schemaVersion",1)
                .put("id",id).put("version","1").put("name",id).put("entries", new JSONArray().put(line));
        ByteArrayOutputStream stream = new ByteArrayOutputStream();
        try (ZipOutputStream zip = new ZipOutputStream(stream)) {
            zip.putNextEntry(new ZipEntry("manifest.json"));
            zip.write(manifest.toString().getBytes(StandardCharsets.UTF_8));
            if (audio) {
                zip.putNextEntry(new ZipEntry("audio/line.wem"));
                zip.write(new byte[]{(byte)seconds,0});
            }
        }
        return new ByteArrayInputStream(stream.toByteArray());
    }

    private static void cache(Path sandbox) throws Exception {
        Path output = sandbox.resolve("voice.english.chr_0001_a.becat");
        var source = new PckIndex(sandbox.resolve("sample.chk").toFile(), 128, 9, "aa", Map.of(11L, new PckMedia(64,2)));
        var routes = new RouteSet("chr_0001_a", 1, new TreeMap<>(Map.of(10L,11L)), "");
        var bytes = ByteBuffer.allocate(66).order(ByteOrder.LITTLE_ENDIAN);
        bytes.put("BEVCAT01".getBytes(StandardCharsets.US_ASCII)).putShort((short)3).putShort((short)1)
                .putInt(1).putInt(62).putLong(36).putLong(60).putInt(10).putInt(11).putLong(60)
                .putInt(2).putInt(-1).putShort((short)42).putInt(0);
        Files.write(output, bytes.array());
        var report = new JSONObject().put("schemaVersion",2).put("kind","betterendfield-voice-catalog")
                .put("catalogVersion",3).put("platform","android").put("characterId",routes.characterId())
                .put("language",1).put("entryCount",1).put("catalogIndexSha256","baseline")
                .put("sourcePackage",source.path().getAbsolutePath()).put("sourcePackageSize",source.size())
                .put("sourcePackageLastModified",source.lastModified()).put("sourcePackageHeaderSha256","aa")
                .put("catalogLength",bytes.capacity());
        Files.writeString(Path.of(output + ".json"),report.toString());
        check(isCurrentCatalog(output.toFile(), "baseline", source, routes), "valid prepared catalog unavailable");
        check(!isCurrentCatalog(output.toFile(), "new-index", source, routes), "changed baseline used stale routes");
        Files.write(output, bytes.putInt(40, 999).array());
        check(!isCurrentCatalog(output.toFile(), "baseline", source, routes), "same-size damaged route table reused");
    }

    public static void main(String[] args) throws Exception {
        coverage();
        var prefs = ModuleSettingsFovTest.preferences();
        Path sandbox = Files.createTempDirectory(Path.of(args[0]), "voice-");
        cache(sandbox);
        Context app = new Context(prefs, sandbox.toFile());
        JSONObject index = new JSONObject().put("schemaVersion",2).put("kind","betterendfield-voice-catalog-index")
                .put("catalogs", new JSONArray().put(entry("chr_0001_a",0,0,12,23)));
        GameResourceStore.install(app,new ByteArrayInputStream(GameResourceStoreHostTest.core("1.1.1.1",index.toString())));
        JSONObject partial = new JSONObject(index.toString());
        partial.getJSONArray("catalogs").put("broken").put(new JSONObject().put("characterId", "chr_0001_a"));
        VoiceCatalogIndex catalog = VoiceCatalogIndex.parse(new JSONObject(), partial);
        check(catalog.hasLanguage("chr_0001_a", 0) && !catalog.hasLanguage("chr_0001_a", 1)
                && !catalog.hasLanguage("*", 0), "picker misreported sparse catalog coverage");
        VoiceReplacementPackageService.install(app,app,pack("a",1,true));
        VoiceReplacementPackageService.install(app,app,pack("b",2,true));
        var packs = VoiceReplacementPackageService.list(app);
        check(packs.get(0).id().equals("b") && packs.get(0).effectiveCount() == 1 &&
                packs.get(1).effectiveCount() == 0, "first pack did not win");
        String revision = VoiceReplacementPackageService.revision(prefs.getAll());
        File previous = VoiceReplacementPackageService.managerCatalog(app,revision);
        ByteBuffer bytes = ByteBuffer.wrap(Files.readAllBytes(previous.toPath())).order(ByteOrder.LITTLE_ENDIAN);
        check(bytes.get(60) == 2 && bytes.getFloat(bytes.limit()-4) == 2f, "duration and audio winners diverged");
        try {VoiceReplacementPackageService.install(app,app,pack("a",3,false));throw new AssertionError("missing shadowed import accepted");}
        catch(IOException expected){}
        check(previous.isFile() && VoiceReplacementPackageService.revision(prefs.getAll()).equals(revision), "failed replacement lost old catalog");
        ModuleSettingsFovTest.rejectNextCommit();
        try {VoiceReplacementPackageService.move(app,"a",-1);throw new AssertionError("failed preferences accepted");}
        catch(IOException expected){}
        check(previous.isFile() && VoiceReplacementPackageService.revision(prefs.getAll()).equals(revision), "failed save changed active generation");
        Path bad = sandbox.resolve("betterendfieldnext/voice-packs/b/manifest.json");
        JSONObject broken = new JSONObject(Files.readString(bad));
        broken.put("name", JSONObject.NULL);
        Files.writeString(bad,broken.toString());
        check(!VoiceReplacementPackageService.list(app).get(0).error().isEmpty(), "null display name accepted");
        broken.remove("name");
        Files.writeString(bad,broken.toString());
        packs = VoiceReplacementPackageService.list(app);
        check(packs.size() == 2 && !packs.get(0).error().isEmpty() && packs.get(1).effectiveCount() == 1,
                "damaged manifest consumed claims");
        VoiceReplacementPackageService.setEnabled(app,"a",false);
        check(VoiceReplacementPackageService.revision(prefs.getAll()).isEmpty(), "inactive catalog remained eligible");
        VoiceReplacementPackageService.setEnabled(app,"a",true);
        check(!VoiceReplacementPackageService.revision(prefs.getAll()).isEmpty(), "bad pack blocked valid pack activation");
        VoiceReplacementPackageService.setEnabled(app,"b",false);
        VoiceReplacementPackageService.remove(app,"b");
        check(!Files.exists(bad) && VoiceReplacementPackageService.list(app).size() == 1, "bad pack not removable");
        VoiceReplacementPackageService.setEnabled(app,"a",false);
        ModuleSettings.setVoiceRules(app,"chr_0001_a:Japanese");
        check(ModuleConfigurations.read(prefs.getAll()).voiceRevision().isEmpty(), "normal rules revived custom catalog");
        System.out.println("PASS voice package isolation, exact priority, rollback, expiry, wildcard exceptions and source selection");
    }
}
