#pragma once

#include "../mod_registry.h"
#include "events.h"
#include <cmath>

namespace BetterEndfieldNext::CustomModel::Prefab::Scene {
using Action=Events::Action;
using Json=nlohmann::json;
#if defined(__ANDROID__)
inline constexpr const char* Platform="android-arm64";
#else
inline constexpr const char* Platform="windows-x64";
#endif

struct Node {
    std::string id,name,parent;
    Action rest;
};
struct Entry {
    std::string package,id;
    std::vector<Node> nodes;
    std::vector<Action> operations;
    std::shared_ptr<const Events::Program> events;
};
struct Plan {
    std::vector<Entry> entries;
    std::map<std::string,std::string> choices;
    std::string selection;
};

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

inline void Append(Plan& plan,const EnabledMod& mod,std::string_view resource,const std::string& source,
                   const std::string& package,std::vector<std::string>& warnings) {
    if (source.empty()) return;
    const auto root=Json::parse(source,nullptr,false);
    const auto entries=root.find("entries");
    if (entries==root.end() || !entries->is_array()) return;
    for (const auto& data:*entries) {
        if (!Targets(data,mod,resource)) continue;
        Entry entry;entry.package=package;
        if (data.contains("id") && data.at("id").is_string()) entry.id=data.at("id").get<std::string>();
        for (auto key:{"nodes","operations"}) {
            auto array=data.find(key);
            if (array==data.end() || !array->is_array()) continue;
            for (const auto& item:*array) if (Applicable(item)) try {
                const bool node=std::string_view(key)=="nodes";
                const auto op=node?std::string("create"):item.value("op","");
                if (op=="create") {
                    auto name=item.at("name").get<std::string>();
                    if (name.empty() || name.find('/')!=name.npos) continue;
                    auto parent=item.contains("parent") && item.at("parent").is_string()?
                        item.at("parent").get<std::string>():std::string{};
                    entry.nodes.push_back({item.value("id",name),name,std::move(parent),Pose(item)});
                } else if (op=="set_transform" || op=="set_active" || op=="hide" || op=="remove") {
                    auto edit=Pose(item);edit.path=item.at("path").get<std::string>();
                    if (op!="set_transform") {
                        edit.kind=Action::Kind::Active;
                        edit.active=op=="set_active" ? item.value("active",item.value("value",true)) : false;
                    }
                    entry.operations.push_back(std::move(edit));
                }
            } catch (const Json::exception& e) { warnings.emplace_back(entry.id+" "+e.what()); }
        }
        if (auto rules=data.find("events");rules!=data.end())
            entry.events=Events::Compile(*rules,&warnings);
        if (entry.events || !entry.nodes.empty() || !entry.operations.empty())
            plan.entries.push_back(std::move(entry));
    }
}
inline std::shared_ptr<const Plan> Compile(const EnabledMod& mod,std::string_view resource,
                                          std::vector<std::string>& warnings) {
    if (!mod.adapter || !mod.adapter->bem2 || resource.empty()) return {};
    auto plan=std::make_shared<Plan>();
    plan->selection=mod.selection_key;
    Append(*plan,mod,resource,mod.prefab_plan_json,mod.package_id,warnings);
    for (const auto& layer:mod.overlays)
        Append(*plan,mod,resource,layer.plan,layer.package_id,warnings);
    if (plan->entries.empty()) return {};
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
