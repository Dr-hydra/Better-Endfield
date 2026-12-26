#include "mod_registry.h"
#include "bem.h"
#include <map>
#include <algorithm>
#include <set>
#include <mutex>

namespace BetterEndfieldNext::CustomModel {
namespace {
std::string Trim(std::string_view s) {
    auto a=s.find_first_not_of(" \t\r\n"); if(a==s.npos) return {};
    return std::string(s.substr(a,s.find_last_not_of(" \t\r\n")-a+1));
}
bool Boolean(std::string_view s,bool& out) {
    if(s=="true"||s=="1") {out=true;return true;}
    if(s=="false"||s=="0") {out=false;return true;}
    return false;
}
std::string FileTimeIdentity(std::filesystem::file_time_type time) {
    // libc++ uses a 128-bit file-clock representation on Android. Preserve the
    // complete tick count without an ambiguous to_string or narrowing cast.
    auto ticks=time.time_since_epoch().count();
    if (!ticks) return "0";
    const bool negative=ticks<0; std::string digits;
    while (ticks) {
        const int digit=static_cast<int>(ticks%10);
        digits.push_back(static_cast<char>('0'+(digit<0?-digit:digit))); ticks/=10;
    }
    if (negative) digits.push_back('-');
    std::reverse(digits.begin(),digits.end()); return digits;
}
bool CachedPackageInfo(const std::filesystem::path& path,BemPackageInfo& info,std::string& error,bool unchecked) {
    struct Cached {
        std::filesystem::file_time_type mtime;
        uintmax_t size;
        bool unchecked;
        BemPackageInfo info;
    };
    static std::mutex mutex;
    static std::map<std::filesystem::path,Cached> cache;
    const auto key=path.lexically_normal();std::error_code te,se;
    const auto mtime=std::filesystem::last_write_time(key,te);const auto size=std::filesystem::file_size(key,se);
    if(te||se) {error="Package file unavailable";return false;}
    {
        std::lock_guard lock(mutex);const auto entry=cache.find(key);
        if(entry!=cache.end()&&entry->second.mtime==mtime&&entry->second.size==size&&entry->second.unchecked==unchecked) {
            info=entry->second.info;return true;
        }
    }
    if(!ReadBemPackageInfo(key,info,error,unchecked,BemLoadMode::Runtime)) return false;
    const auto after=std::filesystem::last_write_time(key,te);const auto after_size=std::filesystem::file_size(key,se);
    if(te||se||after!=mtime||after_size!=size) {error="Package changed while reading metadata";return false;}
    std::lock_guard lock(mutex);
    if(cache.size()>=128) cache.clear();
    cache.insert_or_assign(key,Cached{mtime,size,unchecked,info});return true;
}
}
std::span<const CharacterAdapter> CharacterAdapters() { return {}; }
const EnabledMod* ModRegistry::Match(std::string_view resource) const {
    resource=ResourceBaseName(resource);
    for(const auto& mod:enabled) if(resource==mod.adapter->world_resource||resource==mod.adapter->ui_resource) return &mod;
    return nullptr;
}
bool ParseModRegistry(std::string_view ini,const std::filesystem::path& root,ModRegistry& output,std::string& error) {
    output={}; error.clear();
    try {
        if(ini.size()>1024*1024) {error="Runtime configuration exceeds 1 MiB";return false;}
        if(ini.starts_with("\xef\xbb\xbf")) ini.remove_prefix(3);
        std::map<std::string,std::map<std::string,std::string>> sections; std::string section;
        while(!ini.empty()) {
            auto e=ini.find('\n'); auto line=Trim(ini.substr(0,e)); ini=e==ini.npos?std::string_view{}:ini.substr(e+1);
            if(line.empty()||line[0]=='#'||line[0]==';') continue;
            if(line.front()=='['&&line.back()==']') {section=line.substr(1,line.size()-2);continue;}
            auto equal=line.find('=');
            if(section.empty()||equal==line.npos||!sections[section].emplace(Trim(line.substr(0,equal)),Trim(line.substr(equal+1))).second) {
                error="Malformed or duplicate runtime configuration";return false;
            }
        }
        ModRegistry parsed;
        // A typo in the optional probe must not block loading the model library.
        const auto& common = sections["CustomModel"];
        if (auto i=common.find("auto_stack"); i!=common.end()) Boolean(i->second,parsed.auto_stack);
        std::map<std::string,size_t> stackOrder;
        if (auto i=common.find("stack_order");i!=common.end()) {
            std::string_view rest=i->second;
            while (!rest.empty()) {
                const auto end=rest.find(',');
                stackOrder.emplace(Trim(rest.substr(0,end)),stackOrder.size());
                if (end==rest.npos) break;
                rest.remove_prefix(end+1);
            }
        }
        if (auto i=common.find("probe_level"); i!=common.end() && i->second.size()==1 &&
            i->second.front()>='1' && i->second.front()<='3') parsed.probe_level=i->second.front()-'0';
        if (auto i=common.find("probe_hotkey"); i!=common.end() && !i->second.empty())
            parsed.probe_hotkey=i->second;
        if(auto i=sections["CustomModel"].find("standalone_lod");i!=sections["CustomModel"].end()&&!Boolean(i->second,parsed.standalone_lod)) {
            error="standalone_lod must be boolean";return false;
        }
        if(auto i=sections["CustomModel"].find("skip_validation");i!=sections["CustomModel"].end()&&!Boolean(i->second,parsed.skip_validation)) {
            error="skip_validation must be boolean";return false;
        }
        if(auto i=sections["CustomModel"].find("hot_switch");i!=sections["CustomModel"].end()&&!Boolean(i->second,parsed.hot_switch)) {
            error="hot_switch must be boolean";return false;
        }
        if(auto i=sections["CustomModel"].find("force_apply");i!=sections["CustomModel"].end()&&!Boolean(i->second,parsed.force_apply)) {
            error="force_apply must be boolean";return false;
        }
        if(auto i=sections["CustomModel"].find("clone_support");i!=sections["CustomModel"].end()&&!Boolean(i->second,parsed.clone_support)) {
            error="clone_support must be boolean";return false;
        }
        if(auto i=sections["CustomModel"].find("release_retired_resources");i!=sections["CustomModel"].end()&&!Boolean(i->second,parsed.release_retired_resources)) {
            error="release_retired_resources must be boolean";return false;
        }
        // The former experimental loading_optimization key is now always on and ignored.
        if(auto i=sections["CustomModel"].find("fast_loading");i!=sections["CustomModel"].end()&&!Boolean(i->second,parsed.fast_loading)) {
            error="fast_loading must be boolean";return false;
        }
        if(parsed.skip_validation) parsed.diagnostics.push_back("Developer mode: model validation disabled; crashes and incorrect rendering are possible.");
        if(parsed.force_apply) parsed.diagnostics.push_back("Developer mode: force apply tolerates runtime readback differences independently of package validation.");
        std::map<std::string,std::string> legacyRoles,resourceOwners;
        std::set<std::string> packageIds,conflicts;
#if defined(__ANDROID__)
        constexpr std::string_view platform="android-arm64";
#else
        constexpr std::string_view platform="windows-x64";
#endif
        for(const auto& [name,values]:sections) {
            if(!name.starts_with("Mod.")) continue;
            auto get=[&](const char* key) {auto i=values.find(key);return i==values.end()?std::string{}:i->second;};
            bool enabled=false;
            if(!get("enabled").empty()&&!Boolean(get("enabled"),enabled)) {error="Invalid enabled flag";return false;}
            if(!enabled) continue;
            auto file=get("package");
            auto path=std::filesystem::path(std::u8string_view(reinterpret_cast<const char8_t*>(file.data()),file.size()));
            auto ext = path.extension();
            if(file.empty()||(ext!=".bem"&&ext!=".zip"&&ext!=".BEM"&&ext!=".ZIP")) {parsed.rejected_sections.push_back(name);parsed.diagnostics.push_back("Refused non-BEM package: "+name);continue;}
            if(path.is_relative()) path=root/path;
            BemPackageInfo info; std::string why;
            if(!CachedPackageInfo(path,info,why,parsed.skip_validation)) {parsed.rejected_sections.push_back(name);parsed.diagnostics.push_back("Package refused: "+name+": "+why);continue;}
            auto appearance=info.UsesOptions()?get("options"):get("appearance");
            if(appearance.empty()) appearance=info.UsesOptions()?info.default_options:info.default_appearance;
            if(!info.UsesOptions() && !info.appearances.empty() && std::find(info.appearances.begin(),info.appearances.end(),appearance)==info.appearances.end()) {
                parsed.diagnostics.push_back("Appearance removed; using package default: "+name);appearance=info.default_appearance;
            }
            std::string parameters;
            std::string drivers = get("drivers");
            if(!ResolveBemParameters(info,get("parameters"),parameters,why)) {
                parsed.diagnostics.push_back("Parameters removed or invalid; using package defaults: "+name+": "+why);
                parameters=info.default_parameters;
            }
            std::vector<const BemResourceInfo*> selectedResources;
            if(!info.resources.empty()) {
                for(const auto& resource:info.resources) if(std::find(resource.platforms.begin(),resource.platforms.end(),platform)!=resource.platforms.end()) {
                    selectedResources.push_back(&resource);
                }
#if defined(__ANDROID__)
                if(selectedResources.empty()) {
                    for(const auto& resource:info.resources) if(std::find(resource.platforms.begin(),resource.platforms.end(),"windows-x64")!=resource.platforms.end()) {
                        selectedResources.push_back(&resource);
                    }
                }
#endif
                if(selectedResources.empty()) { parsed.rejected_sections.push_back(name);parsed.diagnostics.push_back("Package has no resource for "+std::string(platform)+": "+info.package_id); continue; }
            } else {
                selectedResources.push_back(nullptr);
            }
            if(!packageIds.insert(info.package_id).second) conflicts.insert(info.package_id);
            std::error_code file_error;
            const auto stamp=std::filesystem::last_write_time(path,file_error);
            const auto bytes=std::filesystem::file_size(path,file_error);
            const auto canonical=path.lexically_normal();
            std::filesystem::path cache;
            std::filesystem::file_time_type cacheStamp{};
            std::string prefabVersion;
            if (info.major>=2) {
                const auto configured=get("prefab_cache");
                cache=configured.empty()?std::filesystem::path(canonical).concat(".prefab")/"current.json":
                    std::filesystem::path(std::u8string(configured.begin(),configured.end()));
                if (!configured.empty() && cache.is_relative()) cache=root/cache;
                std::error_code ec;
                const auto written=std::filesystem::last_write_time(cache,ec);
                if (!ec) { cacheStamp=written; prefabVersion="\nprefab:"+FileTimeIdentity(written); }
            }
            const auto utf8=canonical.u8string();
            const std::string key=std::string(utf8.begin(),utf8.end())+"\n"+appearance+"\n"+parameters+"\n"+
                (parsed.skip_validation?"unchecked":"checked")+"\n"+
                (parsed.force_apply?"forced":"normal-apply")+"\n"+
                (parsed.loading_optimization?"optimized":"normal")+"\n"+
                "baseline:"+info.baseline_windows+"\n"+info.baseline_android+"\n"+std::to_string(info.baseline_hotfix)+"\n"+
                FileTimeIdentity(stamp)+":"+std::to_string(bytes)+prefabVersion;
            for(const auto* resource:selectedResources) {
                auto own=std::make_shared<OwnedCharacterAdapter>(); own->id=info.target_id;
                std::vector<uint32_t> ids;
                if(resource) {
                    own->world=resource->name; own->ui=resource->name; own->resource_id=resource->id;
                    own->asset_path=resource->asset_path; ids=resource->component_ids;
                } else {
                    own->world=info.world_resource; own->ui=info.ui_resource;
                    for(uint32_t id=0;id<info.component_names.size();++id) ids.push_back(id);
                }
                own->names.reserve(ids.size()); own->receiver_paths.reserve(ids.size());
                for(auto id:ids) {
                    own->names.push_back(info.component_names.at(id));
                    own->receiver_paths.push_back(resource?info.component_paths.at(id):std::string{});
                }
                for(size_t local=0;local<ids.size();++local) {
                    const auto id=ids[local];
                    own->components.push_back({own->names[local].c_str(),info.original_counts.at(id),
                        own->receiver_paths[local].c_str(),resource && info.component_static.at(id)});
                }
                own->baseline_windows=info.baseline_windows;own->baseline_android=info.baseline_android;
                own->adapter={own->id.c_str(),own->world.c_str(),own->ui.c_str(),"",false,own->components,
                    own->resource_id.c_str(),own->asset_path.c_str(),resource?resource->lod:0,resource!=nullptr,
                    {own->baseline_windows,own->baseline_android,info.baseline_hotfix},info.major>=2};
                const auto resourceKey=resource?key+"\nresource:"+resource->id:key;
                // Name every member: a positional aggregate initializer silently
                // shifted resource_id into drivers when the struct gained a field.
                EnabledMod mod;
                mod.adapter=&own->adapter; mod.package=canonical; mod.appearance=appearance;
                mod.skip_validation=parsed.skip_validation; mod.loading_optimization=parsed.loading_optimization;
                mod.selection_key=resourceKey; mod.parameters=parameters; mod.drivers=drivers;
                mod.resource_id=own->resource_id; mod.package_id=info.package_id; mod.section=name;
                mod.attachment=info.IsPrefabOverlay();mod.events_only=info.events_only;
                mod.can_stack=info.major>=2 && info.target_kind=="character" && !info.HasPrefabBundle() &&
                    (mod.attachment || !info.component_names.empty());
                mod.prefab_plan_json=info.prefab_plan_json; mod.prefab_cache=cache; mod.prefab_stamp=cacheStamp;
                parsed.enabled.push_back(std::move(mod));
                parsed.owned_adapters.push_back(std::move(own));
            }
        }
        // Collect layers before testing resource ownership. Only the primary
        // gets a delivery route. Secondary preferences survive a pause.
        std::map<std::string,std::vector<EnabledMod*>> stacks;
        for (auto& mod:parsed.enabled)
            if (mod.can_stack && !conflicts.contains(mod.package_id))
                stacks[mod.adapter->id].push_back(&mod);
        std::set<std::string> attached;
        for (auto& [owner,mods]:stacks) {
            const auto rank=[&](const auto* m) {
                const auto at=stackOrder.find(m->package_id);
                return at==stackOrder.end()?stackOrder.size():at->second;
            };
            std::stable_sort(mods.begin(),mods.end(),[&](const auto* a,const auto* b) {
                if (a->attachment!=b->attachment) return !a->attachment;
                return a->events_only!=b->events_only ? !a->events_only : rank(a)<rank(b);
            });
            const std::string primary=mods.front()->package_id;
            for (const auto* layer:mods) {
                if (!layer->attachment || layer->package_id==primary || !attached.insert(layer->package_id).second) continue;
                if (!parsed.auto_stack) continue;
                for (auto* host:mods) if (host->package_id==primary) {
                    host->overlays.push_back({layer->package_id,layer->package,layer->prefab_plan_json,layer->events_only});
                    host->selection_key+="\noverlay:"+layer->selection_key;
                }
            }
        }
        std::erase_if(parsed.enabled,[&](const auto& m) {return attached.contains(m.package_id);});
        const auto claim=[&](auto& owners,const std::string& key,const std::string& id) {
            auto [old,inserted]=owners.emplace(key,id);
            if (!inserted && old->second!=id) {conflicts.insert(old->second);conflicts.insert(id);}
        };
        for (const auto& mod:parsed.enabled) {
            auto& adapter=*mod.adapter;
            if (!adapter.explicit_resource) claim(legacyRoles,adapter.id,mod.package_id);
            claim(resourceOwners,adapter.world_resource,mod.package_id);
            claim(resourceOwners,adapter.ui_resource,mod.package_id);
        }
        for(const auto& id:conflicts) parsed.diagnostics.push_back("Conflicting enabled package: "+id);
        std::erase_if(parsed.enabled,[&](const auto& m){
            if (!conflicts.contains(m.package_id)) return false;
            parsed.rejected_sections.push_back(m.section);
            return true;
        });
        output=std::move(parsed);return true;
    } catch(const std::exception& e) {error=e.what();return false;}
}
}
