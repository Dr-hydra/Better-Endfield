package dev.betterendfield.next;

import android.content.Context;
import java.io.ByteArrayInputStream;
import java.io.IOException;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.ArrayList;
import java.util.UUID;
import org.json.*;

public final class MmdInstalledResourcesTest {
    private static JSONObject work(String id,String revision) throws Exception {
        JSONArray files = new JSONArray();
        for (String name : new String[]{"set.ini","f0.vmd"}) {
            String remote = "mmd-" + id + "-" + (revision.isEmpty() ? "" : revision + "-") + name;
            files.put(new JSONObject().put("remote", remote).put("name", name).put("bytes", 2));
        }
        return new JSONObject().put("generation",id).put("folder",id).put("revision",revision).put("files",files);
    }
    public static void main(String[] args) throws Exception {
        Path sandbox = Files.createTempDirectory(Path.of(args[0]), "mmd-");
        Context app = new Context(null, sandbox.toFile());
        Path root = sandbox.resolve("betterendfieldnext/mmd");
        String a=UUID.randomUUID().toString(), b=UUID.randomUUID().toString(), old=UUID.randomUUID().toString();
        Path first=root.resolve(a).resolve("f0.vmd"), second=root.resolve(b).resolve("f0.vmd");
        Files.createDirectories(root.resolve(old));
        var logs = new ArrayList<String>();
        var partial = new JSONArray().put(work(a,"")).put(new JSONObject()).put(work(b,""));
        MmdInstalledResources.prepare(app, partial.toString(), name -> new ByteArrayInputStream(new byte[]{1,2}), logs::add);
        if (!Files.exists(first) || !Files.exists(second) || !Files.exists(root.resolve(old)) ||
                logs.stream().noneMatch(s -> s.contains("unavailable"))) throw new AssertionError("bad entry hid or deleted a valid work: " + logs);
        var next = new JSONArray().put(work(a,UUID.randomUUID().toString())).put(work(b,""));
        MmdInstalledResources.prepare(app, next.toString(), name -> {
            if (name.endsWith(".vmd")) throw new IOException("injected disconnect");
            return new ByteArrayInputStream(new byte[]{3,4});
        }, logs::add);
        if (Files.readAllBytes(first)[0]!=1 || !Files.exists(root.resolve(old))) throw new AssertionError("disconnect replaced the previous work");
        MmdInstalledResources.prepare(app, next.toString(), name -> new ByteArrayInputStream(new byte[]{3,4}), logs::add);
        if (Files.readAllBytes(first)[0]!=3 || Files.readAllBytes(second)[0]!=1 || Files.exists(root.resolve(old)))
            throw new AssertionError("new generation did not replace exactly one work: " + logs + " bytes " + Files.readAllBytes(first)[0] + "," + Files.readAllBytes(second)[0]);
        MmdInstalledResources.prepare(app, next.toString(), name -> {throw new AssertionError("valid cache reopened");}, logs::add);
        System.out.println("PASS MMD entry isolation, revision swap, disconnected rollback and stale-entry cleanup");
    }
}
