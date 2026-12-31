package dev.betterendfield.next;

import android.content.Context;
import org.json.JSONArray;
import org.json.JSONObject;
import java.io.File;
import java.nio.file.Files;

/** Host-only check of production updater preparation and startup experiment flags. */
public final class BemOverlayPreparationTest {
    public static void main(String[] args) throws Exception {
        File directory = new File(args[0]), installed = new File(directory, "betterendfieldnext/installed-models");
        if (!installed.isDirectory() && !installed.mkdirs()) throw new AssertionError("Cannot create fixture");
        String generation = "11111111-1111-4111-8111-111111111111";
        File existing = new File(installed, generation + ".bem"); Files.write(existing.toPath(), new byte[]{1});
        JSONObject entry = new JSONObject().put("generation", generation).put("remote", "bem-" + generation + ".bem")
                .put("package_id", "fixture").put("character_id", "same").put("enabled", true).put("bem_minor", 3).put("bytes", 1)
                .put("default_options", "body:on").put("selected_options", "body:on").put("default_parameters", "shape:400").put("selected_parameters", "shape:700")
                .put("option_groups", new JSONArray().put(new JSONObject().put("id", "body").put("name", "Body").put("default", "on")
                    .put("choices", new JSONArray().put(new JSONObject().put("id", "on")).put(new JSONObject().put("id", "off")))))
                .put("parameters", new JSONArray().put(new JSONObject().put("id", "shape").put("name", "Shape").put("min", 0).put("max", 1000)
                    .put("step", 10).put("default", 400).put("neutral", 0)));
        Context context = new Context(null, directory);
        BemInstalledResources.Source source = name -> { throw new AssertionError("Recopied an installed generation"); };
        String config = BemInstalledResources.prepare(context, new JSONArray().put(entry).toString(), source, value -> {}, true, true, true);
        check(config.contains("skip_validation=1;hot_switch=1;fast_loading=1;clone_support=0"), "latched developer mode dropped");
        check(config.contains(";compatibility_mode=0;"), "old packages must try the new runtime by default");
        String legacy=BemInstalledResources.prepare(context,
                new BemHotSwitchUpdate.Selection(new JSONArray().put(entry).toString(),true),source,value->{},
                true,true,true,false,false,false,false,0);
        check(legacy.equals(config.replace(";compatibility_mode=0;", ";compatibility_mode=1;")),
                "compatibility selection modified the model path, options or other switches");
        String cloneConfig=BemInstalledResources.prepare(context,new JSONArray().put(entry).toString(),source,value->{},false,false,false,false,true);
        check(cloneConfig.contains("hot_switch=0;fast_loading=0;clone_support=1"), "clone support is not independent of hot switch");
        check(config.contains("options=body:on;parameters=shape:700"), "selections dropped");
        entry.put("selected_options", "body:off").put("selected_parameters", "shape:800");
        String updated = BemInstalledResources.prepare(context, new JSONArray().put(entry).toString(), source, value -> {}, true, true, true);
        check(updated.contains("packages=" + existing.getAbsolutePath()), "created a second model path");
        check(updated.contains("options=body:off;parameters=shape:800"), "selection update lost fields");
        JSONObject v2=new JSONObject(entry.toString()).put("bem_major",2).put("bem_minor",0)
                .put("target_kind","character").put("target_id","same")
                .put("resource_keys",new JSONArray().put("android-arm64:same_postmodel"));
        String composable=BemInstalledResources.prepare(context,new JSONArray().put(v2).toString(),source,value->{});
        check(composable.contains("appearances=;options=body:off;parameters=shape:800"), "2.0 options mistaken for appearance");
        v2.put("option_groups",new JSONArray()).put("parameters",new JSONArray())
                .put("default_options","").put("selected_options","").put("selected_parameters","");
        String additions=BemInstalledResources.prepare(context,new JSONArray().put(v2).toString(),source,value->{});
        check(additions.contains("packages="+existing.getAbsolutePath()+";appearances=;options=;parameters=;"),
                "2.0 plan-only addition lost");
        v2.remove("option_groups");
        v2.put("default_appearance","main").put("appearances",new JSONArray().put("main"));
        String fixed=BemInstalledResources.prepare(context,new JSONArray().put(v2).toString(),source,value->{});
        check(fixed.contains("appearances=main;options=;parameters=;"), "2.0 fixed appearance mistaken for options");
        entry.put("enabled", false);
        String empty = BemInstalledResources.prepare(context, new JSONArray().put(entry).toString(), source, value -> {}, true, true, true);
        check(empty.contains("packages=;appearances=;options=;parameters=;skip_validation=1;hot_switch=1"), "disable all lost runtime mode");
        check(existing.isFile() && existing.length() == 1, "deleted resident generation during update");
        resourceTargets(new File(directory, "bem14-preparation"));
        System.out.println("PASS BEM overlay preparation: unchanged resources, option/shape updates, empty selection and latched skip-validation");
    }

    private static void resourceTargets(File directory) throws Exception {
        File installed = new File(directory, "betterendfieldnext/installed-models");
        if (!installed.isDirectory() && !installed.mkdirs()) throw new AssertionError("Cannot create BEM 1.4 fixture");
        // Synthetic resource names exercise the manager contract, not live Android asset discovery.
        JSONObject normal = resourceEntry(installed, 1, "character", "zhuangfy", "body:on", "shape:400",
                "android-arm64:normal", "android-arm64:normal_ui");
        JSONObject ultimate = resourceEntry(installed, 2, "character", "zhuangfy", "body:off", "shape:700",
                "android-arm64:ultimate", "windows-x64:shared");
        JSONObject weapon = resourceEntry(installed, 3, "weapon", "zhuangfy", "body:on", "shape:800",
                "android-arm64:sword", "windows-x64:shared");
        JSONObject windowsOnly = resourceEntry(null, 4, "weapon", "other", "body:on", "shape:400",
                "windows-x64:android_unavailable");
        JSONArray entries = new JSONArray().put(normal).put(ultimate).put(weapon).put(windowsOnly);
        String original = entries.toString();
        Context context = new Context(null, directory);
        BemInstalledResources.Source source = name -> { throw new AssertionError("Unexpected copy of " + name); };
        String config = BemInstalledResources.prepare(context, original, source, value -> {}, true, true, true);
        checkConfig(config, installed, new JSONObject[]{normal, ultimate, weapon},
                "body:on,body:off,body:on", "shape:400,shape:700,shape:800");
        check(original.equals(entries.toString()), "BEM 1.4 preparation changed the source snapshot");

        // An overlapping Android root wins even under a different owner; Windows overlap has no effect.
        JSONObject replacement = resourceEntry(installed, 5, "character", "other", "body:off", "shape:900",
                "android-arm64:ultimate", "windows-x64:normal");
        entries.put(replacement);
        config = BemInstalledResources.prepare(context, entries.toString(), source, value -> {}, true, true, true);
        checkConfig(config, installed, new JSONObject[]{normal, weapon, replacement},
                "body:on,body:on,body:off", "shape:400,shape:800,shape:900");
        check(ultimate.getBoolean("enabled") && windowsOnly.getBoolean("enabled"), "Conflict filtering mutated stored enable flags");
        check(new File(installed, ultimate.getString("generation") + ".bem").isFile(), "Hot update deleted a resident form");

        JSONArray disabled = new JSONArray();
        for (int i = 0; i < entries.length(); ++i)
            disabled.put(new JSONObject().put("generation", entries.getJSONObject(i).getString("generation")).put("enabled", false));
        config = BemInstalledResources.prepare(context, OverlayWritePolicy.apply(entries, disabled).toString(), source,
                value -> {}, true, true, true);
        checkConfig(config, installed, new JSONObject[0], "", "");
        // Legacy metadata must not cause two packages to claim one resource.
        JSONObject main=resourceEntry(installed,6,"character","role","body:off","shape:600","android-arm64:role_postmodel")
                .put("bem_major",2).put("bem_minor",0).put("can_stack",true);
        JSONObject oldAddon=resourceEntry(installed,7,"character","role","body:on","shape:700","android-arm64:role_postmodel")
                .put("bem_major",2).put("bem_minor",0).put("can_stack",true).put("prefab_extension",true);
        JSONObject second=resourceEntry(installed,8,"character","role","body:on","shape:800","android-arm64:role_postmodel")
                .put("bem_major",2).put("bem_minor",0);
        JSONArray restored=BemOptions.exclusive(new JSONArray().put(main).put(oldAddon));
        check(restored.length()==2 && restored.getJSONObject(0).getBoolean("enabled") && !restored.getJSONObject(1).getBoolean("enabled")
                        && restored.getJSONObject(1).getString("selected_parameters").equals("shape:700"),
                "legacy duplicate resource did not keep the primary selection and saved options");
        String selected=BemInstalledResources.prepare(context,new BemHotSwitchUpdate.Selection(restored.toString(),true),
                source,value->{},false,true,true,false,false,false,false,3);
        check(selected.contains(";options=body:off;parameters=shape:600;") && selected.endsWith(";compatibility_mode=1;probe_level=3"),
                "2.0 resource conflict lost compatibility mode or forwarded a disabled package");
        JSONArray enabled=OverlayWritePolicy.apply(restored,new JSONArray().put(new JSONObject()
                .put("generation",oldAddon.getString("generation")).put("enabled",true)));
        check(!enabled.getJSONObject(0).getBoolean("enabled") && enabled.getJSONObject(1).getBoolean("enabled"),
                "explicitly selecting the other package did not replace the old model");
        check(BemOptions.conflicts(main,second) && BemOptions.conflicts(main,oldAddon),
                "2.0 packages with the same resource did not conflict");
        JSONObject event=new JSONObject(oldAddon.toString()).put("resource_keys",new JSONArray().put("android-arm64:role_skill"))
                .put("option_groups",new JSONArray()).put("parameters",new JSONArray())
                .put("default_options","").put("selected_options","").put("default_parameters","").put("selected_parameters","");
        JSONArray independent=new JSONArray().put(event).put(main);
        String eventConfig=BemInstalledResources.prepare(context,independent.toString(),source,value->{},false,true,true);
        check(eventConfig.contains(";appearances=,;options=,body:off;parameters=,shape:600;"),
                "an independent plan-only resource shifted the character model's selections");
        File cache=new File(installed,".bem-cache");
        File active=new File(cache,main.getString("generation")+".bem");
        File retired=new File(cache,second.getString("generation")+".bem");
        Files.createDirectories(active.toPath());Files.createDirectories(retired.toPath());
        File activeBundle=new File(active,"64-16120740-100.ab");
        File inactiveBundle=new File(retired,"65-16120740--101.ab");
        File stagedBundle=new File(retired,"65-16120740--101.ab.234.tmp");
        File external=new File(retired,"custom.ab");
        for(File f:new File[]{activeBundle,inactiveBundle,stagedBundle,external}) Files.write(f.toPath(),new byte[]{1});
        BemInstalledResources.prepare(context,independent.toString(),source,value->{},false,true,true,false);
        check(inactiveBundle.exists() && stagedBundle.exists(),"hot switch pruned a live reader's bundle");
        BemInstalledResources.prepare(context,independent.toString(),source,value->{},false,true,true,true);
        check(activeBundle.exists() && external.exists() && !inactiveBundle.exists() && !stagedBundle.exists(),
                "cold-start cleanup crossed generations or removed an unknown file");
        Files.delete(activeBundle.toPath());Files.delete(external.toPath());
        String probeOnly=BemInstalledResources.prepare(context,new BemHotSwitchUpdate.Selection("[]"),source,value->{},
                false,false,true,false,false,false,false,2);
        check(probeOnly.contains(";packages=;appearances=;") && probeOnly.endsWith(";probe_level=2"),
                "probe required a model or hot switching");
        check(BemInstalledResources.validProbeLevel(-1)==0 && BemInstalledResources.validProbeLevel(4)==0
                && BemInstalledResources.validProbeLevel(1)==1 && BemInstalledResources.validProbeLevel(3)==3,
                "invalid probe settings must not enable collection or show a live control");
        String status = "BE_RUNTIME_V1\nruntime=startup_complete\nmodel.scene_probe=";
        RuntimeSnapshot pending = RuntimeSnapshot.parse(status + "pending\n");
        check(pending.probeWriting() && pending.probeFile().isEmpty(), "queued capture was reported as saved");
        RuntimeSnapshot error = RuntimeSnapshot.parse(status + "error\n");
        check(error.probeError() && !error.failed() && error.probeFile().isEmpty(),
                "failed export was mistaken for a module failure or a completed report");
        String report = "scene-1798713467000-7321.json";
        check(RuntimeSnapshot.parse(status + report + "\n").probeFile().equals(report)
                && RuntimeSnapshot.parse(status + "scene-1798713467000-7321.tmp\n").probeFile().isEmpty()
                && RuntimeSnapshot.parse(status + "../" + report).probeFile().isEmpty(),
                "overlay report path must use the completed JSON filename");
        System.out.println("PASS BEM 2.0 fixed, options, single-resource selection, legacy conflicts, independent plans, probe-only startup and export status");
        System.out.println("PASS BEM 1.4 overlay preparation: multi-resource character/forms/weapons, Android conflicts, Windows-only filtering and aligned selections");
    }

    private static JSONObject resourceEntry(File installed, int number, String kind, String owner,
            String options, String parameters, String... resources) throws Exception {
        String generation = String.format(java.util.Locale.ROOT, "%08d-1111-4111-8111-111111111111", number);
        if (installed != null) Files.write(new File(installed, generation + ".bem").toPath(), new byte[]{(byte) number});
        return new JSONObject().put("generation", generation).put("remote", "bem-" + generation + ".bem")
                .put("package_id", "fixture." + number).put("bem_minor", 4).put("target_kind", kind).put("target_id", owner)
                .put("resource_keys", new JSONArray(resources)).put("enabled", true).put("bytes", 1)
                .put("default_options", "body:on").put("selected_options", options)
                .put("default_parameters", "shape:400").put("selected_parameters", parameters)
                .put("option_groups", new JSONArray().put(new JSONObject().put("id", "body").put("name", "Body").put("default", "on")
                    .put("choices", new JSONArray().put(new JSONObject().put("id", "on")).put(new JSONObject().put("id", "off")))))
                .put("parameters", new JSONArray().put(new JSONObject().put("id", "shape").put("name", "Shape").put("min", 0).put("max", 1000)
                    .put("step", 10).put("default", 400).put("neutral", 0)));
    }

    private static void checkConfig(String actual, File installed, JSONObject[] active, String options, String parameters) throws Exception {
        String[] paths = new String[active.length], appearances = new String[active.length];
        for (int i = 0; i < active.length; ++i) {
            paths[i] = new File(installed, active[i].getString("generation") + ".bem").getAbsolutePath();
            appearances[i] = "";
        }
        String expected = "resource=auto;replace=1;lod_pipeline=1;lod_npc=1;packages=" + String.join(",", paths)
                + ";appearances=" + String.join(",", appearances) + ";options=" + options + ";parameters=" + parameters
                + ";skip_validation=1;hot_switch=1;fast_loading=1;clone_support=0;release_retired_resources=0;force_apply=0"
                + ";compatibility_mode=0;probe_level=0";
        check(expected.equals(actual), "BEM 1.4 runtime configuration differs: " + actual);
    }
    private static void check(boolean value, String message) { if (!value) throw new AssertionError(message); }
}
