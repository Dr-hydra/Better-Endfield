package dev.betterendfield.next;

import android.content.Context;
import android.content.SharedPreferences;
import org.json.JSONArray;
import org.json.JSONObject;
import java.io.*;
import java.nio.file.Files;
import java.util.UUID;

/** Runs the production state/validation code with host filesystem and preference adapters. */
public final class BemPackageStateTest {
    private static int checks;
    private static void check(boolean value,String message) {checks++;if(!value) throw new AssertionError(message);}
    private interface Operation {void run() throws Exception;}
    private static void rejects(Operation operation,String message) throws Exception {
        try {operation.run();throw new AssertionError(message);} catch(IOException expected) {checks++;}
    }
    private static JSONObject entry(String character,boolean enabled) throws Exception {
        String generation=UUID.randomUUID().toString();
        return new JSONObject().put("generation",generation).put("remote","bem-"+generation+".bem")
                .put("character_id",character).put("enabled",enabled).put("name","Fixture")
                .put("package_id","test."+character).put("bytes",4).put("bem_minor",0)
                .put("appearances",new JSONArray().put("default").put("alternate"))
                .put("default_appearance","default").put("selected_appearance","alternate");
    }
    private static JSONObject find(JSONArray entries,String id) throws Exception {
        for(int i=0;i<entries.length();i++) if(id.equals(entries.getJSONObject(i).getString("generation"))) return entries.getJSONObject(i);
        return null;
    }

    private static JSONObject resourceEntry(String kind,String owner,String platform,String resource,boolean enabled) throws Exception {
        JSONObject value=entry(owner,enabled).put("bem_minor",4).put("target_kind",kind).put("target_id",owner)
                .put("package_id","test."+UUID.randomUUID()).put("resource_keys",new JSONArray().put(platform+":"+resource))
                .put("option_groups",new JSONArray()).put("default_options","").put("selected_options","")
                .put("parameters",new JSONArray()).put("default_parameters","");
        value.remove("character_id");return value;
    }

    private static void resourceTargets() throws Exception {
        JSONObject normal=entry("zhuangfy",true).put("resource_keys",new JSONArray()
                .put("windows-x64:normal").put("android-arm64:normal").put("windows-x64:ui").put("android-arm64:ui"));
        JSONObject ultimate=resourceEntry("character","zhuangfy","android-arm64","ultimate",true);
        JSONObject weapon=resourceEntry("weapon","zhuangfy","android-arm64","sword",true);
        JSONObject android=resourceEntry("character","zhuangfy","android-arm64","another_form",true);
        ultimate.getJSONArray("resource_keys").put("windows-x64:shared_windows");
        weapon.getJSONArray("resource_keys").put("windows-x64:shared_windows");
        JSONArray all=new JSONArray().put(normal).put(ultimate).put(weapon).put(android);
        String original=all.toString();
        JSONArray normalized=BemOptions.exclusive(all);
        for(int i=0;i<normalized.length();++i) check(normalized.getJSONObject(i).getBoolean("enabled"),"Distinct resource scopes must coexist");
        check(original.equals(all.toString()),"Target normalization mutated source");
        JSONObject overlap=resourceEntry("character","other","android-arm64","ultimate",true);
        JSONArray installed=BemInstaller.installedIndex(all,overlap,null);
        check(!find(installed,ultimate.getString("generation")).getBoolean("enabled"),"Overlap with another owner was not disabled");
        check(find(installed,normal.getString("generation")).getBoolean("enabled"),"Normal model disabled by ultimate");
        check(find(installed,weapon.getString("generation")).getBoolean("enabled"),"Weapon disabled by ultimate");
        check(find(installed,android.getString("generation")).getBoolean("enabled"),"Another platform disabled by ultimate");
        JSONObject oldIndex=entry("zhuangfy",true);
        check(BemOptions.conflicts(oldIndex,ultimate),"Legacy index without resources must conflict conservatively");
        check(!BemOptions.conflicts(oldIndex,weapon),"Owner ID must include target kind");
        JSONObject otherLegacy=entry("zhuangfy",true).put("package_id","test.otherlegacy")
                .put("resource_keys",new JSONArray().put("windows-x64:different_world").put("windows-x64:different_ui"));
        check(BemOptions.conflicts(normal,otherLegacy),"Two legacy packages must retain same-owner exclusivity even with disjoint roots");
        JSONObject updated=resourceEntry("character","zhuangfy","android-arm64","different_root",true)
                .put("package_id",ultimate.getString("package_id"));
        check(BemOptions.conflicts(updated,ultimate),"Same package ID generations must not be enabled together");
        JSONObject malformed=new JSONObject(ultimate.toString());malformed.remove("resource_keys");
        rejects(()->BemOptions.exclusive(new JSONArray().put(malformed)),"Missing v1.4 resources accepted");
        JSONObject duplicate=new JSONObject(ultimate.toString()).put("resource_keys",new JSONArray()
                .put("windows-x64:ultimate").put("windows-x64:ultimate"));
        rejects(()->BemOptions.exclusive(new JSONArray().put(duplicate)),"Duplicate resource accepted");
        JSONObject invalid=new JSONObject(ultimate.toString()).put("resource_keys",new JSONArray().put("windows-x64:../bad"));
        rejects(()->BemOptions.exclusive(new JSONArray().put(invalid)),"Unsafe resource key accepted");
        JSONObject unknown=new JSONObject(ultimate.toString()).put("target_kind","unknown");
        rejects(()->BemOptions.exclusive(new JSONArray().put(unknown)),"Unknown target kind accepted");
        JSONObject converted=new JSONObject(ultimate.toString()).put("generation",UUID.randomUUID().toString());
        JSONArray conversion=BemInstaller.installedIndex(all,converted,ultimate.getString("generation"));
        check(find(conversion,normal.getString("generation")).getBoolean("enabled") &&
                find(conversion,converted.getString("generation")).getBoolean("enabled"),"Conversion lost disjoint enabled state");
        converted.put("resource_keys",new JSONArray().put("android-arm64:changed"));
        rejects(()->BemInstaller.installedIndex(all,converted,ultimate.getString("generation")),"Conversion changed resource identity");
        JSONObject changedKind=new JSONObject(ultimate.toString()).put("generation",UUID.randomUUID().toString()).put("target_kind","weapon");
        rejects(()->BemInstaller.installedIndex(all,changedKind,null),"Same package ID imported with another target kind");
        JSONObject changedOwner=new JSONObject(ultimate.toString()).put("generation",UUID.randomUUID().toString()).put("target_id","other");
        rejects(()->BemInstaller.installedIndex(all,changedOwner,null),"Same package ID imported with another target owner");
        for(int minor=4;minor<=6;minor++) {
            JSONObject windowsOnly=resourceEntry("character","zhuangfy","windows-x64","ultimate",true).put("bem_minor",minor);
            JSONArray installedFallback=BemInstaller.installedIndex(all,windowsOnly,null);
            check(find(installedFallback,windowsOnly.getString("generation")).getBoolean("enabled"),
                    "BEM 1."+minor+" Windows character fallback was not enabled");
            check(!find(installedFallback,ultimate.getString("generation")).getBoolean("enabled"),
                    "Fallback resource did not replace the matching Android resource");
            windowsOnly.put("enabled",false);
            JSONArray overlay=OverlayWritePolicy.apply(new JSONArray().put(windowsOnly),
                    new JSONArray().put(change(windowsOnly,"enabled",true)));
            check(overlay.getJSONObject(0).getBoolean("enabled"),"Overlay did not enable the Windows character fallback");
            windowsOnly.getJSONArray("resource_keys").put("android-arm64:alternate_ui");
            check(!BemOptions.conflicts(windowsOnly,ultimate),"Explicit Android resources must take priority over Windows fallback");
        }
        App app=new App();app.seed(all);
        BemInstaller.saveAll(app,new JSONArray().put(change(ultimate,"enabled",true)));
        JSONArray saved=BemInstaller.index(app);
        for(int i=0;i<saved.length();++i) check(saved.getJSONObject(i).getBoolean("enabled"),"Saved selection lost disjoint target");
        check(original.equals(all.toString()),"Install or conversion modified source metadata");
        System.out.println("PASS BEM resource targets, Android fallback, platform overlap and conversion identity");
    }
    private static JSONObject optionsEntry(String character) throws Exception {
        JSONObject value=entry(character,true);value.put("bem_minor",1).remove("selected_appearance");
        value.put("default_options","body:on&trim:blue");
        value.put("option_groups",new JSONArray("[{\"id\":\"body\",\"name\":\"Body\",\"default\":\"on\",\"choices\":[{\"id\":\"on\",\"name\":\"On\"},{\"id\":\"off\",\"name\":\"Off\"}]},{\"id\":\"trim\",\"name\":\"Trim\",\"default\":\"blue\",\"available_when\":{\"eq\":[\"body\",\"on\"]},\"choices\":[{\"id\":\"blue\",\"name\":\"Blue\"},{\"id\":\"red\",\"name\":\"Red\"}]}]"));
        value.put("selection_constraints",new JSONArray("[{\"not\":{\"all\":[{\"eq\":[\"body\",\"on\"]},{\"eq\":[\"trim\",\"red\"]}]}}]"));
        value.put("selected_options","body:on&trim:blue");return value;
    }
    private static JSONObject change(JSONObject entry,String field,Object value) throws Exception {
        return new JSONObject().put("generation",entry.getString("generation")).put(field,value);
    }
    private static void coexistenceAndConversion() throws Exception {
        JSONObject first=entry("same",true),inactive=entry("same",false),other=entry("other",true),imported=entry("same",true);
        JSONArray previous=new JSONArray().put(first).put(inactive).put(other);
        String unchanged=previous.toString();
        JSONArray next=BemInstaller.installedIndex(previous,imported,null);
        check(next.length()==4,"Import discarded an installed package");
        check(find(next,imported.getString("generation")).getString("library_id").equals(imported.getString("generation")),
                "A separate install must have its own library identity");
        check(previous.toString().equals(unchanged),"Merge mutated input before commit");
        check(!find(next,first.getString("generation")).getBoolean("enabled"),"Import did not disable old active package");
        check(find(next,inactive.getString("generation")).toString().equals(inactive.toString()),"Import changed inactive sibling selection");
        check(find(next,other.getString("generation")).toString().equals(other.toString()),"Import changed unrelated character");
        check(find(next,imported.getString("generation")).getString("selected_appearance").equals("default"),"Import did not use declared default");
        JSONObject converted=entry("same",true);
        JSONArray conversion=BemInstaller.installedIndex(previous,converted,inactive.getString("generation"));
        check(conversion.length()==3,"Conversion changed number of installed packages");
        check(find(conversion,converted.getString("generation")).getString("library_id").equals(inactive.getString("generation")),
                "Conversion detached the legacy package from its library state");
        check(find(conversion,inactive.getString("generation"))==null,"Conversion retained replaced generation in index");
        check(!find(conversion,converted.getString("generation")).getBoolean("enabled"),"Conversion enabled an inactive target");
        check(find(conversion,first.getString("generation")).getBoolean("enabled"),"Inactive conversion disabled active sibling");
        check(find(conversion,converted.getString("generation")).getString("selected_appearance").equals("alternate"),"Conversion lost saved appearance");
        JSONObject wrong=entry("wrong",true);
        rejects(()->BemInstaller.installedIndex(previous,wrong,inactive.getString("generation")),"Accepted changed conversion character");
        converted.put("appearances",new JSONArray().put("default"));
        rejects(()->BemInstaller.installedIndex(previous,converted,inactive.getString("generation")),"Conversion silently reset invalid choice");
        rejects(()->BemInstaller.installedIndex(previous,imported,UUID.randomUUID().toString()),"Converted a stale target");
        JSONArray activeConversion=BemInstaller.installedIndex(previous,entry("same",true),first.getString("generation"));
        check(activeConversion.length()==3 && !find(activeConversion,inactive.getString("generation")).getBoolean("enabled"),"Active conversion removed or enabled sibling");
        System.out.println("PASS coexistence and conversion boundaries");
    }
    private static final class Preferences implements SharedPreferences {
        String value="[]";boolean failNext;int commits;
        final File root;
        Preferences(File root){this.root=root;}
        public String getString(String key,String fallback){return value;}
        public Editor edit(){return new Editor(){
            String pending;
            public Editor putString(String key,String value){pending=value;return this;}
            public boolean commit(){
                // Match Android: listeners see the new memory value before disk success.
                commits++;value=pending;
                try {
                    check(value.equals(Files.readString(new File(root,"bem-index.json").toPath())),"Published a snapshot before it was durably saved");
                } catch(IOException error){throw new AssertionError(error);}
                boolean result=!failNext;failNext=false;return result;
            }
        };}
    }
    private static final class App extends Context {
        final File root;final Preferences prefs;
        App() throws IOException {root=Files.createTempDirectory("bem-state-test-").toFile();prefs=new Preferences(root);}
        public File getFilesDir(){return root;}
        public Context getApplicationContext(){return this;}
        public SharedPreferences getSharedPreferences(String name,int mode){return prefs;}
        void seed(JSONArray entries){prefs.value=entries.toString();}
    }
    private static void migrationAndImmediateSave() throws Exception {
        App app=new App();JSONObject old=entry("same",true),newer=entry("same",true),other=entry("other",true);
        old.remove("enabled");old.remove("selected_appearance");newer.put("selected_appearance","removed");
        app.seed(new JSONArray().put(old).put(newer).put(other));
        JSONArray migrated=BemInstaller.index(app);
        check(migrated.length()==3,"Migration discarded old installed entries");
        check(!migrated.getJSONObject(0).getBoolean("enabled") && migrated.getJSONObject(1).getBoolean("enabled"),"Migration did not resolve duplicate enabled packages");
        check(migrated.getJSONObject(1).getString("selected_appearance").equals("default"),"Migration did not persist repaired appearance");
        int commits=app.prefs.commits;BemInstaller.index(app);
        check(commits==app.prefs.commits,"Migration is not idempotent");
        FrameworkSettings.offline=true;
        try { BemInstaller.saveAll(app,new JSONArray().put(change(old,"enabled",true))); }
        finally { FrameworkSettings.offline=false; }
        JSONArray enabled=BemInstaller.index(app);
        check(enabled.getJSONObject(0).getBoolean("enabled") && !enabled.getJSONObject(1).getBoolean("enabled"),"Enabling package did not immediately disable sibling");
        check(enabled.getJSONObject(2).toString().equals(other.toString()),"Switch changed unrelated package");
        BemInstaller.saveAll(app,new JSONArray().put(change(old,"appearance","alternate")));
        check(BemInstaller.index(app).getJSONObject(0).getString("selected_appearance").equals("alternate"),"Appearance was not saved immediately");
        String saved=app.prefs.value;
        rejects(()->BemInstaller.select(app,old.getString("generation"),"missing",true),"select bypassed validation");
        check(saved.equals(app.prefs.value),"Invalid appearance changed saved index");
        rejects(()->BemInstaller.saveAll(app,new JSONArray().put(change(old,"enabled",false)).put(change(newer,"appearance","missing"))),"Invalid batch was partly saved");
        check(saved.equals(app.prefs.value),"Invalid batch altered earlier package");
        JSONObject stale=new JSONObject().put("generation",UUID.randomUUID().toString()).put("enabled",true);
        rejects(()->BemInstaller.saveAll(app,new JSONArray().put(stale)),"Accepted stale generation");
        app.prefs.failNext=true;
        rejects(()->BemInstaller.saveAll(app,new JSONArray().put(change(newer,"enabled",true))),"Reported success for failed commit");
        check(saved.equals(app.prefs.value),"Failed commit left optimistic preference value");
        check(saved.equals(Files.readString(new File(app.root,"bem-index.json").toPath())),"Failed commit did not restore durable snapshot");
        BemInstaller.busy=true;
        try {rejects(()->BemInstaller.saveAll(app,new JSONArray().put(change(old,"enabled",false))),"Edited while worker owned transaction");}
        finally {BemInstaller.busy=false;}
        check(saved.equals(app.prefs.value),"Busy write changed preferences");
        rejects(()->BemInstaller.saveAll(app,new JSONArray().put(change(old,"options","body:on"))),"Silently ignored mismatched option type");
        App noDisk=new App();noDisk.seed(BemInstaller.index(app));
        new File(noDisk.root,"bem-index.json.new").mkdir();
        String before=noDisk.prefs.value;
        rejects(()->BemInstaller.saveAll(noDisk,new JSONArray().put(change(newer,"enabled",true))),"Advertised failed durable write");
        check(before.equals(noDisk.prefs.value) && noDisk.prefs.commits==0,"Published preferences after failed disk write");
        App failedMigration=new App();failedMigration.seed(new JSONArray().put(old).put(newer));failedMigration.prefs.failNext=true;
        String legacy=failedMigration.prefs.value;
        try {BemInstaller.index(failedMigration);throw new AssertionError("Exposed migration despite failed save");}
        catch(IllegalStateException expected){checks++;}
        check(legacy.equals(failedMigration.prefs.value),"Failed migration exposed optimistic normalized index");
        JSONObject malformed=entry("malformed",true).put("enabled","unknown");
        rejects(()->BemOptions.exclusive(new JSONArray().put(malformed)),"Defaulted corrupt enabled state to true");
        System.out.println("PASS migration, immediate saves, atomic rejection and failed commit rollback");
    }
    private static void componentValidation() throws Exception {
        App app=new App();JSONObject value=optionsEntry("same");app.seed(new JSONArray().put(value));
        BemInstaller.saveAll(app,new JSONArray().put(change(value,"options","body:off&trim:red")));
        check(BemInstaller.index(app).getJSONObject(0).getString("selected_options").equals("body:off&trim:red"),"Inactive choice was lost");
        String saved=app.prefs.value;
        rejects(()->BemInstaller.saveAll(app,new JSONArray().put(change(value,"options","body:on&trim:red"))),"Saved unreachable combination");
        check(saved.equals(app.prefs.value),"Invalid options changed stored configuration");
        rejects(()->BemOptions.parse(value,"body:on&body:off"),"Accepted duplicate group selection");
        rejects(()->BemOptions.parse(value,"body:unknown"),"Accepted removed choice");
        JSONObject converted=optionsEntry("same");
        JSONArray result=BemInstaller.installedIndex(BemInstaller.index(app),converted,value.getString("generation"));
        check(result.getJSONObject(0).getString("selected_options").equals("body:off&trim:red"),"Conversion lost component selections");
        JSONObject malformed=optionsEntry("same");
        malformed.getJSONArray("option_groups").put(malformed.getJSONArray("option_groups").getJSONObject(0));
        rejects(()->BemOptions.parse(malformed,malformed.getString("default_options")),"Accepted duplicate metadata groups");
        value.put("selected_options","body:on&trim:red");app.seed(new JSONArray().put(value));
        check(BemInstaller.index(app).getJSONObject(0).getString("selected_options").equals("body:on&trim:blue"),"Legacy invalid option selection was not durably repaired");
        System.out.println("PASS component constraints, saved choices and metadata validation");
    }
    private static void runtimeDefenseAndRemoval() throws Exception {
        App app=new App();JSONObject older=entry("same",true),newer=entry("same",true),other=entry("other",true);
        java.util.List<String> opened=new java.util.ArrayList<>();
        BemInstalledResources.Source source=name->{opened.add(name);return new ByteArrayInputStream(new byte[4]);};
        String config=BemInstalledResources.prepare(app,new JSONArray().put(older).put(newer).put(other).toString(),source,message->{});
        check(opened.size()==2 && !opened.contains(older.getString("remote")),"Runtime materialized two packages for one character");
        check(config.contains(newer.getString("generation")) && !config.contains(older.getString("generation")),"Runtime advertised duplicate character");
        JSONObject invalid=optionsEntry("bad").put("selected_options","body:on&trim:red");
        java.util.List<String> diagnostics=new java.util.ArrayList<>();
        String rejected=BemInstalledResources.prepare(app,new JSONArray().put(invalid).toString(),source,diagnostics::add);
        check(rejected.isEmpty() && diagnostics.stream().anyMatch(line->line.startsWith("Installed BEM item skipped due to error:")),
            "Runtime advertised unreachable options or silently ignored the error");
        check(opened.size()==2,"Runtime read invalid package before selection validation");
        JSONObject empty=optionsEntry("empty").put("option_groups",new JSONArray()).put("selection_constraints",new JSONArray()).put("default_options","").put("selected_options","");
        check(BemInstalledResources.prepare(app,new JSONArray().put(empty).toString(),source,message->{}).contains("options="),"Runtime rejected zero option groups");
        String stale=UUID.randomUUID().toString();File root=new File(app.root,"bem-installed");root.mkdirs();
        for(String id:new String[]{older.getString("generation"),newer.getString("generation"),other.getString("generation"),stale}) {
            File folder=new File(root,id);folder.mkdir();Files.writeString(new File(folder,"installed.bem").toPath(),"test");
            Files.writeString(new File(folder,"report.json").toPath(),"{\"character_id\":\"same\"}");
        }
        older.put("enabled",false);app.seed(new JSONArray().put(older).put(newer).put(other));
        BemInstaller.remove(app,older.getString("generation"));
        long deadline=System.currentTimeMillis()+5000;
        while(BemInstaller.busy && System.currentTimeMillis()<deadline) Thread.sleep(10);
        check(!BemInstaller.busy,"Removal worker did not finish");
        check(BemInstaller.index(app).length()==2,"Removal discarded sibling index entries");
        check(!new File(root,older.getString("generation")).exists(),"Removal did not delete target generation");
        check(new File(root,newer.getString("generation")+"/installed.bem").isFile(),"Removal deleted installed sibling");
        check(new File(root,other.getString("generation")+"/installed.bem").isFile(),"Removal deleted unrelated package");
        check(new File(root,stale+"/installed.bem").isFile(),"Removal swept unindexed same-character generation");
        System.out.println("PASS runtime duplicate/selection defenses and generation-only removal");
    }
    private static JSONObject parameterEntry(String character) throws Exception {
        JSONObject value=optionsEntry(character).put("bem_minor",3);
        value.put("parameters",new JSONArray("[{\"id\":\"size\",\"name\":\"Size\",\"min\":0,\"max\":1000,\"step\":10,\"default\":500,\"neutral\":0},{\"id\":\"trim_size\",\"name\":\"Trim size\",\"min\":100,\"max\":900,\"step\":20,\"default\":500,\"neutral\":100,\"available_when\":{\"eq\":[\"body\",\"on\"]}}]"));
        value.put("default_parameters","size:500&trim_size:500");
        return value;
    }
    private static void continuousParameters() throws Exception {
        App app=new App();JSONObject value=parameterEntry("shape");app.seed(new JSONArray().put(value));
        JSONObject current=BemInstaller.index(app).getJSONObject(0);
        check(current.getString("selected_parameters").equals("size:500&trim_size:500"),"BEM 1.3 defaults did not persist");
        int commits=app.prefs.commits;BemInstaller.index(app);check(commits==app.prefs.commits,"BEM 1.3 migration is not idempotent");
        BemInstaller.saveAll(app,new JSONArray().put(change(value,"parameters","trim_size:740&size:820")).put(change(value,"options","body:off&trim:red")));
        current=BemInstaller.index(app).getJSONObject(0);
        check(current.getString("selected_parameters").equals("size:820&trim_size:740"),"Parameter selection was not canonical/atomic with options");
        java.util.Map<String,Integer> saved=BemParameters.parse(current,current.getString("selected_parameters"));
        java.util.Map<String,Integer> effective=BemParameters.effective(current,saved,BemOptions.parse(current,current.getString("selected_options")));
        check(effective.get("trim_size")==100 && saved.get("trim_size")==740,"Hidden parameter did not use neutral/preserve saved value");
        String before=app.prefs.value;
        for(String invalid:new String[]{"size:821","size:1001","size:-1","size:0.5","size:20&size:30","missing:100"})
            rejects(()->BemInstaller.saveAll(app,new JSONArray().put(change(value,"parameters",invalid))),"Accepted invalid BEM 1.3 parameter "+invalid);
        check(before.equals(app.prefs.value),"Rejected parameter changed persisted snapshot");
        JSONObject downgrade=optionsEntry("shape");
        JSONArray downgraded=BemInstaller.installedIndex(BemInstaller.index(app),downgrade,value.getString("generation"));
        check(downgraded.getJSONObject(0).getString("selected_parameters").isEmpty(),"Downgrade advertised unsupported parameters");
        check(downgraded.getJSONObject(0).getString("remembered_parameters").equals("size:820&trim_size:740"),"Downgrade lost remembered parameters");
        JSONObject upgrade=parameterEntry("shape");
        JSONArray upgraded=BemInstaller.installedIndex(downgraded,upgrade,downgrade.getString("generation"));
        check(upgraded.getJSONObject(0).getString("selected_parameters").equals("size:820&trim_size:740"),"Upgrade did not restore parameter values");
        JSONArray reimported=BemInstaller.installedIndex(upgraded,parameterEntry("shape"),null);
        check(reimported.getJSONObject(reimported.length()-1).getString("selected_parameters").equals("size:820&trim_size:740"),"Same-package reimport discarded slider values");
        JSONObject resized=parameterEntry("shape");resized.getJSONArray("parameters").getJSONObject(0).put("max",600);
        JSONArray adapted=BemInstaller.installedIndex(upgraded,resized,upgrade.getString("generation"));
        check(adapted.getJSONObject(0).getString("selected_parameters").equals("size:500&trim_size:740"),"Range change did not repair only invalid parameter");
        JSONObject malformed=parameterEntry("shape");malformed.getJSONArray("parameters").getJSONObject(0).put("step",0);
        rejects(()->BemParameters.parse(malformed,""),"Accepted zero step metadata");
        malformed.getJSONArray("parameters").getJSONObject(0).put("step",10).put("min",0.0);
        rejects(()->BemParameters.parse(malformed,""),"Coerced floating point metadata ticks");
        App game=new App();java.util.List<String> opened=new java.util.ArrayList<>();
        BemInstalledResources.Source source=name->{opened.add(name);return new ByteArrayInputStream(new byte[4]);};
        JSONObject first=upgraded.getJSONObject(0),legacy=entry("legacy",true);
        String runtime=BemInstalledResources.prepare(game,new JSONArray().put(first).put(legacy).toString(),source,message->{},false,true,false);
        check(runtime.contains(";parameters=size:820&trim_size:740,;skip_validation="),"Runtime parameter slots did not align with legacy package");
        String next=BemInstalledResources.prepare(game,new JSONArray().put(new JSONObject(first.toString()).put("selected_parameters","size:800&trim_size:740")).put(legacy).toString(),source,message->{},false,true,false);
        check(!next.equals(runtime) && opened.size()==2,"Parameter-only update recopied immutable generations or left configuration unchanged");
        JSONObject corrupt=new JSONObject(first.toString()).put("selected_parameters","size:821");
        java.util.List<String> diagnostics=new java.util.ArrayList<>();
        String filtered=BemInstalledResources.prepare(game,new JSONArray().put(corrupt).put(legacy).toString(),
            source,diagnostics::add,true,true,false);
        check(diagnostics.stream().anyMatch(line->line.startsWith("Installed BEM item skipped due to error:"))
            && !filtered.contains(corrupt.getString("generation")) && filtered.contains(legacy.getString("generation"))
            && !filtered.contains("size:821"),"Invalid ticks must be rejected without dropping the next valid package");
        check(opened.size()==2,"Invalid parameter opened payload before validation");
        JSONObject incomplete=entry("incomplete",true);
        String partial=BemInstalledResources.prepare(game,new JSONArray().put(incomplete).put(legacy).toString(),
                name->new ByteArrayInputStream(new byte[3]),diagnostics::add,false,true,false);
        check(!partial.contains(incomplete.getString("generation")) && partial.contains(legacy.getString("generation")),
                "A truncated stream was accepted or invalidated its healthy sibling");
        var working=BemInstalledResources.prepareSelection(game,new JSONArray().put(legacy).toString(),
                source,diagnostics::add,false,true,false,false,false,false,false,null);
        JSONObject unavailable=entry("legacy",true);
        String request=new JSONArray().put(unavailable).toString();
        BemInstalledResources.Source offline=name->{throw new IOException("offline");};
        rejects(()->BemInstalledResources.prepareSelection(game,request,offline,diagnostics::add,
                false,true,false,false,false,false,false,working),"A failed preparation sent disable-all");
        var startup=BemInstalledResources.prepareSelection(game,request,offline,diagnostics::add,
                false,true,false,true,false,false,false,null);
        check(!startup.complete(),"Failed startup suppressed later preparation");
        var mixed=BemInstalledResources.prepareSelection(game,new JSONArray().put(first).put(unavailable).toString(),
                offline,diagnostics::add,false,true,false,false,false,false,false,working);
        check(!mixed.complete() && mixed.configuration().contains(legacy.getString("generation")) &&
                mixed.configuration().contains(first.getString("generation")),
                "Partial preparation removed a working owner or blocked a healthy sibling");
        var recovered=BemInstalledResources.prepareSelection(game,request,source,diagnostics::add,
                false,true,false,false,false,false,false,mixed);
        check(recovered.complete() && recovered.configuration().contains(unavailable.getString("generation"))
                && !recovered.configuration().contains(legacy.getString("generation")),"Retry retained a stale model");
        var disabled=BemInstalledResources.prepareSelection(game,"[]",offline,diagnostics::add,
                false,true,false,false,false,false,false,recovered);
        check(disabled.complete() && disabled.configuration().contains("packages=;"),"Explicit disable was blocked");
        byte[] original=Files.readAllBytes(new File(game.root,"betterendfieldnext/installed-models/"+first.getString("generation")+".bem").toPath());
        check(java.util.Arrays.equals(original,new byte[4]),"Runtime materialization rewrote package payload");
        System.out.println("PASS BEM 1.3 defaults, atomic saves, hidden weights, upgrades, runtime payload preservation and selection updates");
    }
    private static void realShapePayload(String path) throws Exception {
        byte[] bytes=Files.readAllBytes(java.nio.file.Path.of(path));
        java.nio.ByteBuffer header=java.nio.ByteBuffer.wrap(bytes).order(java.nio.ByteOrder.LITTLE_ENDIAN);
        check(bytes.length>=40 && header.getShort(8)==1 && header.getShort(10)==3,"Expected real BEM 1.3 fixture header");
        int manifestSize=Math.toIntExact(header.getLong(24));
        JSONObject manifest=new JSONObject(new String(bytes,40,manifestSize,java.nio.charset.StandardCharsets.UTF_8));
        JSONObject entry=parameterEntry(manifest.getJSONObject("target").getString("character_id"));
        entry.put("package_id",manifest.getString("package_id")).put("name",manifest.getString("name")).put("bytes",bytes.length)
             .put("option_groups",manifest.getJSONArray("option_groups")).put("parameters",manifest.getJSONArray("parameters"))
             .put("selection_constraints",manifest.optJSONArray("selection_constraints"));
        entry.put("default_options",BemOptions.encode(BemOptions.parse(entry,"")));
        entry.put("default_parameters",BemParameters.encode(BemParameters.parse(entry,"")));
        App app=new App();app.seed(new JSONArray().put(entry));JSONObject installed=BemInstaller.index(app).getJSONObject(0);
        java.util.Map<String,Integer> weights=BemParameters.parse(installed,installed.getString("selected_parameters"));
        JSONObject parameter=installed.getJSONArray("parameters").getJSONObject(0);String id=parameter.getString("id");
        weights.put(id,BemParameters.snap(parameter,500));
        BemInstaller.saveAll(app,new JSONArray().put(change(installed,"parameters",BemParameters.encode(weights))));
        String config=BemInstalledResources.prepare(app,BemInstaller.index(app).toString(),name->new ByteArrayInputStream(bytes),message->{},false,true,false);
        check(config.contains(";parameters="+BemParameters.encode(weights)),"Real package selection not handed to native configuration");
        File copied=new File(app.root,"betterendfieldnext/installed-models/"+installed.getString("generation")+".bem");
        check(java.util.Arrays.equals(bytes,Files.readAllBytes(copied.toPath())),"Materialization altered real 1.3 manifest or deformation payload");
        System.out.println("PASS real BEM 1.3 manifest/deformation bytes preserved through installed index and private materialization ("+bytes.length+" bytes)");
    }
    private static File importStage(App app) throws IOException {
        File root=new File(app.root,"bem-installed");if(!root.isDirectory() && !root.mkdirs())throw new IOException("fixture root");
        File stage=new File(root,"stage-"+UUID.randomUUID());if(!stage.mkdir())throw new IOException("fixture stage");return stage;
    }
    private static BemImportArchive.Item importItem(File stage,String name) throws IOException {
        File directory=new File(stage,"package-"+UUID.randomUUID());if(!directory.mkdir())throw new IOException("fixture package");
        BemImportArchive.Item item=new BemImportArchive.Item(name,directory);
        Files.write(item.file.toPath(),new byte[]{'B','E','M',0,'P','K','G',0,1,2,3,4});return item;
    }
    private static void awaitInstaller() throws Exception {
        long deadline=System.nanoTime()+5_000_000_000L;
        while(BemInstaller.busy && System.nanoTime()<deadline)Thread.sleep(10);
        check(!BemInstaller.busy,"Import worker did not finish");
    }
    private static void zipSelectionAndPublication() throws Exception {
        App app=new App();JSONObject existing=entry("same",true),unrelated=entry("unrelated",true);
        app.seed(new JSONArray().put(existing).put(unrelated));BemInstaller.index(app);
        String previous=app.prefs.value;
        File stage=importStage(app);BemImportArchive.Bundle archive=new BemImportArchive.Bundle(true);
        for(String name:new String[]{"first.bem","fail.bem","other.bem","unchecked.bem","invalid.bem"})archive.packages.add(importItem(stage,name));
        int[] inspected={0};
        BemInstaller.PendingBundle bundle=BemInstaller.prepareImport(app,stage,archive,true,(file,skip)->{
            check(skip,"Skip-validation choice was not latched for the collection");
            String name=archive.packages.stream().filter(item->item.file.equals(file)).findFirst().orElseThrow().name;
            inspected[0]++;if(name.equals("invalid.bem"))throw new IOException("fixture invalid package");
            JSONObject report=entry(name.equals("first.bem") || name.equals("fail.bem")?"same":name,true);
            return report.put("package_id","test."+name).put("name",name).put("bytes",file.length());
        });
        check(inspected[0]==5 && bundle.packages.size()==4 && bundle.issues.size()==1,"Per-package native errors did not remain reviewable");
        check(previous.equals(app.prefs.value),"Preparation changed existing enabled packages");
        check(FrameworkSettings.publishedBem.isEmpty(),"Preparation published before selecting packages");
        synchronized(BemInstaller.class) {BemInstaller.busy=true;BemInstaller.pendingBundle=bundle;}
        check(!BemInstaller.importSelected(bundle,new boolean[1]) && BemInstaller.pendingBundle==bundle,"Invalid selection consumed the review");
        FrameworkSettings.failBemRemote=bundle.packages.get(1).report.getString("remote");
        check(BemInstaller.importSelected(bundle,new boolean[]{true,true,true,false}),"Selected collection was not accepted");
        check(!BemInstaller.importSelected(bundle,new boolean[]{true,true,true,false}),"Review was replayed");
        awaitInstaller();JSONArray installed=BemInstaller.index(app);
        JSONObject first=bundle.packages.get(0).report,failed=bundle.packages.get(1).report,other=bundle.packages.get(2).report,unchecked=bundle.packages.get(3).report;
        check(installed.length()==4,"Batch did not retain old entries and two successful imports: "+BemInstaller.status+"; count="+installed.length());
        check(!find(installed,existing.getString("generation")).getBoolean("enabled"),"Successful import did not apply character exclusivity");
        check(find(installed,unrelated.getString("generation")).getBoolean("enabled"),"Batch changed unrelated enabled package");
        check(find(installed,first.getString("generation")).getBoolean("enabled"),"Later publication failure disabled successful sibling");
        check(find(installed,other.getString("generation"))!=null && find(installed,failed.getString("generation"))==null
                && find(installed,unchecked.getString("generation"))==null,"Failed or unselected package became installed");
        check(FrameworkSettings.publishedBem.size()==2 && !stage.exists(),"Remote publication or staging cleanup mismatch");
        byte[] actual=Files.readAllBytes(new File(new File(app.root,"bem-installed/"+first.getString("generation")),"installed.bem").toPath());
        check(java.util.Arrays.equals(actual,FrameworkSettings.publishedBem.get(first.getString("remote"))),"Framework payload differs from staged BEM bytes");
        check(BemInstaller.status.contains("成功 2 个") && BemInstaller.status.contains("未导入 1 个"),"Batch result omitted partial success");

        File failedStage=importStage(app);BemImportArchive.Bundle raw=new BemImportArchive.Bundle(false);raw.packages.add(importItem(failedStage,"raw"));
        BemInstaller.PendingBundle failedCommit=BemInstaller.prepareImport(app,failedStage,raw,false,
                (file,skip)->entry("same",true).put("package_id","test.rollback").put("bytes",file.length()));
        String stable=app.prefs.value;app.prefs.failNext=true;
        rejects(()->BemInstaller.installPrepared(app,failedCommit.packages.get(0)),"Batch commit failure was accepted");
        JSONObject rejected=failedCommit.packages.get(0).report;
        check(stable.equals(app.prefs.value) && !FrameworkSettings.publishedBem.containsKey(rejected.getString("remote")),"Failed index commit changed selection or retained unreferenced remote payload");

        String oldGeneration=first.getString("generation");
        File old=new File(app.root,"bem-installed/"+oldGeneration+"/installed.bem");
        JSONObject original=find(installed,oldGeneration);
        for(int failure=0;failure<5;failure++) {
            File rewrite=importStage(app);
            if(failure!=0) Files.write(new File(rewrite,"installed.bem").toPath(),actual);
            if(failure==1) FrameworkSettings.failBemPublish=true;
            if(failure==2) app.prefs.failNext=true;
            if(failure==3) FrameworkSettings.failIndex=true;
            if(failure==4) FrameworkSettings.rebind=true;
            rejects(()->BemInstaller.publishReplacement(app,rewrite,original,oldGeneration),"Failed replacement became active");
            check(stable.equals(app.prefs.value) && stable.equals(FrameworkSettings.remoteIndex)
                    && stable.equals(Files.readString(new File(app.root,"bem-index.json").toPath()))
                    && java.util.Arrays.equals(actual,Files.readAllBytes(old.toPath()))
                    && java.util.Arrays.equals(actual,FrameworkSettings.publishedBem.get(first.getString("remote")))
                    && FrameworkSettings.publishedBem.size()==2,"Replacement failure lost the old package or leaked a new one");
            BemInstaller.deleteOwned(rewrite);
        }
        // Remote write succeeded but both its acknowledgement and rollback were lost.
        File uncertain=importStage(app);
        Files.write(new File(uncertain,"installed.bem").toPath(),actual);
        FrameworkSettings.loseIndexReply=true;
        rejects(()->BemInstaller.publishReplacement(app,uncertain,original,oldGeneration),"Lost reply reported success");
        JSONObject remote=new JSONArray(FrameworkSettings.remoteIndex).getJSONObject(2);
        File candidate=new File(app.root,"bem-installed/"+remote.getString("generation")+"/installed.bem");
        check(stable.equals(app.prefs.value) && !oldGeneration.equals(remote.getString("generation"))
                && old.isFile() && candidate.isFile() && FrameworkSettings.publishedBem.size()==3,
                "Ambiguous publication must keep both generations");
        check(BemInstaller.cleanUnused(app),"Cleanup did not start");awaitInstaller();
        check(old.isFile() && candidate.isFile() && FrameworkSettings.publishedBem.size()==3,
                "Cleanup guessed the remote selection while it was unreadable");
        FrameworkSettings.unknownIndex=false;
        check(BemInstaller.cleanUnused(app),"Cleanup did not start");awaitInstaller();
        check(old.isFile() && candidate.isFile() && FrameworkSettings.publishedBem.size()==3,
                "Cleanup discarded an active remote-only generation");
        FrameworkSettings.confirmBemIndex(app.prefs,stable,FrameworkSettings.connection);
        FrameworkSettings.rebindOnRead=true;
        check(BemInstaller.cleanUnused(app),"Cleanup did not start");awaitInstaller();
        check(old.isFile() && candidate.isFile() && FrameworkSettings.publishedBem.size()==3,
                "Cleanup used a selection from a stale framework connection");
        check(BemInstaller.cleanUnused(app),"Cleanup did not start");awaitInstaller();
        check(old.isFile() && !candidate.exists() && FrameworkSettings.publishedBem.size()==2,
                "Confirmed rollback did not release the abandoned generation");
        File rewrite=importStage(app);
        Files.write(new File(rewrite,"installed.bem").toPath(),actual);
        BemInstaller.publishReplacement(app,rewrite,original,oldGeneration);
        JSONArray after=BemInstaller.index(app);
        JSONObject replacement=after.getJSONObject(2);
        check(app.prefs.value.equals(FrameworkSettings.remoteIndex) && find(after,oldGeneration)==null
                && !old.exists() && oldGeneration.equals(replacement.getString("library_id"))
                && replacement.getBoolean("enabled") && !FrameworkSettings.publishedBem.containsKey(first.getString("remote"))
                && java.util.Arrays.equals(actual,FrameworkSettings.publishedBem.get(replacement.getString("remote"))),
                "Replacement did not switch generation, keep library order and retire the previous copy");
        stable=app.prefs.value;
        File cancelledStage=importStage(app);BemImportArchive.Bundle review=new BemImportArchive.Bundle(true);review.packages.add(importItem(cancelledStage,"cancel.bem"));
        BemInstaller.PendingBundle cancelled=BemInstaller.prepareImport(app,cancelledStage,review,false,
                (file,skip)->entry("cancel",true).put("bytes",file.length()));
        synchronized(BemInstaller.class) {BemInstaller.busy=true;BemInstaller.pendingBundle=cancelled;}
        BemInstaller.cancelBundle(cancelled);awaitInstaller();
        check(BemInstaller.pendingBundle==null && !cancelledStage.exists() && stable.equals(app.prefs.value),"Review cancellation changed index or retained staging");
        System.out.println("PASS ZIP review, selected imports, latched validation, partial publication failure, index rollback, payload preservation and cancellation");
    }
    public static void main(String[] args) {
        try {resourceTargets();coexistenceAndConversion();migrationAndImmediateSave();componentValidation();continuousParameters();runtimeDefenseAndRemoval();if(args.length>0)realShapePayload(args[0]);zipSelectionAndPublication();System.out.println("PASS "+checks+" BEM package state checks");System.exit(0);}
        catch(Throwable error){error.printStackTrace();System.exit(1);}
    }
}
