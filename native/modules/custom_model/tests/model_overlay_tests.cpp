#include "../bem_rewrite.h"
#include "../../../shared/third_party/miniz/miniz.h"
#include "../overlay/model_library.h"
#include "../overlay/panel_layout.h"
#include "../overlay/author_assets.h"
#include "../runtime_ini_win32.h"
#include "../model_overlay_hotkey.h"
#include "../model_overlay_protocol.h"
#include "../mod_registry.h"
#include <fstream>
#include <iostream>
#include <sstream>
#include <thread>
#include <atomic>

using namespace BetterEndfieldNext::CustomModel;
namespace Management=ModelManagement;
using Json=Management::Json;
namespace {
size_t checks=0;
void Check(bool value,const std::string& why) {++checks;if(!value) throw std::runtime_error(why);}
struct Temporary {
    std::filesystem::path root=std::filesystem::temp_directory_path()/(L"model-overlay-test-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64()));
    Temporary() {std::filesystem::create_directories(root/"packages");}
    ~Temporary() {std::error_code error;std::filesystem::remove_all(root,error);}
};
#pragma pack(push,1)
struct Header {char magic[8];uint16_t major,minor;uint32_t size;uint64_t file,manifest;uint32_t count,flags;};
#pragma pack(pop)
void WriteManifest(const std::filesystem::path& path,const Json& manifest,uint16_t minor=0,bool broken=false) {
    const auto json=manifest.dump();Header h{};std::memcpy(h.magic,"BEM\0PKG\0",8);
    h.major=manifest.at("schema").get<uint16_t>();h.minor=minor;h.size=40;h.manifest=json.size();
    h.count=broken?1:0;h.file=40+json.size()+(broken?48:0);
    std::ofstream file(path,std::ios::binary);file.write(reinterpret_cast<const char*>(&h),40);file<<json;
    if(broken) {const std::string garbage(48,'X');file<<garbage;}
    Check(bool(file),"Fixture write failed");
}
void Package(const std::filesystem::path& path,std::string id,std::string role,bool broken_directory=false,
    std::string resource={},std::string kind="character",std::string platform="windows-x64") {
    const auto eq=[](const char* group,const char* value){return Json{{"eq",Json::array({group,value})}};};
    Json m={{"schema",1},{"package_id",id},{"name",id},{"author","Tests"},{"version","1"},
        {"required_capabilities",Json::array({"composable-options","body-parameters"})},
        {"target",{{"platform","windows-x64"},{"character_id",role},{"profile_id","test"},{"revision","r1"},
            {"world_resource",role+"_world"},{"ui_resource",role+"_ui"},
            {"components",Json::array({{{"id",0},{"mesh_name","Body"},{"original_index_count",3},{"bone_names",Json::array()},{"materials",Json::array()}}})}}},
        {"option_groups",Json::array({{{"id","style"},{"name","Style"},{"default","on"},
            {"choices",Json::array({{{"id","on"},{"name","On"}},{{"id","off"},{"name","Off"}}})}},
            {{"id","accessory"},{"name","Accessory"},{"default","hide"},{"available_when",eq("style","on")},
            {"choices",Json::array({{{"id","hide"},{"name","Hide"}},{{"id","show"},{"name","Show"}}})}}})},
        {"selection_constraints",Json::array({{{"not",{{"all",Json::array({eq("style","on"),eq("accessory","show")})}}}}})},
        {"component_rules",Json::array({{{"target",0},{"candidates",Json::array({{{"operation","keep"}}})}}})},
        {"meshes",Json::array()},{"textures",Json::array()},
        {"parameters",Json::array({{{"id","width"},{"name","Width"},{"min",100},{"max",900},{"neutral",100},{"default",500},{"step",100},{"available_when",eq("style","on")}},
            {{"id","height"},{"name","Height"},{"min",0},{"max",1000},{"neutral",0},{"default",300},{"step",10}}})}};
    if(!resource.empty()) {
        auto& target=m["target"];target.erase("character_id");target.erase("world_resource");target.erase("ui_resource");
        target["kind"]=kind;target["id"]=role;target["snapshot"]="synthetic-overlay-test";
        target["resources"]=Json::array({{{"id","main"},{"name",resource},{"asset_path","assets/test/"+resource+".prefab"},
            {"platforms",Json::array({platform})},{"lod",0}}});
        auto& component=target["components"][0];component["resource"]="main";component["renderer_kind"]="static";component["renderer_path"]="Mesh";
        m["required_capabilities"].push_back("multi-resource-targets");m["required_capabilities"].push_back("static-meshes");
    }
    WriteManifest(path,m,resource.empty()?3:4,broken_directory);
}
void PrefabTests(const std::filesystem::path& root,const BemPackageInfo& fixture) {
    using Kind=Management::ActionKind;
    auto dir=root/"packages";std::filesystem::create_directories(dir);
    auto main=Json::parse(fixture.manifest_json);
    main["schema"]=2;main["package_id"]="base";
    main["prefab_plan"]={{"version",1},{"scope","global"},{"entries",Json::array({{{"id","root"},{"target","world"}}})}};
    WriteManifest(dir/"base.bem",main);
    for(const std::string id:{"event","first","second","fx"}) {
        Json change={{"id","edit"},{"target","world"}};
        if(id=="event") change["events"]={{"rules",Json::array()}};
        else change["nodes"]=Json::array({{{"id","added"},{"name",id}}});
        Json target={{"character_id",fixture.character_id},{"world_resource",fixture.world_resource},{"ui_resource",fixture.ui_resource}};
        if(id=="fx") {
            change["target"]="spark"; // no declaration: shared nodes still affect all emitters
            target={{"kind","effect"},{"id","fx_spark"},{"resources",Json::array({
                {{"id","spark"},{"name","fx_spark"},{"asset_path","assets/fx_spark.prefab"},{"lod",0},{"platforms",Json::array({"windows-x64"})}}})}};
        }
        WriteManifest(dir/(id+".bem"),{{"schema",2},{"package_id",id},{"name",id},{"author","Tests"},
            {"version","1"},{"target",target},{"prefab_plan",{{"version",1},{"entries",Json::array({change})}}}});
    }
    Management::Library library;library.root=root;
    Settings::Ini ini("[CustomModel]\nauto_stack=true\nstack_order=event,second,first,base\n");
    library.Refresh(ini);
    auto find=[&](const std::string& id)->const Management::Package& {
        const auto* p=library.Find("Mod."+id);Check(p && p->error.empty(),"Unreadable BEM 2.0 picker row "+id+(p?p->error:""));return *p;
    };
    Check(find("base").NeedsApproval() && find("fx").NeedsApproval(),"Global scope missing");
    auto author=Management::AuthorInfo(*find("fx").metadata);
    Check(author.size()==9 && author["targetKind"]=="effect" && author["targetId"]=="fx_spark" &&
          author["formatVersion"]=="2.0" && author["version"]=="1" && author["platform"]=="windows-x64" &&
          author["hostCapabilities"]["liveDrivers"]==true && author["requiredCapabilities"]==Json::array(),
          "Author page received an incorrect standalone 2.0 target or host capability");
    Check(Management::AuthorInfo(*find("base").metadata)["requiredCapabilities"]==main.at("required_capabilities"),
          "Author page lost the package's required capabilities");
    Check(!library.compatibility_mode,"Compatibility mode must opt in to the old runtime");
    Check(!Management::NeedsLocalPreparation(find("event").metadata->info) &&
          Management::NeedsLocalPreparation(find("first").metadata->info),
          "Events and structural edits need different preparation");
    const auto revision=std::to_string(find("base").metadata->revision);
    auto rejected=[&](Kind kind,const std::string& patch={}) {
        auto before=ini.Text();bool blocked=false;
        try {library.Apply(ini,{kind,"Mod.base",{},patch});}
        catch(const std::runtime_error& e){blocked=std::string(e.what()).find("global changes")!=std::string::npos;}
        Check(blocked && ini.Text()==before,"Unconfirmed global edit reached runtime.ini");
    };
    rejected(Kind::Enable);rejected(Kind::Patch,R"({"options":{"style":"off"}})");rejected(Kind::Defaults);
    Check(!library.Approve("Mod.base","stale") && library.Approve("Mod.base",revision),"Global review did not track the displayed file");
    library.Apply(ini,{Kind::Enable,"Mod.base",{},{}});
    library.Apply(ini,{Kind::Patch,"Mod.base",{},R"({"options":{"style":"off"}})"});
    // Migrate simultaneous selections from earlier 2.0 profiles. The model
    // keeps its root even when another package sorted ahead of it.
    for(const auto* name:{"first","event","second"}) {
        ini.Set(std::string("Mod.")+name,"enabled","true");
        ini.Set(std::string("Mod.")+name,"package",Management::PathUtf8(dir/(std::string(name)+".bem")));
    }
    ModRegistry runtime;
    std::string error;
    Check(ParseModRegistry(ini.Text(),root,runtime,error) && runtime.enabled.size()==1 &&
          runtime.enabled.front().package_id=="base" && runtime.rejected_sections.size()==3,
          "Runtime did not keep the primary model on an old profile with overlapping packages");
    library.Apply(ini,{Kind::CompatibilityMode,{},{}, "true"});
    library.Refresh(ini);
    Check(library.compatibility_mode && ini.Flag("CustomModel","compatibility_mode"),"Compatibility mode did not persist");
    Check(find("base").enabled && !find("first").enabled && !find("event").enabled && !find("second").enabled &&
          ini.Get("Mod.base","options")=="style:off&accessory:hide","Old profile lost the model or its web preset");
    library.Apply(ini,{Kind::Disable,"Mod.base",{},{}});
    library.Refresh(ini);
    Check(find("base").NeedsApproval() && !find("second").enabled && !find("event").enabled && !find("first").enabled,
          "Disabling the model activated a hidden selection");
    ini.Set("CustomModel","compatibility_mode","0"); // Desktop edit while the overlay is open.
    for(const auto* name:{"first","event","second"}) {
        library.Apply(ini,{Kind::Enable,std::string("Mod.")+name,{},{}});library.Refresh(ini);
        for(const auto* peer:{"first","event","second"})
            Check(find(peer).enabled==(std::string_view(peer)==name),"Two packages own the same Windows root");
    }
    Check(!library.compatibility_mode && !ini.Flag("CustomModel","compatibility_mode"),
          "Overlay ignored an external compatibility setting");
    Check(library.Approve("Mod.fx",std::to_string(find("fx").metadata->revision)),"Entry-scoped review missing");
    library.Apply(ini,{Kind::Enable,"Mod.fx",{},{}});
    Check(ini.Flag("Mod.fx","enabled") && ini.Flag("Mod.second","enabled"),"Independent 2.0 effect resource rejected");
    Check(ParseModRegistry(ini.Text(),root,runtime,error) && runtime.enabled.size()==2 &&
          runtime.Match(fixture.world_resource) && runtime.Match(fixture.world_resource)->package_id=="second" &&
          runtime.Match("fx_spark") && runtime.Match("fx_spark")->package_id=="fx",
          "An independent effect or the standalone scene edit lost its runtime route");
    const auto time=std::filesystem::last_write_time(dir/"fx.bem");
    std::filesystem::last_write_time(dir/"fx.bem",time+std::chrono::seconds(3));library.Refresh(ini);
    Check(find("fx").NeedsApproval(),"Stale author page consent survived package replacement");
}
void ResourceTargetTests(const std::filesystem::path& parent) {
    const auto root=parent/"resource-targets";std::filesystem::create_directories(root/"packages");
    Package(root/"packages/normal.bem","pkg.normal","chr_one");
    Package(root/"packages/ultimate.bem","pkg.ultimate","chr_one",false,"ultimate");
    Package(root/"packages/weapon.bem","pkg.weapon","chr_one",false,"sword","weapon");
    Package(root/"packages/android.bem","pkg.android","chr_one",false,"ultimate","character","android-arm64");
    Package(root/"packages/overlap.bem","pkg.overlap","chr_other",false,"ultimate");
    Package(root/"packages/replacement.bem","pkg.ultimate","chr_one",false,"replacement");
    Management::Library library;library.root=root;Settings::Ini ini;
    for(const auto* name:{"normal","ultimate","weapon","android","overlap","replacement"}) {
        const auto section=std::string("Mod.pkg.")+name;
        ini.Set(section,"package",Management::PathUtf8(root/"packages"/(std::string(name)+".bem")));
        ini.Set(section,"enabled","false");
    }
    for(const auto* name:{"normal","ultimate","weapon"})
        library.Apply(ini,{Management::ActionKind::Enable,std::string("Mod.pkg.")+name,{},{}});
    for(const auto* name:{"normal","ultimate","weapon"})
        Check(ini.Flag(std::string("Mod.pkg.")+name,"enabled"),"Non-overlapping resources were disabled by empty legacy roots or shared owner");
    bool unavailable=false;
    try {library.Apply(ini,{Management::ActionKind::Enable,"Mod.pkg.android",{},{}});} catch(const std::exception& error) {
        unavailable=std::string(error.what()).find("Windows resource targets")!=std::string::npos;
    }
    Check(unavailable&&!ini.Flag("Mod.pkg.android","enabled"),"Android-only package silently enabled on Windows");
    library.Apply(ini,{Management::ActionKind::Enable,"Mod.pkg.overlap",{},{}});
    Check(!ini.Flag("Mod.pkg.ultimate","enabled")&&ini.Flag("Mod.pkg.overlap","enabled"),"Cross-owner resource overlap not disabled");
    for(const auto* name:{"normal","weapon"})
        Check(ini.Flag(std::string("Mod.pkg.")+name,"enabled"),"Resource selection disabled another platform or distinct resource");
    library.Apply(ini,{Management::ActionKind::Enable,"Mod.pkg.ultimate",{},{}});
    library.Apply(ini,{Management::ActionKind::Enable,"Mod.pkg.replacement",{},{}});
    Check(!ini.Flag("Mod.pkg.ultimate","enabled")&&ini.Flag("Mod.pkg.replacement","enabled"),"Duplicate package generations were enabled together");
    library.Refresh(ini);
    const auto legacy=library.Find("Mod.pkg.normal")->metadata->info;
    auto otherLegacy=legacy;otherLegacy.package_id="pkg.legacy.other";otherLegacy.resource_keys={"windows-x64:other_world","windows-x64:other_ui"};
    Check(Management::Conflicts(legacy,otherLegacy),"Two old packages must retain same-character exclusivity");
    const auto& weapon=library.Find("Mod.pkg.weapon")->metadata->info;
    Check(Management::TargetKey(legacy)!=Management::TargetKey(weapon),"Weapon and character owner filters collided");
    std::istringstream combat(R"({"weapons":{"wpn_pistol_0013":{"name":"明日之星"},
        "wpn_sword_0022":"狼之绯","other":{"name":"测试","nameEn":"Test"},"unknown":{"name":" "}}})");
    Management::WeaponNames names(combat);
    Check(names.Label("wpn_pistol_0013",false)=="武器 · 明日之星" && names.Label("wpn_sword_0022",false)=="武器 · 狼之绯",
          "Weapon filter lost combat dictionary labels");
    Check(names.Label("other",true)=="Weapon · Test" && names.Label("wpn_pistol_0013",true)=="Weapon · 明日之星",
          "Weapon name language fallback changed");
    std::istringstream broken("{");
    Check(names.Label("unknown",false)=="武器 · unknown" && Management::WeaponNames(broken).Label("wpn_new",false)=="武器 · wpn_new",
          "Missing weapon labels must fall back to target IDs");
    auto sharedAndroid=weapon;sharedAndroid.package_id="pkg.shared.android";sharedAndroid.resource_keys={"windows-x64:other_sword","android-arm64:sword"};
    auto dualPlatform=weapon;dualPlatform.resource_keys.push_back("android-arm64:sword");
    Check(!Management::Conflicts(dualPlatform,sharedAndroid),"Windows overlay conflict included another platform");
}
}
int main() {try {
    ModelOverlay::PanelStartup startup;
    Check(startup.Begin()&&!startup.Begin()&&!startup.Ready(),"Repeated ticks restarted or exposed a loading panel");
    startup.Rendered();
    Check(!startup.Ready(),"An early page message exposed an empty panel");
    startup.Sent();
    Check(!startup.Ready(),"The first catalogue was sent but not rendered yet");
    startup.Rendered();
    startup.Sent();
    Check(startup.Ready(),"The rendered panel disappeared during a refresh");
    ModelOverlay::PanelStartup failed;
    failed.Begin();
    failed.Sent();
    failed.Close();
    failed.Rendered();
    Check(failed.Closed()&&!failed.Ready()&&!failed.Begin(),"A late render revived a failed panel");

    Check(ModelOverlay::FitZoom(1280,720,0)==80,"720p should start compact");
    Check(ModelOverlay::FitZoom(1920,1080,0)==100,"1080p should use nominal scale");
    Check(ModelOverlay::FitZoom(1280,720,60)==60,"Manual scale ignored");
    Check(ModelOverlay::FitZoom(640,480,150)*ModelOverlay::PanelHeight/100<=480,"Panel overflow");
    Check(ModelOverlay::AssetsFor("models/Test v1.2 [abcd1234].bem")=="models/assets/Test v1.2 [abcd1234]",
          "Asset lookup must use the actual filename including version and id suffix");
    Temporary temp;const auto one=temp.root/"packages"/"one.bem",two=temp.root/"packages"/"two.bem",other=temp.root/"packages"/"other.bem";
    Package(one,"pkg.one","chr_one");Package(two,"pkg.two","chr_one");Package(other,"pkg.other","chr_other");
    const auto corrupt=temp.root/"directory.bem";Package(corrupt,"pkg.directory","chr_dir",true);
    BemPackageInfo info;std::string error;
    Check(ReadBemManagementInfo(corrupt,info,error),error);
    Check(!ReadBemPackageInfo(corrupt,info,error),"Management accidentally depended on payload directory validation");
    Check(ReadBemManagementInfo(one,info,error),error);
    {
        auto manifest=Json::parse(info.manifest_json);
        manifest["format_version"]="1.3";
        auto makeZip=[&](const std::filesystem::path& path){
            mz_zip_archive archive{};
            Check(mz_zip_writer_init_heap(&archive,0,0),"ZIP fixture");
            auto add=[&](const char* name,const std::string& body){
                Check(mz_zip_writer_add_mem(&archive,name,body.data(),body.size(),0),"ZIP fixture entry");
            };
            add("manifest.json",manifest.dump());
            add("preview.png","\x89PNG\r\n\x1a\n");
            add("ui/index.html","<div>panel</div>");
            void* bytes=nullptr;size_t length=0;
            Check(mz_zip_writer_finalize_heap_archive(&archive,&bytes,&length),"ZIP fixture finalize");
            std::ofstream(path,std::ios::binary).write(static_cast<const char*>(bytes),length);
            mz_free(bytes);mz_zip_writer_end(&archive);
        };
        auto zipped=temp.root/"panel.zip",binary=temp.root/"panel.bem";
        makeZip(zipped);
        std::string report;
        auto rewrite=[&](const auto& from,const auto& to){
            Check(RewriteBemTextures(from,to,[](const BemJson&,BemJson&,std::vector<uint8_t>&){},[] {},report,error),error);
            BemPackageInfo output;
            Check(ReadBemPackageInfo(to,output,error),error);
            const auto m=Json::parse(output.manifest_json);
            Check(output.minor==3&&m.contains("ui")&&m.contains("preview")&&m["ui"]!=m["preview"],"Lost package assets");
        };
        rewrite(zipped,binary);
        rewrite(binary,temp.root/"panel-rewritten.bem");
        manifest["option_groups"][0]["choices"][0]["preview"]=0;
        makeZip(zipped);
        BemPackageInfo rejected;
        Check(!ReadBemPackageInfo(zipped,rejected,error),"Accepted a per-choice preview");
    }
    BemSelection selection;
    Check(ResolveBemSelection(info,"style:off","width:700",selection,error),error);
    Check(selection.options=="style:off&accessory:hide","Missing option defaults not retained");
    Check(selection.parameters=="width:100&height:300"&&selection.parameters_saved=="width:700&height:300","Dormant/author-default parameter values lost");
    Check(selection.available_groups==std::vector<std::string>{"style"}&&selection.available_parameters==std::vector<std::string>{"height"},"available_when not evaluated");
    Check(!ResolveBemSelection(info,"style:on&accessory:show",{},selection,error),"Unreachable combination accepted");
    Check(!ResolveBemSelection(info,"style:on","width:750",selection,error),"Slider step ignored");
    Check(!ResolveBemSelection(info,"style:on","width:1000",selection,error),"Slider bounds ignored");
    Check(!ResolveBemSelection(info,"style:on&unknown:value",{},selection,error),"Unknown selection silently accepted");
    Check(ParseModelOverlayHotkey("PLUS")==VK_OEM_PLUS,"Default hotkey is not bare main keyboard =");
    for(const auto* alias:{"=","+","OemPlus","OEM_PLUS"}) Check(ParseModelOverlayHotkey(alias)==VK_OEM_PLUS,"OEM alias failed");
    Check(ParseModelOverlayHotkey("Shift+OemPlus")== (VK_OEM_PLUS|BetterEndfieldNext::Input::kShift),"Shift alias failed");
    Check(ParseModelOverlayHotkey("CTRL++")== (VK_OEM_PLUS|BetterEndfieldNext::Input::kCtrl),"Literal plus chord failed");
    Check(ParseModelOverlayHotkey("ADD")==VK_ADD&&VK_ADD!=ParseModelOverlayHotkey("PLUS"),"Numpad ADD confused with PLUS");
    bool bad_hotkey=false;try {ParseModelOverlayHotkey("nonsense");} catch(...) {bad_hotkey=true;}Check(bad_hotkey,"Invalid hotkey silently ignored");
    const auto runtime=temp.root/"runtime.ini";
    const std::string initial="; keep this comment\n[CustomModel]\nhot_switch=true\nfast_loading=true\nskip_validation=false\nunknown=retain-me\n[Foreign]\nopaque=x=y\n[Mod.pkg.one]\npackage=packages/one.bem\nenabled=true\noptions=style:on\nparameters_saved=width:700\nunknown_mod=keep\n[Mod.pkg.two]\npackage=packages/two.bem\nenabled=false\n[Mod.pkg.other]\npackage=packages/other.bem\nenabled=true\n";
    {Settings::MutexLock lock;Settings::ReplaceLocked(runtime,initial);}
    Management::Library library;library.root=temp.root;
    library.Refresh(Settings::Ini(initial));const auto reads=library.metadata_reads;
    library.Refresh(Settings::Ini(initial));Check(library.metadata_reads==reads,"Unchanged metadata reread");
    {
        Management::Library picker;
        picker.root=temp.root/"retirement";
        std::filesystem::create_directories(picker.root/"packages");
        Package(picker.root/"packages/held.bem","pkg.held","chr_one");
        picker.Refresh(Settings::Ini{});
        Settings::Ini removed;
        const auto metadata=picker.Find("Mod.pkg.held")->metadata;
        removed.Set("RetiredPackages",Management::RetirementKey(*metadata),Management::PathUtf8(metadata->path));
        picker.Refresh(removed);
        Check(!picker.Find("Mod.pkg.held"),"Retired generation leaked back into the overlay");
        const auto write=std::filesystem::last_write_time(metadata->path);
        std::filesystem::last_write_time(metadata->path,write+std::chrono::seconds(3));
        picker.Refresh(removed);
        Check(picker.Find("Mod.pkg.held")!=nullptr,"Retirement hid a replacement at the same path");
    }
    auto apply=[&](Management::Action action) {return Settings::Update(runtime,[&](Settings::Ini& ini){library.Apply(ini,action);},error);};
    Check(apply({Management::ActionKind::Enable,"Mod.pkg.two",{}, {}}),error);
    Settings::Ini saved(Settings::ReadLocked(runtime));
    Check(saved.Flag("Mod.pkg.two","enabled")&&!saved.Flag("Mod.pkg.one","enabled")&&saved.Flag("Mod.pkg.other","enabled"),"Enable did not enforce per-character exclusivity");
    Check(saved.Get("CustomModel","unknown")=="retain-me"&&saved.Flag("CustomModel","hot_switch")&&saved.Flag("CustomModel","fast_loading")&&saved.Get("Foreign","opaque")=="x=y"&&saved.Get("Mod.pkg.one","unknown_mod")=="keep","Unknown or experimental fields lost");
    Check(Settings::ReadLocked(runtime).find("; keep this comment")!=std::string::npos,"INI comments lost");
    Check(saved.Get("Mod.pkg.two","options")=="style:on&accessory:hide"&&saved.Get("Mod.pkg.two","parameters_saved")=="width:500&height:300","Enable failed to materialize complete defaults");
    Check(apply({Management::ActionKind::Option,"Mod.pkg.one","style","off"}),error);
    saved=Settings::Ini(Settings::ReadLocked(runtime));Check(saved.Get("Mod.pkg.one","parameters")=="width:100&height:300"&&saved.Get("Mod.pkg.one","parameters_saved")=="width:700&height:300","Options discarded remembered slider");
    Check(apply({Management::ActionKind::Option,"Mod.pkg.one","style","on"}),error);
    saved=Settings::Ini(Settings::ReadLocked(runtime));Check(saved.Get("Mod.pkg.one","parameters")=="width:700&height:300","Reenabled slider did not restore remembered value");
    const auto assets=ModelOverlay::AssetsFor(temp.root/"packages/one.bem");
    std::filesystem::create_directories(assets/"ui/icons");
    std::ofstream(assets/"ui/index.html")<<"<!doctype html>";
    std::ofstream(assets/"ui/icons/a.png")<<"png";
    std::ofstream(assets/"preview.png")<<"png";
    std::ofstream(assets/"ui/config.ini")<<"hidden";
    auto resource=[&](const wchar_t* path){return ModelOverlay::AuthorFile(temp.root/"packages/one.bem",path);};
    Check(resource(L"index.html")==assets/"ui/index.html"&&!resource(L"icons/a.png").empty(),"Missing allowed assets");
    Check(resource(L"../preview.png").empty()&&resource(L"/icons/a.png").empty()&&resource(L"config.ini").empty(),
          "Non-UI resource was exposed");
    auto preset=[&](const char* json){return apply({Management::ActionKind::Patch,"Mod.pkg.one",{},json});};
    Check(preset(R"({"options":{"style":"off"}})"),error);
    const auto hidden=Settings::ReadLocked(runtime);
    Check(!preset(R"({"parameters":{"width":500}})")&&!preset(R"({"options":{"accessory":"show"}})"),
          "Web preset edited dormant controls");
    Check(!preset(R"({"parameters":{"height":222}})")&&!preset(R"({"options":{"style":"on&accessory:hide"}})")&&
          !preset(R"({"enabled":true})")&&!preset(R"({"options":{"style":"on","accessory":"show"}})"),
          "Invalid web preset committed");
    Check(Settings::ReadLocked(runtime)==hidden,"Failed preset partially committed");
    Check(preset(R"({"options":{"style":"on","accessory":"hide"},"parameters":{"width":700}})"),error);
    Check(Settings::Ini(Settings::ReadLocked(runtime)).Get("Mod.pkg.one","parameters")=="width:700&height:300",
          "Revealing a control and setting it in one preset failed");
    const auto baseline=Settings::ReadLocked(runtime);
    Check(!apply({Management::ActionKind::Parameter,"Mod.pkg.one","width","750"}),"Invalid step committed");
    Check(Settings::ReadLocked(runtime)==baseline,"Failed selection damaged previous file");
    Check(!apply({Management::ActionKind::Option,"Mod.pkg.one","accessory","show"}),"Constraint violation committed");
    Check(Settings::ReadLocked(runtime)==baseline,"Failed constraint damaged previous file");
    bool race=false;int attempts=0;
    Check(Settings::Update(runtime,[&](Settings::Ini& ini) {
        ++attempts;
        if(!race) {race=true;std::string ui_error;Check(Settings::Update(runtime,[](Settings::Ini& ui){ui.Set("Foreign","concurrent_ui","preserved");ui.Set("Mod.pkg.one","parameters_saved","width:700&height:400");},ui_error),ui_error);}
        library.Apply(ini,{Management::ActionKind::Parameter,"Mod.pkg.one","width","800"});
    },error),error);
    saved=Settings::Ini(Settings::ReadLocked(runtime));
    Check(attempts==2&&saved.Get("Foreign","concurrent_ui")=="preserved"&&saved.Get("Mod.pkg.one","parameters_saved")=="width:800&height:400","Concurrent UI save was clobbered or control delta did not rebase");
    Check(library.metadata_reads==reads,"Slider save read package metadata again");
    std::atomic_bool parallel_ok=true;
    std::thread a([&]{for(int i=0;i<10;++i) {std::string e;if(!Settings::Update(runtime,[&](Settings::Ini& ini){ini.Set("Foreign","writer_a",std::to_string(i));},e)) parallel_ok=false;}});
    std::thread b([&]{for(int i=0;i<10;++i) {std::string e;if(!Settings::Update(runtime,[&](Settings::Ini& ini){ini.Set("Foreign","writer_b",std::to_string(i));},e)) parallel_ok=false;}});
    a.join();b.join();saved=Settings::Ini(Settings::ReadLocked(runtime));
    Check(parallel_ok&&saved.Get("Foreign","writer_a")=="9"&&saved.Get("Foreign","writer_b")=="9","Concurrent atomic saves lost edits");
    Check(Settings::Update(runtime,[](Settings::Ini& ini){ini.Set("Mod.missing","enabled","true");ini.Set("Mod.missing","opaque","keep");},error),error);
    Check(apply({Management::ActionKind::DisableAll,{},{},{}}),error);saved=Settings::Ini(Settings::ReadLocked(runtime));
    for(const auto& [section,_]:saved.All()) if(section.starts_with("Mod.")) Check(!saved.Flag(section,"enabled"),"Close all missed an unknown package");
    Check(saved.Get("Mod.missing","opaque")=="keep","Close all lost unknown package fields");
    Check(Settings::Update(runtime,[](Settings::Ini& ini){ini.Set("Mod.missing","enabled","broken");},error),error);
    Check(apply({Management::ActionKind::DisableAll,{},{},{}}),error);
    Check(!Settings::Ini(Settings::ReadLocked(runtime)).Flag("Mod.missing","enabled"),"Close all tried to validate unreadable/malformed package states first");
    bool duplicate=false;try {Settings::Ini invalid("[CustomModel]\nx=1\nx=2\n");}catch(...) {duplicate=true;}Check(duplicate,"Duplicate INI keys silently accepted");
    ResourceTargetTests(temp.root);
    PrefabTests(temp.root/"prefab",info);
    std::cout<<"PASS model overlay: "<<checks<<" checks (panel startup, selection, availability, constraints, step, resource/platform and legacy conflicts, defaults, unknown fields, conflict rebase, atomic writers, metadata cache, OEM hotkeys, retirement, 2.0 resource ownership and global review)\n";
    return 0;
} catch(const std::exception& e) {std::cerr<<e.what()<<'\n';return 1;}}
