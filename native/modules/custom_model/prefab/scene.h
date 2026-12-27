#pragma once

#include "../mod_registry.h"
#include "events.h"
#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <unordered_map>

namespace BetterEndfieldNext::CustomModel::Prefab::Scene {
using Action=Events::Action;
using Json=nlohmann::json;
using Aliases=std::unordered_map<std::string,std::string>;
#if defined(__ANDROID__)
inline constexpr const char* Platform="android-arm64";
#else
inline constexpr const char* Platform="windows-x64";
#endif

struct Node {
    std::string id,name,parent;
    Action rest;
};
struct Operation {
    std::string kind;
    Json data;
    std::optional<Action> action;
};
// These are predicates on one live visual instance, never the asset in
// the game's cache. A shared effect can have a caster but no mount.
struct EventScope {
    std::string attached_to,mount,caster,target;
    bool Battle() const { return !caster.empty() || !target.empty(); }
};
struct Entry {
    std::string id;
    std::vector<Node> nodes;
    std::vector<Operation> operations;
    std::shared_ptr<const Events::Program> events;
    std::optional<EventScope> scope;
};
struct ClothGroup {
    std::string id,preset,source;
    std::vector<std::string> roots;
    Json parameters=Json::object(),colliders=true;
    bool edit=false;
    std::optional<bool> enabled;
    std::string profile;
};
struct Plan {
    std::vector<Entry> entries;
    std::vector<ClothGroup> cloth;
    std::unordered_map<std::string,Json> resources;
    std::map<std::string,std::string> choices;
    std::string selection;
    bool requires_live_sources=false,has_events=false,has_scopes=false,has_battle=false;
    bool OnlyBattleEvents() const {
        return has_battle && cloth.empty() && std::all_of(entries.begin(),entries.end(),[](const auto& entry) {
            return entry.scope && entry.scope->Battle();
        });
    }
    bool HasAssembly() const {
        return !cloth.empty() || std::any_of(entries.begin(),entries.end(),[](const auto& entry) {
            return !entry.nodes.empty() || !entry.operations.empty();
        });
    }
    const Json* Source(const std::string& id,std::string_view kind) const {
        const auto at=resources.find(id);
        return at!=resources.end() && at->second.contains("kind") && at->second.at("kind").is_string() &&
            at->second.at("kind").get_ref<const std::string&>()==kind
            ? &at->second : nullptr;
    }
};

inline std::string Text(const Json& item,const char* key,std::string fallback={}) {
    const auto field=item.find(key);
    return field!=item.end() && field->is_string()?field->get<std::string>():std::move(fallback);
}
inline std::string Relative(std::string_view path,std::string_view root) {
    while (path.starts_with('/')) path.remove_prefix(1);
    while (path.ends_with('/')) path.remove_suffix(1);
    if (path=="." || path==root) return {};
    if (!root.empty() && path.starts_with(root) && path.size()>root.size() && path[root.size()]=='/')
        path.remove_prefix(root.size()+1);
    return std::string(path);
}

// Match the author's preset against the native host names, just like
// prefab_lab/physics.py. Keep the first available donor on equal scores.
inline int ClothPreference(std::string_view preset,std::string_view name) {
    std::string key;
    key.reserve(name.size());
    for (char c:name) if (c!='_') key.push_back(c>='A' && c<='Z'?static_cast<char>(c-'A'+'a'):c);
    const auto rank=[&](std::initializer_list<std::string_view> terms) {
        int i=0;
        for (auto term:terms) {
            if (key.find(term)!=key.npos) return i;
            ++i;
        }
        return 100;
    };
    if (preset=="long_hair") return rank({"hairback","behindhair","hairfrontlong","hair"});
    if (preset=="short_hair") return rank({"hairfrontshort","sidehair","hair"});
    if (preset=="tail") return rank({"tail","ribbon"});
    if (preset=="skirt") return rank({"skirt","coat"});
    if (preset=="cloth") return rank({"coat","ribbon","skirt"});
    if (preset=="accessory") return rank({"hoop","card","ribbon"});
    return rank({"skirt"});
}

inline bool Applicable(const Json& item) {
    if (!item.is_object() || (item.contains("platform") && item.at("platform")!=Platform)) return false;
    const auto platforms=item.find("platforms");
    return platforms==item.end() || (platforms->is_array() &&
        std::find(platforms->begin(),platforms->end(),Platform)!=platforms->end());
}
template<size_t N> std::optional<std::array<float,N>> Vector(const Json& item,const char* key) {
    const auto it=item.find(key);
    if (it==item.end() || !it->is_array() || it->size()!=N) return {};
    std::array<float,N> v{};
    for (size_t n=0;n<N;++n) {
        if (!(*it)[n].is_number()) return {};
        v[n]=(*it)[n].get<float>();
        if (!std::isfinite(v[n])) return {};
    }
    return v;
}
inline Action Pose(const Json& data) {
    Action result;
    result.kind=Action::Kind::Trs;
    result.position=Vector<3>(data,"position");
    result.scale=Vector<3>(data,"scale");
    result.rotation=Vector<4>(data,"rotation");
    if (result.rotation) {
        auto& q=*result.rotation;
        const auto length=std::hypot(std::hypot(q[0],q[1]),std::hypot(q[2],q[3]));
        if (!std::isfinite(length) || !length) result.rotation.reset();
        else for (auto& v:q) v/=length;
    }
    if (data.contains("active") && data["active"].is_boolean()) result.active=data["active"].get<bool>();
    return result;
}

inline bool Targets(const Json& data,const EnabledMod& mod,std::string_view resource) {
    if (!Applicable(data)) return false;
    const auto where=data.find("target");
    if (where==data.end() || !where->is_string()) return false;
    const auto& target=where->get_ref<const std::string&>();
    if (target!=resource && (mod.resource_id.empty() || target!=mod.resource_id) &&
        (mod.adapter->explicit_resource ||
         (!((target=="ui" && mod.adapter->ui_resource==resource) ||
            (target=="world" && mod.adapter->world_resource==resource))))) return false;
    return true;
}

inline std::optional<EventScope> ParseScope(const Json& value) {
    if (!value.is_object()) return {};
    // An unsupported restriction must not silently widen the audience.
    for (const auto& [key,field]:value.items()) {
        if (key!="attached_to" && key!="mount" && key!="caster" && key!="target") return {};
        if (!field.is_string() || field.get_ref<const std::string&>().empty()) return {};
    }
    EventScope scope{Text(value,"attached_to"),Text(value,"mount"),Text(value,"caster"),Text(value,"target")};
    if (scope.attached_to.empty() && (!scope.Battle() || !scope.mount.empty())) return {};
    return scope;
}

inline void ReadCloth(Plan& plan,const Json& item,bool edit,const std::string& entryId,
                      std::vector<std::string>& warnings) {
    ClothGroup group;
    group.edit=edit;
    group.source=Text(item,"template");
    group.id=Text(item,"id",group.source);
    group.preset=Text(item,"preset");
    group.profile=Text(item,"profile");
    if (item.contains("enabled") && item["enabled"].is_boolean()) group.enabled=item["enabled"].get<bool>();
    if (const auto roots=item.find("roots");roots!=item.end() && roots->is_array())
        for (const auto& path:*roots) if (path.is_string() && !path.get_ref<const std::string&>().empty())
            group.roots.push_back(path.get<std::string>());
    if (edit?group.source.empty():(group.id.empty() || group.roots.empty())) {
        warnings.emplace_back(entryId+(edit?" missing set_cloth template":" invalid cloth group id or roots"));
        return;
    }
    if (const auto params=item.find("parameters");params!=item.end() && params->is_object())
        group.parameters=*params;
    if (const auto choice=item.find("colliders");choice!=item.end() && (choice->is_boolean() || choice->is_array()))
        group.colliders=*choice;
    if (!group.profile.empty()) plan.requires_live_sources=true;
    plan.cloth.push_back(std::move(group));
}

inline void ReadEntries(Plan& plan,const EnabledMod& mod,std::string_view resource,
                        std::vector<std::string>& warnings) {
    if (mod.prefab_plan_json.empty()) return;
    const auto root=Json::parse(mod.prefab_plan_json,nullptr,false);
    const auto entries=root.find("entries");
    if (entries==root.end() || !entries->is_array()) return;
    if (const auto list=root.find("resources");list!=root.end() && list->is_array()) {
        for (const auto& item:*list) if (Applicable(item)) {
            const auto id=Text(item,"id");
            if (id.empty() || Text(item,"kind").empty()) continue;
            if (!plan.resources.emplace(id,item).second) {
                plan.resources[id]=nullptr;
                warnings.emplace_back("ambiguous native resource "+id);
            }
        }
    }
    for (const auto& data:*entries) {
        if (!Targets(data,mod,resource)) continue;
        Entry entry;
        if (data.contains("id") && data.at("id").is_string()) entry.id=data.at("id").get<std::string>();
        for (auto key:{"nodes","operations"}) {
            auto array=data.find(key);
            if (array==data.end() || !array->is_array()) continue;
            for (const auto& item:*array) if (Applicable(item)) try {
                const bool node=std::string_view(key)=="nodes";
                const auto op=node?std::string("create"):item.value("op","");
                if (node) {
                    auto name=item.at("name").get<std::string>();
                    if (name.empty() || name.find('/')!=name.npos) continue;
                    auto parent=item.contains("parent") && item.at("parent").is_string()?
                        item.at("parent").get<std::string>():std::string{};
                    entry.nodes.push_back({item.value("id",name),name,std::move(parent),Pose(item)});
                } else if (op=="set_cloth") {
                    ReadCloth(plan,item,true,entry.id,warnings);
                } else if (op=="set_transform" || op=="set_active" || op=="hide" || op=="remove") {
                    auto edit=Pose(item);edit.path=item.at("path").get<std::string>();
                    if (op!="set_transform") {
                        edit.kind=Action::Kind::Active;
                        edit.active=op=="set_active" ? item.value("active",item.value("value",true)) : false;
                    }
                    entry.operations.push_back({op,item,std::move(edit)});
                } else if (op=="create" || op=="copy" || op=="reparent" || op=="set_property" ||
                           op=="set_reference" || op=="set_material" || op=="set_light" ||
                           op=="set_particle" || op=="set_trail") {
                    if (item.contains("source") || item.contains("profile") || op=="set_light" ||
                        op=="set_particle" || op=="set_trail") plan.requires_live_sources=true;
                    entry.operations.push_back({op,item,{}});
                } else {
                    warnings.emplace_back(entry.id+" unknown operation "+op);
                }
            } catch (const Json::exception& e) { warnings.emplace_back(entry.id+" "+e.what()); }
        }
        if (const auto groups=data.find("cloth");groups!=data.end() && groups->is_array())
            for (const auto& item:*groups) if (Applicable(item)) ReadCloth(plan,item,false,entry.id,warnings);
        if (auto rules=data.find("events");rules!=data.end()) {
            if (auto where=rules->find("scope");where!=rules->end()) {
                auto scope=ParseScope(*where);
                if (!scope) warnings.emplace_back(entry.id+" invalid events.scope");
                else if (auto events=Events::Compile(*rules,&warnings)) {
                    // Keep static edits on the normal template path. Scoped
                    // actions start only after this particular clone binds.
                    Entry dynamic;
                    dynamic.id=entry.id;
                    dynamic.events=std::move(events);
                    dynamic.scope=std::move(scope);
                    plan.has_battle|=dynamic.scope->Battle();
                    plan.has_scopes=plan.has_events=true;
                    if (!entry.nodes.empty() || !entry.operations.empty())
                        plan.entries.push_back(std::move(entry));
                    plan.entries.push_back(std::move(dynamic));
                    continue;
                }
            } else entry.events=Events::Compile(*rules,&warnings);
        }
        plan.has_events|=bool(entry.events);
        if (entry.events || !entry.nodes.empty() || !entry.operations.empty())
            plan.entries.push_back(std::move(entry));
    }
}
inline std::shared_ptr<const Plan> Compile(const EnabledMod& mod,std::string_view resource,
                                          std::vector<std::string>& warnings) {
    if (!mod.adapter || !mod.adapter->bem2 || resource.empty()) return {};
    auto plan=std::make_shared<Plan>();
    plan->selection=mod.selection_key;
    ReadEntries(*plan,mod,resource,warnings);
    if (plan->entries.empty() && plan->cloth.empty()) return {};
    for (std::string_view text=mod.appearance; !text.empty();) {
        const auto end=text.find('&');
        const auto pair=text.substr(0,end);
        const auto split=pair.find(':');
        if (split!=pair.npos) plan->choices.emplace(pair.substr(0,split),pair.substr(split+1));
        else plan->choices.emplace("appearance",pair);
        if (end==text.npos) break;
        text.remove_prefix(end+1);
    }
    return plan;
}
} // namespace BetterEndfieldNext::CustomModel::Prefab::Scene
