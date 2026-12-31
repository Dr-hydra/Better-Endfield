#pragma once
#include "../bem.h"
#include "../runtime_ini.h"
#include "../../../shared/third_party/nlohmann/json.hpp"
#include <filesystem>
#include <istream>
#include <map>
#include <memory>
#include <set>
#if defined(_WIN32)
#include <Windows.h>
#endif

namespace BetterEndfieldNext::CustomModel::ModelManagement {
using Json=nlohmann::json;
inline std::filesystem::path Utf8Path(std::string_view value) {
    return std::filesystem::path(std::u8string_view(reinterpret_cast<const char8_t*>(value.data()),value.size()));
}
inline std::string PathUtf8(const std::filesystem::path& path) {
    const auto value=path.u8string();return {reinterpret_cast<const char*>(value.data()),value.size()};
}
struct Metadata {
    std::filesystem::path path;
    std::filesystem::file_time_type mtime{};
    uintmax_t size=0;bool unchecked=false;
    size_t revision=0;
    mutable bool global_approved=false;
    BemPackageInfo info;
    Json manifest,groups,parameters;
    std::string error;
};
// Only these fields cross the sandbox boundary. No package identity, paths,
// original manifest or references to the donor characters are included.
inline Json AuthorInfo(const Metadata& metadata) {
    const auto& info=metadata.info;
    Json required=Json::array();
    const auto it=metadata.manifest.find("required_capabilities");
    if(it!=metadata.manifest.end() && it->is_array())
        for(const auto& cap:*it) if(cap.is_string()) required.push_back(cap);
    return {{"name",info.name},{"author",info.author},{"version",info.version},{"targetId",info.target_id},
        {"targetKind",info.target_kind},{"formatVersion",std::to_string(info.major)+"."+std::to_string(info.minor)},
        {"platform","windows-x64"},{"requiredCapabilities",std::move(required)},
        {"hostCapabilities",{{"options",true},{"parameters",true},{"liveDrivers",true}}}};
}
#if defined(_WIN32)
// Match BemPackageService.RetirementKey. Keep delayed readers' generations
// off the picker without suppressing a different file copied to the same path.
inline std::string RetirementKey(const Metadata& metadata) {
    WIN32_FILE_ATTRIBUTE_DATA file{};
    if(!GetFileAttributesExW(metadata.path.c_str(),GetFileExInfoStandard,&file)) return {};
    const auto ticks=[](FILETIME value) {return (uint64_t(value.dwHighDateTime)<<32)|value.dwLowDateTime;};
    return metadata.info.package_id+"|"+std::to_string(metadata.size)+"|"+
        std::to_string(ticks(file.ftCreationTime))+"|"+std::to_string(ticks(file.ftLastWriteTime));
}
#endif
struct Package {
    std::string section;
    std::shared_ptr<const Metadata> metadata;
    bool enabled=false;
    BemSelection selection;
    std::string error;
    std::string options_source,parameters_source;
    mutable std::map<std::pair<std::string,std::string>,bool> choice_available;
    bool NeedsApproval() const {return metadata->info.HasGlobalScope() && !metadata->global_approved;}
};
inline bool CanChoose(const Package& package,const std::string& group,const std::string& choice) {
    const auto key=std::make_pair(group,choice);const auto found=package.choice_available.find(key);
    if(found!=package.choice_available.end()) return found->second;
    BemSelection next;std::string error;
    const bool available=std::find(package.selection.available_groups.begin(),package.selection.available_groups.end(),group)!=package.selection.available_groups.end();
    const bool valid=available&&ResolveBemSelection(package.metadata->info,
        Settings::PatchPairs(package.selection.options,group,choice),package.selection.parameters_saved,next,error);
    package.choice_available.emplace(key,valid);return valid;
}
enum class ActionKind {Enable,Disable,DisableAll,Option,Appearance,Parameter,Defaults,Patch,CompatibilityMode};
struct Action {ActionKind kind;std::string section,id,value;};
inline std::string TargetKey(const BemPackageInfo& info) {return info.target_kind+":"+info.target_id;}

// The core combat dictionary can store either a plain name or an item record.
// Keep only weapon labels in memory; package titles describe the replacement,
// not the equipped weapon shared by every package in a filter.
class WeaponNames {
    std::map<std::string,std::string> names,english;
public:
    explicit WeaponNames(std::istream& input) {
        if(!input)return;
        const auto dictionary=Json::parse(input,nullptr,false);
        const auto weapons=dictionary.find("weapons");
        if(weapons==dictionary.end()||!weapons->is_object())return;
        for(const auto& [id,entry]:weapons->items()) {
            const auto add=[&](auto& table,const Json& value) {
                if(!value.is_string())return;
                const auto& text=value.get_ref<const std::string&>();
                if(text.find_first_not_of(" \t\r\n")!=text.npos)table.emplace(id,text);
            };
            if(entry.is_string())add(names,entry);
            if(const auto name=entry.find("name");name!=entry.end())add(names,*name);
            if(const auto name=entry.find("nameEn");name!=entry.end())add(english,*name);
        }
    }
    std::string Label(const std::string& id,bool en) const {
        if(en)if(const auto it=english.find(id);it!=english.end())return "Weapon · "+it->second;
        const auto it=names.find(id);
        return std::string(en?"Weapon · ":"武器 · ")+(it==names.end()?id:it->second);
    }
};
inline bool SupportsWindows(const BemPackageInfo& info) {
    return info.resources.empty() || std::any_of(info.resource_keys.begin(),info.resource_keys.end(),[](const auto& key){return key.starts_with("windows-x64:");});
}
inline bool NeedsLocalPreparation(const BemPackageInfo& info) {
    return info.major==2 && !info.events_only && !info.HasPrefabBundle();
}
inline bool Conflicts(const BemPackageInfo& first,const BemPackageInfo& second) {
    if(!first.package_id.empty() && first.package_id==second.package_id) return true;
    // Before 1.4 the character ID alone was exclusive. Newer assets can target distinct roots.
    if(first.major==1 && second.major==1 && first.minor<4 && second.minor<4 &&
        !first.character_id.empty() && first.character_id==second.character_id) return true;
    for(const auto& key:first.resource_keys)
        if(key.starts_with("windows-x64:") && std::find(second.resource_keys.begin(),second.resource_keys.end(),key)!=second.resource_keys.end()) return true;
    return false;
}
// Validate a web preset against the latest snapshot, not an intermediate
// selection. A single preset may reveal a group and supply its value.
inline void ApplyPatch(const Package& package,const Json& patch,std::string& options,
                       std::string& remembered,BemSelection& next) {
    const auto& meta=*package.metadata;
    if(!patch.is_object())throw std::runtime_error("Expected a preset object");
    for(const auto& [field,values]:patch.items())
        if((field!="options"&&field!="parameters")||!values.is_object())
            throw std::runtime_error("Unsupported preset field");
    const auto choices=patch.value("options",Json::object());
    const auto ticks=patch.value("parameters",Json::object());
    if(choices.empty()&&ticks.empty())throw std::runtime_error("Empty preset");
    for(const auto& [key,value]:choices.items()){
        if(!value.is_string())throw std::runtime_error("Expected a choice ID");
        const Json* allowed=nullptr;
        if(!meta.info.UsesOptions()&&key=="appearance")allowed=&meta.manifest.at("appearances");
        else for(const auto& group:meta.groups)
            if(group.at("id")==key)allowed=&group.at("choices");
        if(!allowed||std::none_of(allowed->begin(),allowed->end(),[&](const auto& c){return c.at("id")==value;}))
            throw std::runtime_error("Unknown choice");
        const auto choice=value.get<std::string>();
        options=meta.info.UsesOptions()?Settings::PatchPairs(options,key,choice):choice;
    }
    for(const auto& [key,value]:ticks.items()){
        if(!value.is_number_unsigned()||value.get<uint64_t>()>UINT32_MAX||
           std::none_of(meta.parameters.begin(),meta.parameters.end(),[&](const auto& s){return s.at("id")==key;}))
            throw std::runtime_error("Invalid parameter");
        remembered=Settings::PatchPairs(remembered,key,value.dump());
    }
    std::string why;
    if(!ResolveBemSelection(meta.info,options,remembered,next,why))throw std::runtime_error(why);
    auto check=[](const Json& edits,const std::vector<std::string>& available){
        for(const auto& [id,_]:edits.items())
            if(std::find(available.begin(),available.end(),id)==available.end())
                throw std::runtime_error("Control unavailable in selected combination");
    };
    if(meta.info.UsesOptions())check(choices,next.available_groups);
    check(ticks,next.available_parameters);
}

class Library {
public:
    std::filesystem::path root,installed_directory;
    std::vector<Package> packages;
    size_t metadata_reads=0;
    bool compatibility_mode=false;
    void Refresh(const Settings::Ini& ini) {
        previous_=std::move(packages);packages.clear();const bool unchecked=ini.Flag("CustomModel","skip_validation");
        std::set<std::filesystem::path> used;
        std::set<std::string> sections;
        for(const auto& [section,values]:ini.All()) {
            if(!section.starts_with("Mod.")) continue;
            const auto file=ini.Get(section,"package");
            if(file.empty()) continue;
            auto path=Utf8Path(file);if(path.is_relative()) path=root/path;path=std::filesystem::absolute(path).lexically_normal();
            used.insert(path);sections.insert(section);Add(ini,section,Get(path,unchecked));
        }
        // Installed library beside the launcher, then legacy profile packages.
        for(const auto& dir:{installed_directory,root/"packages"}) {
            std::error_code error;if(dir.empty()||!std::filesystem::is_directory(dir,error)) continue;
            for(std::filesystem::directory_iterator it(dir,error),end;!error&&it!=end;it.increment(error)) {
                if(it->path().extension()!=L".bem") continue;
                const auto path=std::filesystem::absolute(it->path()).lexically_normal();if(!used.insert(path).second) continue;
                const auto metadata=Get(path,unchecked);const auto section="Mod."+metadata->info.package_id;
#if defined(_WIN32)
                if(ini.All().contains("RetiredPackages") &&
                   ini.Get("RetiredPackages",RetirementKey(*metadata))==PathUtf8(path)) continue;
#endif
                // A saved package path is authoritative, including missing/error entries.
                if(metadata->error.empty()&&!sections.insert(section).second) continue;
                Add(ini,metadata->error.empty()?section:"File."+PathUtf8(path.filename()),metadata);
            }
        }
        const auto compatibility=ini.Get("CustomModel","compatibility_mode");
        compatibility_mode=compatibility=="true" || compatibility=="1";
        std::sort(packages.begin(),packages.end(),[](const auto& a,const auto& b) {
            return std::tie(a.metadata->info.target_kind,a.metadata->info.target_id,a.metadata->info.name,a.section)<
                std::tie(b.metadata->info.target_kind,b.metadata->info.target_id,b.metadata->info.name,b.section);
        });
        // Match the runtime for older profiles. A model takes precedence
        // over an extension. Equal claims stay inactive until a user picks one.
        std::vector<Package*> conflicts;
        for(auto& p:packages) if(p.enabled && p.metadata->error.empty() &&
            std::any_of(packages.begin(),packages.end(),[&](const auto& other) {
                return &p!=&other && other.enabled && other.metadata->error.empty() &&
                    (p.metadata->info.IsPrefabOverlay() || !other.metadata->info.IsPrefabOverlay()) &&
                    Conflicts(p.metadata->info,other.metadata->info);
            })) conflicts.push_back(&p);
        for(auto* p:conflicts) p->enabled=false;
        for(auto& p:packages)
            if(!p.enabled && p.metadata->global_approved && std::any_of(previous_.begin(),previous_.end(),
                [&](const auto& old){return old.section==p.section && old.enabled;})) p.metadata->global_approved=false;
        std::erase_if(cache_,[&](const auto& item){return !used.contains(item.first);});
    }
    const Package* Find(const std::string& section) const {
        for(const auto& package:packages) if(package.section==section) return &package;return nullptr;
    }
    // Only a host-owned control can grant this, for the exact file generation shown to the player.
    bool Approve(const std::string& section,const std::string& revision) {
        const auto* package=Find(section);
        if(!package || !package->NeedsApproval() || std::to_string(package->metadata->revision)!=revision) return false;
        package->metadata->global_approved=true;
        return true;
    }
    void Apply(Settings::Ini& ini,const Action& action) {
        if(action.kind==ActionKind::CompatibilityMode) {
            if(action.value!="true" && action.value!="false")throw std::runtime_error("Invalid compatibility preference");
            ini.Set("CustomModel","compatibility_mode",action.value);return;
        }
        if(action.kind==ActionKind::DisableAll) {
            std::vector<std::string> mods;
            for(const auto& [s,_]:ini.All()) if(s.starts_with("Mod.")) mods.push_back(s);
            for(const auto& package:packages) if(package.section.starts_with("Mod.")) mods.push_back(package.section);
            for(const auto& section:mods) ini.Set(section,"enabled","false");return;
        }
        Refresh(ini); // called outside the cross-process mutex by optimistic Update
        if(action.kind==ActionKind::Disable) {
            ClearSuperseded(ini);
            ini.Set(action.section,"enabled","false");return;
        }
        const auto* package=Find(action.section);
        if(!package) throw std::runtime_error("Package changed or was removed; refresh and retry");
        if(!package->metadata->error.empty()) throw std::runtime_error(package->metadata->error);
        if(package->NeedsApproval()) throw std::runtime_error("Confirm global changes in the model details first");
        const auto& info=package->metadata->info;
        auto options=ini.Get(action.section,info.UsesOptions()?"options":"appearance");
        auto remembered=ini.Get(action.section,"parameters_saved",ini.Get(action.section,"parameters"));
        BemSelection previous,next;std::string why;
        if(action.kind==ActionKind::Defaults) {options={};remembered={};}
        else {
            if(!ResolveBemSelection(info,options,remembered,previous,why)) throw std::runtime_error(why);
            options=previous.options;remembered=previous.parameters_saved;
            if(action.kind==ActionKind::Option) options=Settings::PatchPairs(options,action.id,action.value);
            if(action.kind==ActionKind::Appearance) options=action.value;
            if(action.kind==ActionKind::Parameter) {
                if(std::find(previous.available_parameters.begin(),previous.available_parameters.end(),action.id)==previous.available_parameters.end())
                    throw std::runtime_error("Parameter is unavailable for the current options");
                remembered=Settings::PatchPairs(remembered,action.id,action.value);
            }
            if(action.kind==ActionKind::Option&&std::find(previous.available_groups.begin(),previous.available_groups.end(),action.id)==previous.available_groups.end())
                throw std::runtime_error("Option group is unavailable");
        }
        if(action.kind==ActionKind::Patch) ApplyPatch(*package,Json::parse(action.value),options,remembered,next);
        else if(!ResolveBemSelection(info,options,remembered,next,why)) throw std::runtime_error(why);
        if(action.kind==ActionKind::Enable) {
            if(!SupportsWindows(info)) throw std::runtime_error("This package has no Windows resource targets and cannot be enabled on this platform");
            for(const auto& [section,_]:ini.All()) if(section.starts_with("Mod.")&&ini.Flag(section,"enabled")&&!Find(section))
                throw std::runtime_error("Enabled package has no readable metadata; disable it first");
            for(const auto& peer:packages) {
                if(peer.section==action.section) continue;
                if(peer.enabled&&!peer.metadata->error.empty()) throw std::runtime_error("Enabled package metadata unavailable; disable it first");
                const auto& other=peer.metadata->info;
                if(peer.enabled && Conflicts(info,other))
                    ini.Set(peer.section,"enabled","false");
            }
            ClearSuperseded(ini);
            ini.Set(action.section,"enabled","true");
        }
        // Write complete author-default-filled values, retaining dormant sliders.
        ini.Set(action.section,"package",ini.Get(action.section,"package",PathUtf8(package->metadata->path)));
        if(!info.UsesOptions() || !package->metadata->groups.empty() || info.major==1)
            ini.Set(action.section,info.UsesOptions()?"options":"appearance",next.options);
        ini.Set(action.section,"parameters",next.parameters);
        ini.Set(action.section,"parameters_saved",next.parameters_saved);
    }
private:
    // Disabling a main model must not silently activate an older hidden selection.
    void ClearSuperseded(Settings::Ini& ini) const {
        for(const auto& p:packages)
            if(!p.enabled && p.metadata->error.empty() && SupportsWindows(p.metadata->info) && ini.Flag(p.section,"enabled"))
                ini.Set(p.section,"enabled","false");
    }
    std::map<std::filesystem::path,std::shared_ptr<Metadata>> cache_;
    std::vector<Package> previous_;
    std::shared_ptr<const Metadata> Get(const std::filesystem::path& path,bool unchecked) {
        std::error_code te,se;const auto time=std::filesystem::last_write_time(path,te);const auto size=std::filesystem::file_size(path,se);
        const auto found=cache_.find(path);
        if(found!=cache_.end()&&found->second->mtime==time&&found->second->size==size&&found->second->unchecked==unchecked) return found->second;
        auto metadata=std::make_shared<Metadata>();metadata->path=path;metadata->mtime=time;metadata->size=size;metadata->unchecked=unchecked;
        if(te||se) metadata->error="Package file unavailable: "+PathUtf8(path.filename());
        else {
            metadata->revision=++metadata_reads;
            if(ReadBemManagementInfo(path,metadata->info,metadata->error,unchecked,BemLoadMode::Runtime)) {
                const auto after=std::filesystem::last_write_time(path,te);const auto after_size=std::filesystem::file_size(path,se);
                if(te||se||time!=after||size!=after_size) metadata->error="Package changed while reading metadata; retry";
                metadata->manifest=Json::parse(metadata->info.manifest_json);
                metadata->groups=metadata->manifest.value("option_groups",Json::array());
                metadata->parameters=Json::parse(metadata->info.parameter_groups_json);
            }
        }
        cache_[path]=metadata;return metadata;
    }
    void Add(const Settings::Ini& ini,const std::string& section,std::shared_ptr<const Metadata> metadata) {
        Package package{section,std::move(metadata)};package.enabled=ini.Flag(section,"enabled") && SupportsWindows(package.metadata->info);
        const auto& info=package.metadata->info;
        package.options_source=ini.Get(section,info.UsesOptions()?"options":"appearance");
        package.parameters_source=ini.Get(section,"parameters_saved",ini.Get(section,"parameters"));
        for(const auto& previous:previous_) if(previous.section==section&&previous.metadata==package.metadata&&
            previous.options_source==package.options_source&&previous.parameters_source==package.parameters_source) {
            package.selection=previous.selection;package.error=previous.error;package.choice_available=previous.choice_available;
            packages.push_back(std::move(package));return;
        }
        package.error=package.metadata->error;
        if(package.error.empty()) {
            ResolveBemSelection(info,package.options_source,package.parameters_source,package.selection,package.error);
        }
        packages.push_back(std::move(package));
    }
};
} // namespace BetterEndfieldNext::CustomModel::ModelManagement
