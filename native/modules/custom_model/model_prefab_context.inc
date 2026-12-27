// Included in LivePrefab. EffectInstance is managed by the game. Only
// copy the IDs needed to associate an event with this live GameObject.
namespace Battle {
struct Identity {
    uint32_t uid{},caster_uid{},target_uid{};
    std::string caster,target;
    bool operator==(const Identity&) const=default;
};
void Install();
void Enable(bool);
void Pump();
void Publish(void* asset,const std::string& nativeName,const Identity& identity);
bool Matches(std::string_view name) {
    const auto at=plans.find(std::string(ResourceBaseName(name)));
    return at!=plans.end() && at->second->has_battle;
}
}

struct EventOwner {
    uint32_t effect{},caster{},target{};
    int32_t attachment{},parent{};
    bool operator==(const EventOwner&) const=default;
};

// A burst can end long before the full probe finishes collecting meshes.
// Keep one observation per declared resource. No engine reference, account
// data or history of unrelated combat actions is retained.
struct EventObservation {
    uint64_t changes{},activations{},last_change{},last_activation{};
    std::string caster,target,entry;
};
std::map<std::string,EventObservation> event_observations;
std::string EventReport() {
    using Json=nlohmann::json;
    Json rows=Json::array();
    const auto now=GetTickCount64();
    for (const auto& [resource,plan]:plans) if (plan->has_scopes) {
        Json row={{"resource",resource},{"identity_updates",0},{"activations",0}};
        if (const auto it=event_observations.find(resource);it!=event_observations.end()) {
            const auto& last=it->second;
            row["identity_updates"]=last.changes;
            row["activations"]=last.activations;
            if (last.changes) {
                row["last_identity_ms_ago"]=now-last.last_change;
                row["last_caster"]=last.caster.empty()?Json(nullptr):Json(last.caster);
                row["last_target"]=last.target.empty()?Json(nullptr):Json(last.target);
            }
            if (last.activations) {
                row["last_activation_ms_ago"]=now-last.last_activation;
                row["last_entry"]=last.entry;
            }
        }
        rows.push_back(std::move(row));
    }
    return rows.dump(-1,' ',false,Json::error_handler_t::replace);
}

std::optional<EventOwner> MatchEventOwner(const Prefab::Scene::EventScope& scope,void* asset,
                                         const Battle::Identity& identity) {
    EventOwner key;
    if (scope.Battle()) {
        if (!identity.uid) return {};
        if (!scope.caster.empty() && (!identity.caster_uid || identity.caster!=scope.caster)) return {};
        if (!scope.target.empty() && (!identity.target_uid || identity.target!=scope.target)) return {};
        key.effect=identity.uid;
        key.caster=identity.caster_uid;
        key.target=identity.target_uid;
    }
    if (scope.attached_to.empty()) return key;
    // A following target may be unrelated to the caster. Never infer
    // either gameplay identity from an ancestor or the current party.
    auto* tr=Invoke(Contract("game_object.get_transform"),asset,nullptr,false);
    auto* parent=tr?Invoke(Contract("transform.get_parent"),tr,nullptr,false):nullptr;
    if (!parent || !InvokeValue(Contract("object.instance_id"),parent,nullptr,key.parent) || !key.parent) return {};
    std::string mount;
    const auto expected=Prefab::Scene::Relative(scope.mount,scope.attached_to);
    for (auto* cursor=parent;cursor;) {
        const auto label=ObjectName(cursor);
        if (label.empty()) return {};
        const auto base=ResourceBaseName(label);
        const bool character=base.starts_with("chr_") && (base.ends_with("_postmodel") || base.ends_with("_uimodel"));
        if (base==scope.attached_to || (character && base.substr(0,base.rfind('_'))==scope.attached_to)) {
            if (!scope.mount.empty() && mount!=expected) return {};
            if (!InvokeValue(Contract("object.instance_id"),cursor,nullptr,key.attachment) || !key.attachment) return {};
            return key;
        }
        if (character) break;
        if (!scope.mount.empty()) {
            mount=mount.empty()?label:label+"/"+mount;
            if (mount.size()>expected.size() || !expected.ends_with(mount)) return {};
        }
        auto* next=Invoke(Contract("transform.get_parent"),cursor,nullptr,false);
        if (next==cursor) break;
        cursor=next;
    }
    return {};
}
